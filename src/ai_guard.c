/*
 * ai_guard.c - Guard / suspect / civilian / corrupt-cop AI and global alarm.
 *
 * PORTABLE.  Behaviour is room- and waypoint-scoped (TDD section 10).  The
 * steppers here are first-pass implementations: patrol, perceive, accumulate
 * suspicion, search, alert/chase, and escalate to corrupt police.  Tuning
 * constants live at the top so designers can balance without touching logic.
 */
#include "ai_guard.h"
#include "actors.h"
#include "tilemap.h"
#include "evidence.h"
#include "ai_rookie.h"
#include "combat.h"
#include "audio.h"

/* --- Tuning --------------------------------------------------------------- */
#define SUSP_GAIN_FAR     6     /* per-tick suspicion when glimpsing rookie   */
#define SUSP_DECAY        2     /* per-tick personal suspicion decay          */
#define SIGHT_CLOSE_D2    4     /* squared dist for instant alert             */
#define SEARCH_TICKS      (8 * TICKS_PER_SEC)
#define LOOK_TICKS        (2 * TICKS_PER_SEC)   /* dwell + look-around per point */
#define CHASE_LOSE_TICKS  (4 * TICKS_PER_SEC)
#define CORRUPT_DELAY     (60 * TICKS_PER_SEC) /* alarm-high grace period     */
#define ALARM_SIGHTING    80
#define ALARM_CIV_WITNESS 30    /* a spooked bystander's cry nudges the alarm */
#define WITNESS_HEAT      12    /* legal exposure from being seen operating   */
#define WAYPOINT_PAUSE    (1 * TICKS_PER_SEC)
#define GF_GUARD_WARNED   0x0002  /* actor script_flags: shouted the warning */

/* ------------------------------------------------------------------------- *
 * Helpers.
 * ------------------------------------------------------------------------- */

/* TRUE if any actor is currently in an alerted/hunting state (gates decay). */
static int actors_any_alert(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        u8 st = g_game.actors[i].state;
        if (g_game.actors[i].type == ACTOR_NONE) {
            continue;
        }
        if (st == ST_ALERT || st == ST_CHASING || st == ST_SEARCHING) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Find a tile flagged TF_EXIT for spawning reinforcements; falls back to a
 * corner if a mission has none (it always should). */
static void find_entry_tile(u8 *out_tx, u8 *out_ty)
{
    int x, y;
    for (y = 0; y < g_game.map_h; ++y) {
        for (x = 0; x < g_game.map_w; ++x) {
            MapCell *c = tilemap_cell(x, y);
            if (c != NULL && (c->flags & TF_EXIT)) {
                *out_tx = (u8)x;  *out_ty = (u8)y;
                return;
            }
        }
    }
    *out_tx = 1;  *out_ty = 1;
}

/* Centre tile of a room's bounding box. */
static void room_center(u8 room, u8 *cx, u8 *cy)
{
    if (room < MAX_ROOMS) {
        Room *r = &g_game.rooms[room];
        *cx = (u8)(r->x + r->w / 2);
        *cy = (u8)(r->y + r->h / 2);
    } else {
        *cx = *cy = 1;
    }
}

/* A neighbouring room to sweep next during a search, or ID_NONE. */
static u8 neighbour_to_search(Actor *a)
{
    u8 base = a->room;
    if (base < MAX_ROOMS && g_game.rooms[base].neighbour_count > 0) {
        return g_game.rooms[base].neighbours[0];
    }
    return ID_NONE;
}

/* A confirmed sighting pulls other guards/cops within earshot toward the
 * rookie's last position - the building reacts, not just one man. */
static void alert_nearby_guards(Actor *seer)
{
    Actor *rk = actor_rookie();
    u8 i;
    if (rk == NULL) {
        return;
    }
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->id == seer->id) {
            continue;
        }
        if (a->type != ACTOR_GUARD && a->type != ACTOR_CORRUPT_COP) {
            continue;
        }
        if (a->state == ST_DEAD || a->state == ST_CHASING || a->state == ST_ALERT) {
            continue;
        }
        if (bw_dist2(a->tx, a->ty, seer->tx, seer->ty) <= 100) {   /* ~10 tiles */
            a->suspicion = (u8)BW_MIN(a->suspicion + 40, METER_MAX);
            guard_investigate(a, rk->tx, rk->ty);
        }
    }
}

/* Step an actor one tile along its assigned patrol route, advancing waypoints
 * with loop / ping-pong / once semantics. */
