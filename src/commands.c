/*
 * commands.c - Player command issue and execution (PORTABLE).
 *
 * The van UI arms a (command, target); command_issue runs it through the
 * rookie's sanity gate and obedience roll; an accepted order becomes the
 * rookie's active command and command_step advances it each tick, emitting
 * evidence captures, objective completions, and log lines.  Matches the 10-verb
 * menu in TDD section A and the slice rules in docs/03_VERTICAL_SLICE.md.
 */
#include "commands.h"
#include "actors.h"
#include "tilemap.h"
#include "evidence.h"
#include "mission.h"
#include "ai_rookie.h"
#include "ai_guard.h"   /* alarm_raise() for fatigue-noise feedback */
#include "wire.h"      /* PLANT_BUG arms the room's wire channel */
#include "vanheat.h"   /* each order is a transmission that heats the van */
#include "sparrow.h"    /* the rookie speaks at the beats that reveal him */
#include "door.h"      /* locked doors: pick with SEARCH, wedge with USE */
#include "escort.h"    /* the rescue runs during direct control */
#include "camera.h"    /* the camera grid watches under direct control */
#include "exfil.h"     /* carry the box out: pick up on SEARCH, deliver at exit */
#include "sound.h"     /* noise as a designed system */
#include "audio.h"

/* Command execution phases stored in RookieState.cmd_phase. */
#define PHASE_DELAY 0    /* hesitation / wind-up                              */
#define PHASE_RUN   1    /* actually performing the command                  */

/* Action durations in ticks. */
#define DUR_PLANT  (3 * TICKS_PER_SEC)
#define DUR_PHOTO  (1 * TICKS_PER_SEC)
#define DUR_SEARCH (2 * TICKS_PER_SEC)
#define DUR_WAIT   (2 * TICKS_PER_SEC)
#define DUR_SHADOW (4 * TICKS_PER_SEC)   /* clean-tail ticks to gain intel */
#define SHADOW_MAX_D2 100                /* lose the tail beyond ~10 tiles */
#define DUR_INTERROGATE (3 * TICKS_PER_SEC)
#define DUR_ARREST      (2 * TICKS_PER_SEC)

/* --- Names --------------------------------------------------------------- */

static const char *k_cmd_names[CMD_COUNT] = {
    "----",  "MOVE",   "WAIT",   "HIDE",   "SEARCH",
    "BUG",   "PHOTO",  "INTERR", "ARREST", "RETREAT", "DIVERT", "SHADOW"
};

const char *command_name(u8 cmd)
{
    return (cmd < CMD_COUNT) ? k_cmd_names[cmd] : "----";
}

/* --- Helpers ------------------------------------------------------------- */

/* TRUE if any live hunter currently sees tile (tx,ty) (for risk + chain). */
static int tile_is_watched(int tx, int ty)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if ((a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP ||
             a->type == ACTOR_SUSPECT) && a->state != ST_DEAD) {
            if (actor_can_see(a, tx, ty)) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* The nearest live suspect within tail range of the rookie, or NULL. */
static Actor *shadow_target(const Actor *r)
{
    Actor *best = NULL;
    s32 bd = SHADOW_MAX_D2 + 1;
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type == ACTOR_SUSPECT && a->state != ST_DEAD) {
            s32 d = bw_dist2(r->tx, r->ty, a->tx, a->ty);
            if (d < bd) { bd = d; best = a; }
        }
    }
    return best;
}

/* A live suspect standing right next to the rookie (within one tile), or NULL. */
static Actor *adjacent_suspect(const Actor *r)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type == ACTOR_SUSPECT && a->state != ST_DEAD &&
            bw_dist2(r->tx, r->ty, a->tx, a->ty) <= 2) {
            return a;
        }
    }
    return NULL;
}

/* The suspect with a clear line from the rookie, or NULL. */
static Actor *photo_subject(const Actor *r)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type == ACTOR_SUSPECT && a->state != ST_DEAD &&
            tilemap_los(r->tx, r->ty, a->tx, a->ty) &&
            bw_dist2(r->tx, r->ty, a->tx, a->ty) <= 36) {
            return a;
        }
    }
    return NULL;
}

static void command_finish(void)
{
    g_game.rookie.active_cmd = CMD_NONE;
    g_game.rookie.cmd_phase = PHASE_DELAY;
    g_game.rookie.cmd_timer = 0;
}

