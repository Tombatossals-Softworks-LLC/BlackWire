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
#include "ui_van.h"  /* refusals go on the over-map ticker, where eyes are */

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

/* Prefer the selected face, then an outstanding photo, then anyone else.
 * The camera monitor and the shutter use the same range and line of sight. */
Actor *command_photo_subject(int tx, int ty, int *filed)
{
    Actor *r = actor_rookie(), *best = NULL;
    Actor *seen = NULL;
    int score = 0;
    u8 i, j;
    if (filed) *filed = 0;
    if (r == NULL) return NULL;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        int rank = 1;
        if (a->type != ACTOR_SUSPECT || a->state == ST_DEAD ||
            bw_dist2(r->tx, r->ty, a->tx, a->ty) > 36 ||
            !tilemap_los(r->tx, r->ty, a->tx, a->ty)) continue;
        /* A second identical frame is not another piece of evidence. */
        for (j = 0; j < g_game.hdr.evidence_count; ++j) {
            const Evidence *e = &g_game.evidence[j];
            if (e->type == EV_PHOTO && e->source_actor == a->id &&
                e->collected == COLL_CAPTURED) break;
        }
        if (j < g_game.hdr.evidence_count) {
            seen = a;
            continue;
        }
        if (a->tx == tx && a->ty == ty) return a;
        for (j = 0; j < g_game.hdr.objective_count; ++j) {
            Objective *o = &g_game.objectives[j];
            if (o->type == OBJ_PHOTO && !o->state && o->param_a == a->id)
                rank = (o->flags & OF_REQUIRED) ? 3 : 2;
        }
        if (rank > score) { score = rank; best = a; }
    }
    if (!best && filed && seen) {
        *filed = 1;
        return seen;
    }
    return best;
}

static Door *near_lock(const Actor *r)
{
    static const s8 dx[4] = { 0, 0, -1, 1 };
    static const s8 dy[4] = { -1, 1, 0, 0 };
    int i;
    for (i = 0; i < 4; ++i) {
        Door *d = door_at(r->tx + dx[i], r->ty + dy[i]);
        if (d != NULL && d->state == DOOR_LOCKED) return d;
    }
    return NULL;
}

/* Skill buys time, never a false "empty" on the square with the key file. */
static u16 search_duration(void)
{
    return (u16)(DUR_SEARCH + (128 - (int)g_game.rookie.search) / 5);
}

