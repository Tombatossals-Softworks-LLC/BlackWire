/*
 * actors.c - Actor table, spawning, movement, and perception (PORTABLE).
 *
 * Owns g_game.actors[] and the shared per-tick dispatch.  Movement is greedy
 * intra-room stepping with collision avoidance; cross-room routing is the
 * caller's job via tilemap's room_path_first().  Perception is a table-driven
 * cone of vision plus Bresenham LOS, all integer (TDD section 10).
 */
#include "actors.h"
#include "ai_guard.h"
#include "tilemap.h"

/* ------------------------------------------------------------------------- *
 * Direction helpers.
 * ------------------------------------------------------------------------- */

/* Quantise a vector to one of the 8 Directions (N=up, clockwise).  Uses 2:1
 * ratio tests to carve roughly equal octants; no trig. */
static u8 vec_to_dir(int dx, int dy)
{
    int ax = BW_ABS(dx), ay = BW_ABS(dy);
    if (dx == 0 && dy == 0) {
        return DIR_N;
    }
    if (ax > 2 * ay) {
        return dx > 0 ? DIR_E : DIR_W;
    }
    if (ay > 2 * ax) {
        return dy > 0 ? DIR_S : DIR_N;       /* +y is south (down) */
    }
    if (dx > 0) {
        return dy < 0 ? DIR_NE : DIR_SE;
    }
    return dy < 0 ? DIR_NW : DIR_SW;
}

/* Circular distance between two directions, 0..4. */
static u8 dir_delta(u8 a, u8 b)
{
    int d = BW_ABS((int)a - (int)b);
    if (d > 4) {
        d = 8 - d;
    }
    return (u8)d;
}

int actor_facing_arc(u8 dir, int dx, int dy, u8 arc)
{
    u8 target, d;
    if (arc == ARC_FULL) {
        return TRUE;                          /* cameras see all round */
    }
    if (arc == ARC_NONE) {
        return FALSE;
    }
    target = vec_to_dir(dx, dy);
    d = dir_delta(dir, target);
    if (arc == ARC_NARROW) {
        return d == 0;                        /* ~45 deg dead ahead */
    }
    return d <= 1;                            /* ARC_WIDE ~135 deg */
}

/* ------------------------------------------------------------------------- *
 * Table management.
 * ------------------------------------------------------------------------- */

void actors_init(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        g_game.actors[i].id = i;
        g_game.actors[i].type = ACTOR_NONE;
        g_game.actors[i].state = ST_IDLE;
    }
    g_game.rookie_id = ID_NONE;
}

Actor *actor_get(u8 id)
{
    Actor *a;
    if (id >= MAX_ACTORS) {
        return NULL;
    }
    a = &g_game.actors[id];
    return a->type == ACTOR_NONE ? NULL : a;
}

Actor *actor_rookie(void)
{
    return actor_get(g_game.rookie_id);
}

Actor *actor_spawn(u8 type, u8 tx, u8 ty)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type != ACTOR_NONE) {
            continue;
        }
        /* Claim and initialise this slot. */
        a->id = i;
        a->type = type;
        a->state = (type == ACTOR_GUARD) ? ST_PATROL : ST_IDLE;
        a->dir = DIR_S;
        a->tx = tx;  a->ty = ty;
        a->ox = a->oy = 0;
        a->room = room_at(tx, ty);
        a->route = ID_NONE;
        a->wp = 0;
        a->wait = 0;
        a->suspicion = 0;
        a->alert_target = ID_NONE;
        a->timer = 0;
        a->vision_range = 5;
        a->vision_arc = ARC_WIDE;
        a->hearing = 3;
        a->speed = (u8)(1 << FIX_SHIFT >> 8); /* 1 px/tick low byte placeholder */
        a->script_flags = 0;
        a->inv_flags = 0;
        a->target_tx = tx;  a->target_ty = ty;
        a->hp = 100;
        a->anim = 0;
        a->step_cool = 0;
        a->wp_from = ID_NONE;
        a->wp_next = ID_NONE;
        a->wp_goal = ID_NONE;
        if (type == ACTOR_ROOKIE) {
            g_game.rookie_id = i;
        }
        return a;
    }
    return NULL;                               /* table full */
}