static void guard_patrol(Actor *a)
{
    PatrolRoute *r;
    Waypoint *wp;

    if (a->route >= MAX_ROUTES) {
        return;                                /* stationary post */
    }
    r = &g_game.routes[a->route];
    if (r->count == 0) {
        return;
    }
    if (a->wait > 0) {
        a->wait--;
        return;
    }
    wp = &r->pts[a->wp];
    if (a->tx == wp->tx && a->ty == wp->ty) {
        /* Reached the current waypoint: pick the next per the loop mode. */
        if (r->loop == 1) {                    /* loop */
            a->wp = (u8)((a->wp + 1) % r->count);
        } else if (r->loop == 2) {             /* once then idle */
            if (a->wp + 1 < r->count) {
                a->wp++;
            } else {
                actor_set_state(a, ST_IDLE);
            }
        } else {                               /* ping-pong */
            /* script_flags bit0 stores the direction of travel. */
            if (a->script_flags & 1) {
                if (a->wp == 0) { a->script_flags &= ~1u; a->wp++; }
                else a->wp--;
            } else {
                if (a->wp + 1 >= r->count) { a->script_flags |= 1u; a->wp--; }
                else a->wp++;
            }
        }
        a->wait = WAYPOINT_PAUSE;
        return;
    }
    actor_walk_toward(a, wp->tx, wp->ty);
}

/* ------------------------------------------------------------------------- *
 * Guards.
 * ------------------------------------------------------------------------- */

void ai_guard_step(Actor *a)
{
    Actor *rk = actor_rookie();
    int sees = FALSE;
    s32 d2 = 0x7fffffff;

    if (rk != NULL && rk->state != ST_DEAD) {
        sees = actor_can_see(a, rk->tx, rk->ty);
        d2 = bw_dist2(a->tx, a->ty, rk->tx, rk->ty);
    }

    switch (a->state) {
        case ST_IDLE:
        case ST_PATROL:
            guard_patrol(a);
            if (sees) {
                if (d2 <= SIGHT_CLOSE_D2) {
                    /* Caught in the open at point-blank range. */
                    actor_set_state(a, ST_CHASING);
                    a->alert_target = rk->id;
                    a->target_tx = rk->tx;  a->target_ty = rk->ty;
                    alarm_raise(ALARM_SIGHTING);
                    alert_nearby_guards(a);     /* the building reacts */
                    audio_sfx(SFX_SPOTTED);     /* sharp: caught in the open */
                    bw_log("Contact! Guard has eyes on the agent.");
                } else {
                    a->suspicion = (u8)BW_MIN(a->suspicion + SUSP_GAIN_FAR, METER_MAX);
                    if (a->suspicion == SUSP_GAIN_FAR) {
                        audio_sfx(SFX_SUSPICION_RISE);
                    }
                    if (a->suspicion >= SEARCH_TRIGGER) {
                        guard_investigate(a, rk->tx, rk->ty);
                    }
                }
            } else if (a->suspicion > 0) {
                a->suspicion -= BW_MIN(a->suspicion, (u8)SUSP_DECAY);
            }
            break;

        case ST_SEARCHING:
            if (sees) {
                actor_set_state(a, ST_CHASING);
                a->alert_target = rk->id;
                a->target_tx = rk->tx;  a->target_ty = rk->ty;
                alarm_raise(ALARM_SIGHTING);
                alert_nearby_guards(a);
                bw_log("Guard reacquired the agent.");
                break;
            }
            /* Multi-point sweep: walk to the point, look around, then advance
             * to a neighbouring room before giving up (TDD section 10.3). */
            if (a->tx != a->target_tx || a->ty != a->target_ty) {
                actor_walk_toward(a, a->target_tx, a->target_ty);
            } else {
                a->wait++;
                if ((a->wait & 7) == 0) {
                    a->dir = (u8)((a->dir + 2) & 7);   /* sweep the cone */
                }
                if (a->wait >= LOOK_TICKS) {
                    a->wait = 0;
                    a->wp++;
                    if (a->wp == 1) {
                        u8 nb = neighbour_to_search(a);
                        if (nb != ID_NONE) {
                            u8 cx, cy;
                            room_center(nb, &cx, &cy);
                            a->target_tx = cx;  a->target_ty = cy;
                            bw_log("Guard: checking the next room.");
                        } else {
                            a->wp = 2;             /* nothing adjacent to check */
                        }
                    }
                }
            }
            a->timer++;
            if (a->timer >= SEARCH_TICKS || a->wp >= 2) {
                actor_set_state(a, ST_PATROL);
                a->wp = 0;
                a->suspicion = (u8)(a->suspicion / 2);
                bw_log("Guard found nothing. Back to his post.");
            }
            break;

        case ST_ALERT:
        case ST_CHASING:
            if (sees) {
                a->target_tx = rk->tx;  a->target_ty = rk->ty;
                a->timer = 0;
            } else {
                a->timer++;
                a->script_flags &= (u16)~GF_GUARD_WARNED;   /* lost him: reset the warning */
                if (a->timer >= CHASE_LOSE_TICKS) {
                    guard_investigate(a, a->target_tx, a->target_ty);
                    break;
                }
            }
            /* The One Gun rule (doc 08 s2): an exposed agent seen at range - not
             * point-blank - draws one shouted warning, then a shot.  A shot is a
             * catastrophe (combat.c): lockdown, tainted case, a wounded (then
             * dead) agent.  A good player never lets it get here. */
            {
                s32 gd2 = (rk != NULL) ? bw_dist2(a->tx, a->ty, rk->tx, rk->ty)
                                       : 0x7fffffff;
                int in_gun = sees && rk != NULL && rk->state != ST_DEAD &&
                             !(g_game.rookie.flags & RKF_HIDDEN) &&
                             gd2 >= GUN_MIN_D2 && gd2 <= GUN_RANGE_D2;
                if (in_gun) {
                    if (!(a->script_flags & GF_GUARD_WARNED)) {
                        a->script_flags |= GF_GUARD_WARNED;
                        a->wait = GUN_WARN_TICKS;
                        audio_sfx(SFX_SHOUT);   /* the warning before the shot */
                        bw_log("Guard: FREEZE! Hands where I can see them!");
                    } else if (a->wait > 0) {
                        a->wait--;
                    } else {
                        combat_shoot_rookie(a);
                        a->wait = GUN_REFIRE;      /* a pinned agent gets a second */
                    }
                    break;                         /* holding at gunpoint, not closing */
                }
            }
            actor_walk_toward(a, a->target_tx, a->target_ty);
            /* Hands on: an unhidden agent at point-blank range is taken down,
             * so a chase has a terminal state (mission_step turns the dead
             * rookie into RESULT_FAIL / FAIL_AGENT_DOWN). */
            if (rk != NULL && rk->state != ST_DEAD &&
                !(g_game.rookie.flags & RKF_HIDDEN) &&
                bw_dist2(a->tx, a->ty, rk->tx, rk->ty) <= 1) {
                audio_sfx(SFX_SPOTTED);
                combat_take_rookie(0);          /* hands-on: kill or capture */
            }
            break;

        default:
            break;
    }
}