u8 command_progress(void)
{
    RookieState *rk = &g_game.rookie;
    int total;
    if (rk->cmd_phase != PHASE_RUN) return 0;
    switch (rk->active_cmd) {
        case CMD_SEARCH: {
            Actor *r = actor_rookie();
            Door *d = r ? near_lock(r) : NULL;
            if (d != NULL) return (u8)((int)d->pick * 48 / 255);
            total = search_duration();
            break;
        }
        case CMD_PHOTO: total = DUR_PHOTO; break;
        case CMD_PLANT_BUG: total = DUR_PLANT; break;
        case CMD_SHADOW: total = DUR_SHADOW; break;
        case CMD_INTERROGATE: total = DUR_INTERROGATE; break;
        case CMD_ARREST: total = DUR_ARREST; break;
        default: return 0;
    }
    return (u8)(BW_MIN((int)rk->cmd_timer, total) * 48 / total);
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
                   (wire_channel_count() ? wire_can_plant(r->room) :
                                           (room->flags & RF_OFFICE));
        }
        case CMD_PHOTO:
            return (g_game.rookie.flags & RKF_HASCAMERA) &&
                   command_photo_subject(g_game.sel_tx, g_game.sel_ty, NULL) != NULL;

        case CMD_SEARCH: {
            return near_lock(r) != NULL || evidence_at(r->tx, r->ty) != NULL;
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

/* The map itself is an action surface. Never act on unseen information. */
u8 command_quick(int tx, int ty)
{
    Actor *r = actor_rookie();
    MapCell *c = tilemap_cell(tx, ty);
    if (r != NULL && c != NULL && c->fog == FOG_LIVE) {
        Door *d = door_at(tx, ty);
        Actor *a;
        if (c->flags & TF_EXIT) return CMD_RETREAT;
        if (d != NULL && d->state == DOOR_LOCKED &&
            bw_dist2(r->tx, r->ty, tx, ty) == 1) return CMD_SEARCH;
        if (r->tx == tx && r->ty == ty) {
            if (command_available(CMD_SEARCH)) return CMD_SEARCH;
            if (command_available(CMD_PLANT_BUG)) return CMD_PLANT_BUG;
        }
        a = command_photo_subject(tx, ty, NULL);
        if (a != NULL && a->tx == tx && a->ty == ty) return CMD_PHOTO;
    }
    return CMD_MOVE;
}

/* Why this order cannot be given right now.  command_available() already
 * knows precisely - no bug in the bag, not an office, nothing to search here,
 * no suspect in reach, no camera, nobody to tail - and the player used to be
 * told only "Not possible from here." for all six, so the rules of the game
 * were unlearnable from play.  Returns NULL when the order IS available. */
static const char *command_block_reason(u8 cmd)
{
    Actor *r = actor_rookie();
    if (r == NULL || r->state == ST_DEAD) return "No agent on the floor.";
    if (command_available(cmd)) return NULL;
    switch (cmd) {
        case CMD_PLANT_BUG: {
            Room *room = (r->room < MAX_ROOMS) ? &g_game.rooms[r->room] : NULL;
            if (!(g_game.rookie.flags & RKF_HASBUG))
                return "He's out of bugs.";
            if (wire_channel_count()) return "No bug site here.";
            if (room == NULL || !(room->flags & RF_OFFICE))
                return "Wrong room. A bug needs the office.";
            return "He can't plant here.";
        }
        case CMD_PHOTO:
            if (!(g_game.rookie.flags & RKF_HASCAMERA))
                return "No camera on him.";
            return "Nothing in frame worth shooting.";
        case CMD_SEARCH:
            return "Nothing to search on this tile.";
        case CMD_SHADOW:
            return "Nobody close enough to tail.";
        case CMD_INTERROGATE:
            return "Get him alongside the man first.";
        case CMD_ARREST:
            return "Nobody within reach to take.";
        default:
            return "Not possible from here.";
    }
}

/* --- Getting there ------------------------------------------------------- *
 * MOVE used to be a pure greedy beeline (actor_step_toward), which walks into
 * the first wall between the agent and his target and then simply stops - the
 * order stays active forever, the crosshair keeps breathing, and nothing is
 * ever said.  On M01's warehouse that deadlocked from the spawn tile for half
 * of the reachable map, including the office, the meet and the crate: the
 * game's primary verb silently failed at the first thing a new player tries.
 *
 * The room-graph BFS to fix it (room_path_first) was written and unit-tested
 * from the start and called from NOWHERE.  It is wired in now: cross-room
 * targets walk to the DOORWAY into the next room on the route, one room at a
 * time, and a walk that stops making progress gives up out loud. */
static u16 s_move_stuck;          /* ticks since he last got CLOSER to the goal */
static s32 s_move_bestd;         /* best squared distance reached so far      */

void command_route_reset(void)
{
    Actor *r = actor_rookie();
    if (r != NULL) { r->wp_from = ID_NONE; r->wp_next = ID_NONE; }
    s_move_stuck = 0;
    s_move_bestd = 0x7FFFFFFFL;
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
    {
        const char *why = command_block_reason(cmd);
        if (why != NULL) {
            /* Say it where the player is looking.  A refusal is the game's
             * main teaching moment, and it used to land only in the dim
             * 4-row corner log while the prominent over-map ticker carried
             * a mood bark instead. */
            van_radio(why);
            bw_log(why);
            audio_sfx(SFX_UI_BACK);
            return;
        }
    }

    if (cmd == CMD_MOVE && tile_is_solid(tx, ty)) {
        MapCell *c = tilemap_cell(tx, ty);
        if (c != NULL && c->fog != FOG_UNSEEN) {
            van_radio(door_blocks(tx, ty) ? "LOCKED. SEARCH BESIDE IT." : "WALL. PICK OPEN GROUND.");
            audio_sfx(SFX_UI_BACK);
            return;
        }
    }
    /* A parked cursor should never make a local job look suicidal. */
    {
        int remote = cmd == CMD_MOVE || cmd == CMD_RETREAT || cmd == CMD_USE_ITEM;
        int x = remote ? tx : r->tx;
        int y = remote ? ty : r->ty;
        risk = command_risk(cmd, x, y);
        if (rookie_order_is_suicidal(cmd, x, y)) {
            sparrow_say(SP_REFUSE);
            van_radio("HE WON'T WALK INTO THAT.");
            bw_log("He won't walk into that. Find another way.");
            rk->disobey_cool = (u8)(2 * TICKS_PER_SEC);
            return;
        }
    }
    roll = rookie_obedience_roll(cmd, risk);
    if (roll == 0) {
        sparrow_say(SP_REFUSE);
        if (rk->flags & RKF_PANIC) {
            /* rookie_obedience_roll refuses outright while he is panicking -
             * so blaming TRUST here pointed the player at a lever that could
             * not fix it.  Name what is actually wrong with him. */
            van_radio("HE'S PANICKING. GIVE HIM A BEAT.");
            bw_log("He's panicking - he can't hear an order. Let him settle.");
        } else {
            /* A nerve/trust failure, not a rule: worded so it reads as HIM
             * balking, which is the thing trust is supposed to fix. */
            van_radio("HE'S BALKING. TRUST IS THIN.");
            bw_log("He's balking. Trust is thin right now.");
        }
        return;
    }

    /* Accepted (obey) or delayed (hesitate). */
    command_route_reset();          /* a new order re-plans from scratch */
    rk->active_cmd = cmd;
    r->target_tx = (u8)tx;
    r->target_ty = (u8)ty;
    if (cmd < CMD_COUNT) {
        g_game.cmd_uses[cmd]++;     /* remember how the player played */
    }
    vanheat_add(VANHEAT_ORDER);     /* every order is a transmission */
    if (cmd != CMD_HIDE) {
        rk->flags &= ~RKF_HIDDEN;              /* breaking cover to act */
        if (r->state == ST_HIDDEN) actor_set_state(r, ST_IDLE);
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

/* One stride of a MOVE/RETREAT, routed through the room graph, with a
 * no-progress timeout so a walk that cannot get there says so instead of
 * hanging the order forever.  Returns TRUE when a tile was actually entered
 * (the caller emits a footfall per STEP, not per tick). */
static int move_step(Actor *r)
{
    /* PROGRESS means getting CLOSER, not merely moving.  This used to reset on
     * any tile change, which made it blind to the one failure that matters: a
     * walker shuttling between two tiles forever still "moves" every stride. */
    {
        s32 d = bw_dist2(r->tx, r->ty, r->target_tx, r->target_ty);
        if (d < s_move_bestd) {
            s_move_bestd = d;
            s_move_stuck = 0;
        } else {
            s_move_stuck++;
        }
    }
    if (s_move_stuck > (u16)(8 * TICKS_PER_SEC)) {
        van_radio("NO WAY THROUGH FROM HERE.");
        bw_log("He can't get through. Pick another way.");
        command_finish();
        command_route_reset();
        return FALSE;
    }
    return actor_walk_toward(r, r->target_tx, r->target_ty);
}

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
                        exfil_request();
                    }
                }
                command_finish();
            } else if (move_step(r)) {
                /* A stride actually landed this tick (the pace gate holds him
                 * to one tile per actor_step_period) - so the noise a footfall
                 * makes is emitted per STEP, not per tick.
                 *
                 * A footstep barely carries - only a guard almost on top of him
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
                    actor_walk_toward(r, sus->tx, sus->ty);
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
        {
            Door *d = near_lock(r);
            Evidence *ev;
            if (d != NULL) {
                Door *aim = door_at(r->target_tx, r->target_ty);
                if (aim && aim->state == DOOR_LOCKED &&
                    bw_dist2(r->tx, r->ty, aim->tx, aim->ty) == 1) d = aim;
                if (door_pick_step(d->tx, d->ty, rk->search)) {
                    bw_log("The lock gives. Door's open.");
                    command_finish();
                }
                return;
            }
            if (++rk->cmd_timer < search_duration()) break;
            ev = evidence_at(r->tx, r->ty);
            if (ev == NULL) {
                bw_log("Nothing left here.");
            } else if (ev->type == EV_REEL) {
                if (exfil_try_pickup()) audio_sfx(SFX_EVIDENCE_FOUND);
            } else {
                u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                evidence_take(ev, ID_NONE, chain);
                evidence_clear_tile(r->tx, r->ty);
                objective_complete(OBJ_COLLECT, ev->evidence_id);
                if (ev->chain_valid) rookie_add_trust(3);
                audio_sfx(SFX_EVIDENCE_FOUND);
                sparrow_say(SP_CAPTURE);
            }
            command_finish();
            break;
        }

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
                Actor *subj = command_photo_subject(r->target_tx, r->target_ty, NULL);
                if (subj != NULL) {
                    u8 chain = (u8)!tile_is_watched(r->tx, r->ty);
                    if (!evidence_capture(EV_PHOTO, subj->id, subj->room, chain)) {
                        bw_log("No space left for a shot.");
                        command_finish();
                        break;
                    }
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
    actors_motion_tick();      /* step timers + sub-tile easing, as in the van */

    /* Direct 8-way movement, one tile per tick, respecting collision.  The
     * mouse steers here too (mdx/mdy) - driving the agent is pointing work,
     * unlike the option menus, which are keyboard-only. */
    if (in != NULL && (in->dx || in->dy || in->mdx || in->mdy)) {
        int nx = rk->tx + (in->dx ? in->dx : in->mdx);
        int ny = rk->ty + (in->dy ? in->dy : in->mdy);
        actor_face(rk, nx, ny);                 /* he turns the instant you push */
        /* Paced like every other stride (actor_try_step gates on the step
         * timer): held direction walks him at a run, it does not fling him a
         * tile per tick. */
        if (actor_try_step(rk, nx, ny)) {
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
            exfil_request();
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
    /* These ran in the van and NOT here, so a chase froze the wedge timers,
     * the tape economy and the van's heat: ducking into direct control was a
     * way to stop the clock on systems that are supposed to be relentless. */
    door_step();
    wire_step();
    vanheat_step();
    ai_rookie_step();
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