void actor_kill(Actor *a)
{
    if (a == NULL || a->state == ST_DEAD) {
        return;
    }
    actor_set_state(a, ST_DEAD);
    if (a->type == ACTOR_CIVILIAN) {
        if (g_game.civ_harm < METER_MAX) {
            g_game.civ_harm++;
        }
        bw_log("Civilian down. Case compromised.");
    }
    /* A body raises pressure: a found corpse spikes the alarm later, but the
     * act itself is loud. */
    alarm_raise(40);
}

void actor_set_state(Actor *a, u8 state)
{
    if (a == NULL) {
        return;
    }
    a->state = state;
    a->timer = 0;
    a->wait = 0;
}

/* ------------------------------------------------------------------------- *
 * Movement.
 * ------------------------------------------------------------------------- */

void actor_face(Actor *a, int tx, int ty)
{
    if (a != NULL) {
        a->dir = vec_to_dir(tx - a->tx, ty - a->ty);
    }
}

/* --- Walking pace --------------------------------------------------------- *
 * Ticks to cross one tile, at the 25 Hz logic rate.  Everything on the floor
 * moved a tile PER TICK before this existed - 25 tiles a second, which reads
 * as teleporting and gave the walk cycle (STAND/WALK1/WALK2) no time to play.
 * A tile is a stride, so these are stride times: ~3.5 tiles/s for a walking
 * agent, slower for a patrol taking its time, quicker under a chase. */
#define STEP_ROOKIE     7        /* the agent on an order: a brisk walk      */
#define STEP_ROOKIE_RUN 5        /* direct control / panic: he is moving     */
#define STEP_LOADED    11        /* wounded, or hauling the evidence box     */
#define STEP_PATROL     9        /* a guard walking his round, unhurried     */
#define STEP_CHASE      6        /* a guard who has seen something           */
#define STEP_CIVILIAN  11        /* an ambling bystander                     */
#define STEP_PANIC      7        /* ...who has just heard a shot             */

u8 actor_step_period(const Actor *a)
{
    if (a == NULL) return STEP_PATROL;
    if (a->type == ACTOR_ROOKIE) {
        if (g_game.rookie.flags & (RKF_INJURED | RKF_CARRYING)) return STEP_LOADED;
        if ((g_game.flags & GF_ACTION_MODE) ||
            (g_game.rookie.flags & RKF_PANIC)) return STEP_ROOKIE_RUN;
        return STEP_ROOKIE;
    }
    if (a->type == ACTOR_CIVILIAN)
        return (u8)(a->state == ST_FLEEING ? STEP_PANIC : STEP_CIVILIAN);
    switch (a->state) {                        /* guards, suspects, cops    */
        case ST_CHASING:
        case ST_FLEEING:   return STEP_CHASE;
        case ST_SEARCHING:
        case ST_ALERT:     return (u8)(STEP_PATROL - 1);
        default:           return STEP_PATROL;
    }
}

void actors_motion_tick(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        s16 ease;
        if (a->type == ACTOR_NONE) continue;
        if (a->step_cool > 0) a->step_cool--;
        if (a->ox == 0 && a->oy == 0) continue;   /* at rest: nothing to ease */
        /* Ease the visual offset home over one step period, so the figure
         * glides into the tile it has already logically entered.  The divide
         * is a table lookup: this ran 24 times a tick, and __divsi3 on a
         * 68000 is ~150 cycles for a value with about ten distinct answers. */
        {
            static const s16 k_ease[13] = {
                256, 4096, 2048, 1365, 1024, 819, 682, 585,   /* /0../7  */
                512, 455, 409, 372, 341                        /* /8../12 */
            };
            u8 per = actor_step_period(a);
            ease = (s16)(per < 13 ? k_ease[per] : ((s16)TILE_SIZE << 8) / per);
        }
        if (ease < 1) ease = 1;
        if (a->ox > 0) a->ox = (s16)(a->ox > ease ? a->ox - ease : 0);
        else if (a->ox < 0) a->ox = (s16)(a->ox < -ease ? a->ox + ease : 0);
        if (a->oy > 0) a->oy = (s16)(a->oy > ease ? a->oy - ease : 0);
        else if (a->oy < 0) a->oy = (s16)(a->oy < -ease ? a->oy + ease : 0);
    }
}