void guard_investigate(Actor *a, int tx, int ty)
{
    actor_set_state(a, ST_SEARCHING);
    a->target_tx = (u8)tx;
    a->target_ty = (u8)ty;
    a->timer = 0;
    a->wp = 0;                 /* sweep phase 0: the last-seen tile */
    a->wait = 0;
    bw_log("Guard heard something. Investigating.");
}

/* ------------------------------------------------------------------------- *
 * Suspects.
 * ------------------------------------------------------------------------- */

void ai_suspect_step(Actor *a)
{
    /* The suspect is the photo/bug subject while calm.  Once the building is
     * alarmed he bolts to destroy records (TDD section 10.5). */
    if (a->state == ST_IDLE) {
        if (g_game.alarm >= SUSPICION_ALARM) {
            Evidence *ev = evidence_find_in_room(a->room);
            actor_set_state(a, ST_FLEEING);
            if (ev != NULL) {
                /* Head for the room's evidence anchor to burn it. */
                a->target_tx = a->tx;       /* STUB M4: store anchor tile */
                a->target_ty = a->ty;
            }
            bw_log("Malone is moving. He knows.");
        }
        return;
    }
    if (a->state == ST_FLEEING) {
        /* Reaching the anchor spoils the room's evidence; reaching a phone
         * room wipes financial records. */
        evidence_spoil_at(a->tx, a->ty);
        actor_walk_toward(a, a->target_tx, a->target_ty);
        /* STUB M4: route to RF_HAS_PHONE room, then mark records wiped. */
    }
}

/* ------------------------------------------------------------------------- *
 * Civilians.
 * ------------------------------------------------------------------------- */

/* Is the agent doing something a passer-by would clock as trouble?  Covert work
 * (planting a bug, a photo) reads as a man loitering; a shakedown, an arrest, or
 * open panic reads as a crime in progress.  Tucked in cover, he's just not seen. */
static int rookie_is_conspicuous(void)
{
    RookieState *rk = &g_game.rookie;
    if (rk->flags & RKF_HIDDEN) return FALSE;
    if (rk->flags & RKF_PANIC)  return TRUE;
    return rk->active_cmd == CMD_ARREST || rk->active_cmd == CMD_INTERROGATE;
}