/* TRUE while an alerted guard/cop is hunting within ~8 tiles of the rookie. */
static int action_threat_active(void)
{
    Actor *rk = actor_rookie();
    u8 i;
    if (rk == NULL) {
        return FALSE;
    }
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if ((a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP) &&
            (a->state == ST_ALERT || a->state == ST_CHASING)) {
            if (bw_dist2(a->tx, a->ty, rk->tx, rk->ty) <= 64) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* --- Risk ---------------------------------------------------------------- */

u8 command_risk(u8 cmd, int tx, int ty)
{
    int base;
    switch (cmd) {
        case CMD_MOVE:       base = 40;  break;
        case CMD_SEARCH:     base = 70;  break;
        case CMD_PLANT_BUG:  base = 90;  break;
        case CMD_PHOTO:      base = 80;  break;
        case CMD_INTERROGATE:base = 120; break;
        case CMD_ARREST:     base = 180; break;
        case CMD_RETREAT:    base = 30;  break;
        case CMD_SHADOW:     base = 50;  break;
        default:             base = 10;  break;   /* WAIT, HIDE, USE */
    }
    base += g_game.alarm / 3;
    if (tile_is_watched(tx, ty)) {
        base += 60;
    }
    return (u8)BW_CLAMP(base, 0, 255);
}

/* --- Availability (menu greying) ----------------------------------------- */

int command_available(u8 cmd)
{
    Actor *r = actor_rookie();
    if (r == NULL || r->state == ST_DEAD) {
        return FALSE;
    }
    switch (cmd) {
        case CMD_MOVE:
        case CMD_WAIT:
        case CMD_HIDE:
        case CMD_RETREAT:
            return TRUE;

        case CMD_PLANT_BUG: {
            Room *room = (r->room < MAX_ROOMS) ? &g_game.rooms[r->room] : NULL;
            return (g_game.rookie.flags & RKF_HASBUG) && room != NULL &&
                   (room->flags & RF_OFFICE);
        }
        case CMD_PHOTO:
            return (g_game.rookie.flags & RKF_HASCAMERA) &&
                   photo_subject(r) != NULL;

        case CMD_SEARCH: {
            MapCell *c = tilemap_cell(r->tx, r->ty);
            return c != NULL && (c->flags & (TF_INTERACT | TF_EVIDENCE));
        }
        case CMD_SHADOW:
            return shadow_target(r) != NULL;   /* a suspect within tail range */

        case CMD_INTERROGATE:
        case CMD_ARREST:
            return adjacent_suspect(r) != NULL;  /* a suspect cornered */

        case CMD_USE_ITEM:
            return TRUE;                         /* DIVERT: toss a distraction */

        default:
            return FALSE;
    }
}

/* --- Issue --------------------------------------------------------------- */

void command_issue(u8 cmd, int tx, int ty)
{
    RookieState *rk = &g_game.rookie;
    Actor *r = actor_rookie();
    u8 risk;
    int roll;

    if (r == NULL || r->state == ST_DEAD || cmd == CMD_NONE) {
        return;
    }
    /* RETREAT while an alerted hunter is closing hands the player direct
     * control of the rookie (GS_ACTION). */
    if (cmd == CMD_RETREAT && action_threat_active()) {
        g_game.flags |= GF_ACTION_MODE;
        bw_log("Under fire. Taking direct control.");
        return;
    }
    if (!command_available(cmd)) {
        bw_log("Not possible from here.");
        return;
    }

    /* Legality / sanity gate: a kill-box order is refused outright. */
    if (rookie_order_is_suicidal(cmd, tx, ty)) {
        sparrow_say(SP_REFUSE);
        rk->disobey_cool = (u8)(2 * TICKS_PER_SEC);
        return;
    }

    risk = command_risk(cmd, tx, ty);
    roll = rookie_obedience_roll(cmd, risk);
    if (roll == 0) {
        sparrow_say(SP_REFUSE);
        return;
    }

    /* Accepted (obey) or delayed (hesitate). */
    rk->active_cmd = cmd;
    r->target_tx = (u8)tx;
    r->target_ty = (u8)ty;
    if (cmd < CMD_COUNT) {
        g_game.cmd_uses[cmd]++;     /* remember how the player played */
    }
    vanheat_add(VANHEAT_ORDER);     /* every order is a transmission */
    if (cmd != CMD_HIDE) {
        rk->flags &= ~RKF_HIDDEN;              /* breaking cover to act */
    }

    if (roll == 1) {
        rk->cmd_phase = PHASE_DELAY;
        rk->cmd_timer = (u16)(1 * TICKS_PER_SEC + bw_rand_range(TICKS_PER_SEC));
        sparrow_say(SP_HESITATE);
    } else {
        rk->cmd_phase = PHASE_RUN;
        rk->cmd_timer = 0;
        audio_sfx(SFX_RADIO_CLICK);
        if (cmd == CMD_WAIT || cmd == CMD_HIDE) {
            sparrow_say(SP_HOLDING);        /* settling in to wait it out */
        } else if (cmd == CMD_RETREAT) {
            sparrow_say(SP_EXTRACT);        /* heading for the way out */
        }
    }
}

/* --- Execute ------------------------------------------------------------- */

void command_step(void)
{
    RookieState *rk = &g_game.rookie;
    Actor *r = actor_rookie();

    if (r == NULL || r->state == ST_DEAD || rk->active_cmd == CMD_NONE) {
        return;
    }

    /* Hesitation wind-up: count down, then begin. */
    if (rk->cmd_phase == PHASE_DELAY) {
        if (rk->cmd_timer > 0) {
            rk->cmd_timer--;
            return;
        }
        rk->cmd_phase = PHASE_RUN;
        audio_sfx(SFX_RADIO_CLICK);
    }

    switch (rk->active_cmd) {
        case CMD_MOVE:
        case CMD_RETREAT:
            if (r->tx == r->target_tx && r->ty == r->target_ty) {
                if (rk->active_cmd == CMD_RETREAT) {
                    MapCell *c = tilemap_cell(r->tx, r->ty);
                    if (c != NULL && (c->flags & TF_EXIT)) {
                        exfil_try_deliver();      /* the box goes out with him */
                        objective_complete(OBJ_EXTRACT, g_game.rookie_id);
                        bw_log("Rookie is out. Good work.");
                    }
                }
                command_finish();
            } else if ((rk->flags & (RKF_INJURED | RKF_CARRYING)) &&
                       (g_game.mission_clock & 1)) {
                /* A wounded agent limps, and a loaded one hauls: half speed. */
            } else {
                actor_step_toward(r, r->target_tx, r->target_ty);
                /* A footstep barely carries - only a guard almost on top of him
                 * hears it (and not while he's tucked in cover). */
                if (!(rk->flags & RKF_HIDDEN)) {
                    sound_emit(r->tx, r->ty, SND_FOOTSTEP);
                }
                /* Fatigue makes him noisy: a clipped crate draws attention. */
                if (rk->fatigue > 120 && bw_chance((u8)(rk->fatigue / 4))) {
                    bw_log("Rookie clips a crate. That was loud.");
                    sound_emit(r->tx, r->ty, SND_CRATE);
                }
            }
            break;

        case CMD_WAIT:
            if (rk->cmd_timer == 0) {
                rk->cmd_timer = DUR_WAIT;       /* re-used as a hold counter */
            }
            if (--rk->cmd_timer == 0) {
                command_finish();
            }
            break;

        case CMD_SHADOW: {
            Actor *sus = shadow_target(r);
            if (sus == NULL) {                  /* lost him */
                bw_log("Lost him. Tail's blown.");
                command_finish();
                break;
            }
            r->target_tx = sus->tx;
            r->target_ty = sus->ty;
            {
                s32 d2 = bw_dist2(r->tx, r->ty, sus->tx, sus->ty);
                if (d2 > 6) {                   /* keep ~2 tiles back: close up */
                    actor_step_toward(r, sus->tx, sus->ty);
                } else if (d2 < 2) {
                    bw_log("Too close - ease off before he makes you.");
                }
                /* A clean tail - eyes on him, not too close, unseen - pays off. */
                if (d2 >= 2 && tilemap_los(r->tx, r->ty, sus->tx, sus->ty) &&
                    !tile_is_watched(r->tx, r->ty)) {
                    if (++rk->cmd_timer >= DUR_SHADOW) {
                        tilemap_reveal(sus->tx, sus->ty, 3);  /* his route + room */
                        rookie_add_trust(2);
                        audio_sfx(SFX_CAMERA_SHUTTER);
                        bw_log("Tail's solid. We know where he's headed.");
                        command_finish();
                    }
                }
            }
            break;
        }

        case CMD_HIDE: {
            if (rk->flags & RKF_CARRYING) {
                bw_log("Can't tuck into cover - not with the box.");
            } else {
                rk->flags |= RKF_HIDDEN;
                actor_set_state(r, ST_HIDDEN);
                bw_log("Rookie is in cover, holding.");
            }
            command_finish();
            break;
        }

        case CMD_SEARCH:
            /* A locked door adjacent to the agent is picked instead of a
             * search: work it tick by tick (noisy, slower the greener he is),
             * and finish the moment it springs. */
            {
                static const s8 dx4[4] = { 0, 0, -1, 1 };
                static const s8 dy4[4] = { -1, 1, 0, 0 };
                int k;
                for (k = 0; k < 4; ++k) {
                    if (door_blocks(r->tx + dx4[k], r->ty + dy4[k]) &&
                        door_at(r->tx + dx4[k], r->ty + dy4[k])->state == DOOR_LOCKED) {
                        if (door_pick_step(r->tx + dx4[k], r->ty + dy4[k],
                                           rk->search)) {
                            bw_log("The lock gives. Door's open.");
                            command_finish();
                        }
                        return;                 /* still working (or just done) */
                    }
                }
            }
            if (rk->cmd_timer < DUR_SEARCH) {
                rk->cmd_timer++;
                break;
            }
            {
                MapCell *c = tilemap_cell(r->tx, r->ty);
                if (c != NULL && (c->flags & TF_EVIDENCE) &&
                    bw_chance(g_game.rookie.search)) {
                    if (exfil_try_pickup()) {
                        /* A carry-out object: hoisted, not bagged (exfil.c). */
                        audio_sfx(SFX_EVIDENCE_FOUND);
                    } else {
                        Evidence *ev = evidence_find_in_room(r->room);
                        u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                        if (ev != NULL) {
                            evidence_capture(ev->type, ID_NONE, r->room, chain);
                            objective_complete(OBJ_COLLECT, ev->evidence_id);
                        }
                        if (chain) {
                            rookie_add_trust(3);   /* a clean lift builds trust */
                        }
                        audio_sfx(SFX_EVIDENCE_FOUND);
                        sparrow_say(SP_CAPTURE);
                    }
                } else {
                    bw_log("Nothing here worth the risk.");
                }
            }
            command_finish();
            break;

        case CMD_PLANT_BUG:
            if (rk->cmd_timer < DUR_PLANT) {
                rk->cmd_timer++;
                break;
            }
            {
                u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                rk->flags &= ~RKF_HASBUG;
                /* Wire missions: planting arms the room's CHANNEL - the
                 * recording itself must be earned at the console (tape
                 * rolling while they talk).  Missions without a wire script
                 * keep the legacy instant capture. */
                if (!wire_channel_arm_room(r->room, chain)) {
                    evidence_capture(EV_BUG_RECORDING, ID_NONE, r->room, chain);
                }
                objective_complete(OBJ_PLANT_BUG, r->room);
                if (chain) {
                    rookie_add_trust(3);
                }
                audio_sfx(SFX_BUG_PLANTED);
                bw_log("Bug is live. Audio feed open.");
            }
            command_finish();
            break;

        case CMD_PHOTO:
            if (rk->cmd_timer < DUR_PHOTO) {
                rk->cmd_timer++;
                break;
            }
            {
                Actor *subj = photo_subject(r);
                if (subj != NULL) {
                    u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                    evidence_capture(EV_PHOTO, subj->id, subj->room, chain);
                    objective_complete(OBJ_PHOTO, subj->id);
                    if (chain) {
                        rookie_add_trust(3);
                    }
                    audio_sfx(SFX_CAMERA_SHUTTER);
                    sparrow_say(SP_CAPTURE);
                } else {
                    bw_log("Lost the line. No shot.");
                }
            }
            command_finish();
            break;

        case CMD_INTERROGATE:
            if (rk->cmd_timer < DUR_INTERROGATE) {
                rk->cmd_timer++;
                break;
            }
            {
                Actor *sus = adjacent_suspect(r);
                if (sus != NULL) {
                    /* A statement taken under pressure: it counts, but the
                     * coercion adds legal heat and rattles the rookie. */
                    u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                    evidence_capture(EV_WITNESS, sus->id, sus->room, chain);
                    objective_complete(OBJ_INTERROGATE, sus->id);
                    g_game.legal_heat = (u8)BW_MIN(g_game.legal_heat + 15, 255);
                    rookie_add_stress(20);
                    audio_sfx(SFX_EVIDENCE_FOUND);
                    bw_log("He talked. On tape - but we leaned on him.");
                } else {
                    bw_log("He slipped before the rookie could brace him.");
                }
            }
            command_finish();
            break;

        case CMD_ARREST:
            if (rk->cmd_timer < DUR_ARREST) {
                rk->cmd_timer++;
                break;
            }
            {
                Actor *sus = adjacent_suspect(r);
                if (sus != NULL) {
                    int cause = evidence_total_score() > 0;   /* probable cause? */
                    actor_set_state(sus, ST_DEAD);            /* off the board, in custody */
                    objective_complete(OBJ_ARREST, sus->id);
                    alarm_raise(50);                          /* an arrest is loud */
                    if (cause) {
                        rookie_add_trust(4);
                        bw_log("He's in custody. The cause holds.");
                    } else {
                        g_game.legal_heat = (u8)BW_MIN(g_game.legal_heat + 60, 255);
                        bw_log("Cuffed him with nothing on him. That won't hold.");
                    }
                    audio_sfx(SFX_SPOTTED);
                } else {
                    bw_log("He was gone before the cuffs came out.");
                }
            }
            command_finish();
            break;

        case CMD_USE_ITEM: {
            /* Standing next to an open door, USE wedges it shut behind you -
             * a pursuer has to route around for a few seconds.  Otherwise it is
             * DIVERT: toss a distraction that pulls nearby guards to look. */
            int tx = r->target_tx, ty = r->target_ty;
            u8 i, pulled = 0;
            if (door_wedge_adjacent(r->tx, r->ty)) {
                bw_log("Door wedged. That'll hold them a moment.");
                command_finish();
                break;
            }
            for (i = 0; i < MAX_ACTORS; ++i) {
                Actor *a = &g_game.actors[i];
                if ((a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP) &&
                    a->state != ST_DEAD && a->state != ST_CHASING &&
                    bw_dist2(a->tx, a->ty, tx, ty) <= 36) {
                    guard_investigate(a, tx, ty);
                    pulled++;
                }
            }
            sound_emit(tx, ty, SND_CRATE);        /* the clatter draws the ear */
            audio_sfx(SFX_DOOR_OPEN);
            bw_log(pulled ? "Distraction thrown. They peel off to look."
                          : "You toss it. Nothing close enough bites.");
            command_finish();
            break;
        }

        default:
            bw_log("Not in this build.");
            command_finish();
            break;
    }
}

/* ------------------------------------------------------------------------- *
 * Direct-control emergency mode (GS_ACTION).
 * ------------------------------------------------------------------------- */

void action_step(const InputIntent *in)
{
    Actor *rk = actor_rookie();
    RookieState *r = &g_game.rookie;

    if (rk == NULL || rk->state == ST_DEAD) {
        return;
    }

    /* Direct 8-way movement, one tile per tick, respecting collision.  The
     * mouse steers here too (mdx/mdy) - driving the agent is pointing work,
     * unlike the option menus, which are keyboard-only. */
    if (in != NULL && (in->dx || in->dy || in->mdx || in->mdy)) {
        int nx = rk->tx + (in->dx ? in->dx : in->mdx);
        int ny = rk->ty + (in->dy ? in->dy : in->mdy);
        if (!tile_is_solid(nx, ny)) {
            rk->tx = (u8)nx;
            rk->ty = (u8)ny;
            rk->room = room_at(nx, ny);
            actor_face(rk, nx, ny);
            r->flags &= ~RKF_HIDDEN;            /* moving breaks cover */
            if (rk->state == ST_HIDDEN) {
                actor_set_state(rk, ST_IDLE);
            }
        }
    }

    /* Fire = context action: grab the exit if standing on it, else dive to
     * the nearest cover. */
    if (in != NULL && in->confirm) {
        MapCell *c = tilemap_cell(rk->tx, rk->ty);
        if (c != NULL && (c->flags & TF_EXIT)) {
            objective_complete(OBJ_EXTRACT, g_game.rookie_id);
            audio_sfx(SFX_DOOR_OPEN);
            bw_log("Rookie hits the stairwell. He's out.");
        } else if (rookie_dive_to_cover()) {
            bw_log("Rookie throws himself into cover.");
        }
    }

    /* Keep the world simulating around the direct-controlled agent. */
    tilemap_reveal(rk->tx, rk->ty, 4);
    camera_center_on(rk->tx, rk->ty);
    actors_step();
    escort_step();           /* the rescue runs during direct control too */
    camera_step();           /* cameras watch under direct control too */
    alarm_step();
    evidence_recompute_chain();
    mission_step();

    /* Hand control back once the hunters break off; steady the rookie so he
     * does not immediately re-panic. */
    if (!action_threat_active()) {
        g_game.flags &= ~GF_ACTION_MODE;
        r->flags &= ~RKF_PANIC;
        if (r->stress > 120) {
            r->stress = 120;
        }
        bw_log("Contact broken. Your call again.");
    }
}