/* Commit a tile entry: arm the step timer and park the sub-tile offset back
 * on the tile just left, for the renderer to ease home. */
static void actor_enter_tile(Actor *a, int nx, int ny)
{
    int dx = nx - (int)a->tx, dy = ny - (int)a->ty;
    a->tx = (u8)nx;
    a->ty = (u8)ny;
    a->room = room_at(nx, ny);
    a->step_cool = actor_step_period(a);
    a->ox = (s16)(-dx * TILE_SIZE * 256);
    a->oy = (s16)(-dy * TILE_SIZE * 256);
}

int actor_try_step(Actor *a, int nx, int ny)
{
    if (a == NULL || a->step_cool > 0) return FALSE;
    if (nx == (int)a->tx && ny == (int)a->ty) return FALSE;
    if (tile_is_solid(nx, ny)) return FALSE;
    actor_face(a, nx, ny);
    actor_enter_tile(a, nx, ny);
    return TRUE;
}

/* Walk toward (tx,ty) THROUGH THE BUILDING, not through its walls: when the
 * goal is in another room, head for the doorway onto the next room of the
 * room-graph route and re-plan on every room change.  actor_step_toward is
 * a greedy beeline and stalls against the first wall in the way - which is
 * how a guard could stand grinding at a wall while his patrol waypoint sat
 * two rooms away, and how MOVE deadlocked on half of M01. */
int actor_walk_toward(Actor *a, int tx, int ty)
{
    u8 troom, next;
    if (a == NULL) return FALSE;
    troom = room_at(tx, ty);

    if (a->room != ID_NONE) {
        if (troom == ID_NONE || a->room == troom) {
            return actor_step_toward(a, tx, ty);  /* same room / open ground */
        }
        /* Re-plan on a room change OR when the goal moved to another room -
         * keying only on our own room let a guard who re-targeted while
         * standing still keep walking to the doorway computed for the old
         * goal. */
        if (a->wp_from != a->room || a->wp_goal != troom) {
            a->wp_from = a->room;
            a->wp_goal = troom;
            next = room_path_first(a->room, troom);
            a->wp_next = next;
            if (next == ID_NONE || next == a->room) {
                a->wp_next = ID_NONE;             /* no route known at all    */
                a->wp_tx = (u8)tx;
                a->wp_ty = (u8)ty;
            } else if (!room_link_tile(a->room, next, &a->wp_tx, &a->wp_ty)) {
                /* The graph says these rooms connect but no door tile was
                 * found on this room's edge (a wide opening, or a link the
                 * map draws as plain floor).  Head for the middle of the next
                 * room rather than the final target: aiming at the target
                 * from here walks into the wall between them, which is the
                 * beeline failure this router exists to remove. */
                Room *rn = &g_game.rooms[next];
                a->wp_tx = (u8)((int)rn->x + (int)rn->w / 2);
                a->wp_ty = (u8)((int)rn->y + (int)rn->h / 2);
            }
        }
        return actor_step_toward(a, a->wp_tx, a->wp_ty);
    }

    /* STANDING IN A DOORWAY.  Rooms do not own their door tiles - on every
     * map in the game every link tile is roomless - so this branch runs on
     * every threshold crossing.  It must NOT fall back to a beeline at the
     * target: from a doorway the straight line very often points back into
     * the room just left, and once back inside, wp_from still equals that
     * room, so nothing re-plans and the walker shuttles across the threshold
     * forever.  That oscillation hung MOVE on a fifth of the back half of the
     * campaign.  Press on INTO the room the route picked instead. */
    if (a->wp_next != ID_NONE && a->wp_next != troom && a->wp_next < MAX_ROOMS) {
        Room *rn = &g_game.rooms[a->wp_next];
        return actor_step_toward(a, (int)rn->x + (int)rn->w / 2,
                                    (int)rn->y + (int)rn->h / 2);
    }
    return actor_step_toward(a, tx, ty);          /* the goal's room: go to it */
}