void ai_civilian_step(Actor *a)
{
    Actor *rk = actor_rookie();

    /* A bystander who catches the agent mid-act startles: bolts for the door and
     * raises a cry.  That leaves a witness on the record (legal heat), nudges the
     * alarm, and rattles the rookie.  Fires once - fleeing latches the state. */
    if (a->state != ST_FLEEING && rk != NULL && rk->state != ST_DEAD &&
        rookie_is_conspicuous() && actor_can_see(a, rk->tx, rk->ty)) {
        int h = (int)g_game.legal_heat + WITNESS_HEAT;
        actor_set_state(a, ST_FLEEING);
        find_entry_tile(&a->target_tx, &a->target_ty);
        a->suspicion = METER_MAX;              /* now a named witness */
        g_game.legal_heat = (u8)BW_MIN(h, METER_MAX);
        alarm_raise(ALARM_CIV_WITNESS);
        rookie_add_stress(10);
        audio_sfx(SFX_SPOTTED);
        bw_log("A bystander saw that. Word travels.");
        return;
    }

    /* Calm civilians work/wander; a high alarm makes them flee toward an exit. */
    if (g_game.alarm >= SUSPICION_ALARM && a->state != ST_FLEEING) {
        actor_set_state(a, ST_FLEEING);
        find_entry_tile(&a->target_tx, &a->target_ty);
        bw_log("Dock worker is panicking.");
    }
    if (a->state == ST_FLEEING) {
        actor_walk_toward(a, a->target_tx, a->target_ty);
    } else if (a->route < MAX_ROUTES) {
        guard_patrol(a);                       /* wander a benign route */
    }
}

/* ------------------------------------------------------------------------- *
 * Corrupt police.
 * ------------------------------------------------------------------------- */

void ai_corruptcop_step(Actor *a)
{
    Actor *rk = actor_rookie();
    /* Corrupt cops both hunt the rookie and erase evidence on the way. */
    evidence_spoil_at(a->tx, a->ty);
    if (rk != NULL && rk->state != ST_DEAD) {
        a->target_tx = rk->tx;
        a->target_ty = rk->ty;
        actor_set_state(a, ST_CHASING);
        actor_walk_toward(a, a->target_tx, a->target_ty);
        /* Cornering the rookie ends the run (same terminal rule as guards). */
        if (!(g_game.rookie.flags & RKF_HIDDEN) &&
            bw_dist2(a->tx, a->ty, rk->tx, rk->ty) <= 1) {
            audio_sfx(SFX_SPOTTED);
            combat_take_rookie(0);              /* the dirty cops got to him */
        }
    }
}

/* ------------------------------------------------------------------------- *
 * Global alarm.
 * ------------------------------------------------------------------------- */

void alarm_raise(u8 amount)
{
    int v = (int)g_game.alarm + amount;
    g_game.alarm = (u8)BW_MIN(v, METER_MAX);

    if (g_game.alarm >= 120) {
        audio_set_intensity(MUS_ALARM);
    } else if (g_game.alarm >= 60) {
        audio_set_intensity(MUS_TENSE);
    }
    /* The no-trace latch (doc 05, M03): a glimpse is survivable, but the moment
     * the block actually turns it is a trace the Firm will find after you go. */
    if (g_game.alarm >= 60) {
        g_game.flags |= GF_TRACE_LEFT;
    }
    if (g_game.alarm >= SUSPICION_ALARM && g_game.corrupt_timer == 0) {
        g_game.corrupt_timer = CORRUPT_DELAY;
        bw_radio("Radio: units inbound. Move.");
    }
}

void alarm_step(void)
{
    if (!actors_any_alert()) {
        if (g_game.alarm > 0) {
            g_game.alarm--;
        }
        if (g_game.suspicion > 0) {
            g_game.suspicion--;
        }
    }

    if (g_game.corrupt_timer > 0) {
        if (g_game.alarm < SUSPICION_ALARM / 2) {
            /* The building calmed before the grace period expired. */
            g_game.corrupt_timer = 0;
            audio_set_intensity(MUS_TENSE);
            bw_log("Chatter dying down. They stood down.");
        } else {
            g_game.corrupt_timer--;
            if (g_game.corrupt_timer == 0) {
                u8 ex, ey;
                Actor *cop;
                find_entry_tile(&ex, &ey);
                cop = actor_spawn(ACTOR_CORRUPT_COP, ex, ey);
                if (cop != NULL) {
                    cop->vision_range = 6;
                    cop->vision_arc = ARC_WIDE;
                    actor_set_state(cop, ST_CHASING);
                }
                audio_sfx(SFX_ALARM);
                bw_log("Corrupt police are in the building. Pull out NOW.");
            }
        }
    }
}
