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

int actor_step_toward(Actor *a, int tx, int ty)
{
    int sx, sy;
    if (a == NULL || (a->tx == tx && a->ty == ty)) {
        return FALSE;
    }
    sx = (tx > a->tx) - (tx < a->tx);          /* -1, 0, or +1 */
    sy = (ty > a->ty) - (ty < a->ty);

    actor_face(a, tx, ty);

    /* Try the diagonal first, then fall back to a single axis so the actor
     * slides along walls rather than stalling.  Pure intra-room beeline; the
     * AI selects an in-room sub-target when the goal is in another room. */
    if (sx && sy && !tile_is_solid(a->tx + sx, a->ty + sy)) {
        a->tx = (u8)(a->tx + sx);
        a->ty = (u8)(a->ty + sy);
    } else if (sx && !tile_is_solid(a->tx + sx, a->ty)) {
        a->tx = (u8)(a->tx + sx);
    } else if (sy && !tile_is_solid(a->tx, a->ty + sy)) {
        a->ty = (u8)(a->ty + sy);
    } else {
        return FALSE;                          /* boxed in this tick */
    }
    a->room = room_at(a->tx, a->ty);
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