int actor_step_toward(Actor *a, int tx, int ty)
{
    int sx, sy;
    if (a == NULL || (a->tx == tx && a->ty == ty)) {
        return FALSE;
    }
    sx = (tx > a->tx) - (tx < a->tx);          /* -1, 0, or +1 */
    sy = (ty > a->ty) - (ty < a->ty);

    actor_face(a, tx, ty);                     /* he turns even while paced */
    if (a->step_cool > 0) {
        return FALSE;                          /* mid-stride: not yet       */
    }

    /* Try the diagonal first, then fall back to a single axis so the actor
     * slides along walls rather than stalling.  Pure intra-room beeline; the
     * AI selects an in-room sub-target when the goal is in another room. */
    if (sx && sy && !tile_is_solid(a->tx + sx, a->ty + sy)) {
        actor_enter_tile(a, a->tx + sx, a->ty + sy);
    } else if (sx && !tile_is_solid(a->tx + sx, a->ty)) {
        actor_enter_tile(a, a->tx + sx, a->ty);
    } else if (sy && !tile_is_solid(a->tx, a->ty + sy)) {
        actor_enter_tile(a, a->tx, a->ty + sy);
    } else {
        return FALSE;                          /* boxed in this tick */
    }
    return TRUE;
}

/* ------------------------------------------------------------------------- *
 * Perception.
 * ------------------------------------------------------------------------- */

int actor_can_see(const Actor *watcher, int tx, int ty)
{
    int dx, dy, range;
    s32 d2;
    MapCell *tc;

    if (watcher == NULL || watcher->vision_arc == ARC_NONE) {
        return FALSE;
    }
    dx = tx - watcher->tx;
    dy = ty - watcher->ty;
    range = watcher->vision_range;

    /* Target standing in shadow is harder to make out. */
    tc = tilemap_cell(tx, ty);
    if (tc != NULL && (tc->flags & TF_SHADOW)) {
        range = range / 2 + 1;
    }
    /* The rookie's posture lowers his detection footprint. */
    {
        Actor *rk = actor_rookie();
        if (rk != NULL && rk->tx == tx && rk->ty == ty) {
            if (g_game.rookie.posture >= 2) {        /* prone */
                range -= 2;
            } else if (g_game.rookie.posture == 1) { /* crouch */
                range -= 1;
            }
            if (g_game.rookie.flags & RKF_HIDDEN) {
                return FALSE;                        /* in cover, unseen */
            }
        }
        if (range < 1) {
            range = 1;
        }
    }

    d2 = bw_dist2(tx, ty, watcher->tx, watcher->ty);
    if (d2 > (s32)range * range) {
        return FALSE;
    }
    if (!actor_facing_arc(watcher->dir, dx, dy, watcher->vision_arc)) {
        return FALSE;
    }
    return tilemap_los(watcher->tx, watcher->ty, tx, ty);
}

/* ------------------------------------------------------------------------- *
 * Per-tick dispatch.
 * ------------------------------------------------------------------------- */

void actors_step(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type == ACTOR_NONE || a->state == ST_DEAD) {
            continue;
        }
        if (a->inv_flags & ESCF_ESCORTEE) {
            continue;                    /* the escort system drives the informant */
        }
        switch (a->type) {
            case ACTOR_GUARD:       ai_guard_step(a);     break;
            case ACTOR_SUSPECT:     ai_suspect_step(a);   break;
            case ACTOR_CIVILIAN:    ai_civilian_step(a);  break;
            case ACTOR_CORRUPT_COP: ai_corruptcop_step(a);break;
            case ACTOR_WITNESS:     /* witnesses are passive until arrested */ break;
            case ACTOR_ROOKIE:      /* advanced by ai_rookie_step()        */ break;
            default: break;
        }
    }
}
