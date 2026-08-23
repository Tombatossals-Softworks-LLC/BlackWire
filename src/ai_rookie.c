/*
 * ai_rookie.c - The rookie field agent's mind (PORTABLE).
 *
 * A utility-plus-gating model, not a puppet (TDD section 9).  command.c handles
 * the mechanical execution of an accepted order; this file decides whether the
 * rookie obeys, hesitates, refuses, auto-hides, or suggests, and runs his
 * stress / fatigue / panic / learning.  Every roll flows through bw_rand() so a
 * run is reproducible.
 */
#include "ai_rookie.h"
#include "actors.h"
#include "tilemap.h"
#include "audio.h"
#include "sparrow.h"

/* --- Tuning --------------------------------------------------------------- */
#define DANGER_RANGE_D2   16    /* squared tiles: "an alerted guard is close"  */
#define STRESS_NEAR       3     /* per-tick stress when danger is near         */
#define STRESS_CALM      -1     /* per-tick relief while safely waiting/hidden */
#define SUICIDE_RANGE_D2  9     /* refuse orders into a cone this close        */
#define XP_STAT_STEP    100     /* xp needed to bump a persistent stat         */

/* ------------------------------------------------------------------------- *
 * Lifecycle.
 * ------------------------------------------------------------------------- */

void ai_rookie_init(RookieState *rk)
{
    if (rk == NULL) {
        return;
    }
    /* Reset volatile per-mission state; keep persistent stats intact. */
    rk->stress = 0;
    rk->fatigue = 0;
    rk->morale = 160;
    rk->posture = 0;
    rk->active_cmd = CMD_NONE;
    rk->cmd_phase = 0;
    rk->last_suggest = CMD_NONE;
    rk->disobey_cool = 0;
    rk->cmd_timer = 0;
    rk->flags = RKF_HASBUG | RKF_HASCAMERA;   /* kitted out for the op */
    if (g_campaign.rookie_injured) {
        rk->flags |= RKF_INJURED;             /* he came in carrying a wound */
    }
}

/* ------------------------------------------------------------------------- *
 * Danger sensing helpers.
 * ------------------------------------------------------------------------- */

/* Squared distance to the nearest alerted hunter that can see (tx,ty), or a
 * large number if none.  Used for danger and suicide checks. */
static s32 nearest_threat_d2(int tx, int ty)
{
    s32 best = 0x7fffffff;
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type != ACTOR_GUARD && a->type != ACTOR_CORRUPT_COP) {
            continue;
        }
        if (a->state == ST_DEAD) {
            continue;
        }
        if (actor_can_see(a, tx, ty)) {
            s32 d2 = bw_dist2(a->tx, a->ty, tx, ty);
            if (d2 < best) {
                best = d2;
            }
        }
    }
    return best;
}

/* Find an adjacent cover/shadow tile the rookie can duck into; TRUE if found. */
static int find_adjacent_cover(Actor *r, u8 *ox, u8 *oy)
{
    static const s8 dx8[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    static const s8 dy8[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
    int i;
    for (i = 0; i < 8; ++i) {
        int nx = r->tx + dx8[i];
        int ny = r->ty + dy8[i];
        MapCell *c = tilemap_cell(nx, ny);
        if (c == NULL || tile_is_solid(nx, ny)) {
            continue;
        }
        if (c->flags & (TF_COVER | TF_SHADOW)) {
            *ox = (u8)nx;  *oy = (u8)ny;
            return TRUE;
        }
    }
    return FALSE;
}

int rookie_dive_to_cover(void)
{
    Actor *r = actor_rookie();
    RookieState *rk = &g_game.rookie;
    u8 cx, cy;
    if (r == NULL) {
        return FALSE;
    }
    if (find_adjacent_cover(r, &cx, &cy)) {
        r->tx = cx;
        r->ty = cy;
        r->room = room_at(cx, cy);
        rk->flags |= RKF_HIDDEN;
        actor_set_state(r, ST_HIDDEN);
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------------- *
 * Per-tick.
 * ------------------------------------------------------------------------- */

void ai_rookie_step(void)
{
    RookieState *rk = &g_game.rookie;
    Actor *r = actor_rookie();
    s32 threat_d2;

    if (r == NULL || r->state == ST_DEAD) {
        return;
    }

    /* Keep the fog and camera tied to the agent's position. */
    tilemap_reveal(r->tx, r->ty, 4);
    camera_center_on(r->tx, r->ty);

    /* Cooldown after a refusal/hesitation before he will take orders again. */
    if (rk->disobey_cool > 0) {
        rk->disobey_cool--;
    }

    threat_d2 = nearest_threat_d2(r->tx, r->ty);

    /* Stress drift from immediate danger or relief while lying low. */
    if (threat_d2 <= DANGER_RANGE_D2) {
        rookie_add_stress(STRESS_NEAR);
    } else if (rk->active_cmd == CMD_WAIT || rk->active_cmd == CMD_HIDE ||
               (rk->flags & RKF_HIDDEN)) {
        rookie_add_stress(STRESS_CALM);
    }

    /* Instinct override: auto-hide when a hunter is dangerously close and the
     * rookie is exposed.  Independent of any standing order. */
    if (threat_d2 <= DANGER_RANGE_D2 && !(rk->flags & RKF_HIDDEN)) {
        if (bw_chance(rk->instinct) && rookie_dive_to_cover()) {
            rk->active_cmd = CMD_NONE;         /* drops the standing order */
            rookie_add_trust(-2);              /* he had to save himself */
            sparrow_say(SP_NEAR_MISS);
        }
    }

    /* Fatigue creeps up the longer he is deployed and active. */
    if ((g_game.mission_clock % TICKS_PER_SEC) == 0 &&
        rk->active_cmd != CMD_NONE && rk->active_cmd != CMD_WAIT) {
        rookie_add_fatigue(1);
    }

    /* When idle, surface an instinct read for the player to accept or ignore. */
    if (rk->active_cmd == CMD_NONE) {
        rk->last_suggest = rookie_suggest();
    }
}

/* ------------------------------------------------------------------------- *
 * Order gating.
 * ------------------------------------------------------------------------- */

int rookie_order_is_suicidal(u8 command, int tx, int ty)
{
    /* Only movement-ish orders into space can be suicidal; a HIDE or WAIT is
     * never refused on these grounds. */
    if (command == CMD_WAIT || command == CMD_HIDE || command == CMD_RETREAT) {
        return FALSE;
    }
    return nearest_threat_d2(tx, ty) <= SUICIDE_RANGE_D2;
}

int rookie_obedience_roll(u8 command, u8 risk)
{
    RookieState *rk = &g_game.rookie;
    int p;

    /* Hard gate: a kill-box order is refused regardless of obedience. */
    if (rk->flags & RKF_PANIC) {
        return 0;                              /* too rattled to comply */
    }

    p  = rk->obedience;
    p += rk->morale / 2;
    p += ((int)rk->trust - 128) / 4;           /* trust nudges either way */
    p -= risk;                                 /* risky orders are harder */
    if (rk->stress >= (STRESS_PANIC * 3) / 4) {
        p -= 60;
    }
    if (rk->disobey_cool > 0) {
        p -= 30;                               /* still shaken from last time */
    }
    p = BW_CLAMP(p, 5, 250);

    if (bw_chance((u8)p)) {
        return 2;                              /* obey */
    }
    /* A failed roll either hesitates or, for high-risk/low-confidence orders,
     * refuses outright. */
    BW_UNUSED(command);
    if (risk > 160 || p < 40) {
        return 0;                              /* refuse */
    }
    rk->disobey_cool = (u8)(1 * TICKS_PER_SEC);
    return 1;                                  /* hesitate */
}

/* ------------------------------------------------------------------------- *
 * Instinct suggestion.
 * ------------------------------------------------------------------------- */

u8 rookie_suggest(void)
{
    Actor *r = actor_rookie();
    u8 i;
    if (r == NULL) {
        return CMD_NONE;
    }

    /* Danger trumps everything: suggest cover. */
    if (nearest_threat_d2(r->tx, r->ty) <= DANGER_RANGE_D2) {
        return CMD_HIDE;
    }

    /* Adjacent evidence anchor -> suggest a search. */
    {
        static const s8 dx8[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
        static const s8 dy8[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
        for (i = 0; i < 8; ++i) {
            MapCell *c = tilemap_cell(r->tx + dx8[i], r->ty + dy8[i]);
            if (c != NULL && (c->flags & (TF_EVIDENCE | TF_INTERACT))) {
                return CMD_SEARCH;
            }
        }
    }

    /* Clean line to a suspect with the camera in hand -> suggest a photo. */
    if (g_game.rookie.flags & RKF_HASCAMERA) {
        for (i = 0; i < MAX_ACTORS; ++i) {
            Actor *a = &g_game.actors[i];
            if (a->type == ACTOR_SUSPECT && a->state != ST_DEAD &&
                tilemap_los(r->tx, r->ty, a->tx, a->ty) &&
                bw_dist2(r->tx, r->ty, a->tx, a->ty) <= 36) {
                return CMD_PHOTO;
            }
        }
    }
    return CMD_NONE;
}

/* ------------------------------------------------------------------------- *
 * Stress / fatigue / panic.
 * ------------------------------------------------------------------------- */

#define STRESS_STRAINED 150    /* stress at which his voice starts to fray */

void rookie_add_stress(int delta)
{
    RookieState *rk = &g_game.rookie;
    u8 old = rk->stress;
    int v = (int)rk->stress + delta;
    v = BW_CLAMP(v, 0, METER_MAX);
    rk->stress = (u8)v;
    /* Crossing up into the strained band: he asks you to keep him company. */
    if (delta > 0 && old < STRESS_STRAINED && rk->stress >= STRESS_STRAINED &&
        !(rk->flags & RKF_PANIC)) {
        sparrow_say(SP_STRAINED);
    }
    if (rk->stress >= STRESS_PANIC && !(rk->flags & RKF_PANIC)) {
        rookie_panic();
    }
}

void rookie_add_fatigue(int delta)
{
    RookieState *rk = &g_game.rookie;
    int v = (int)rk->fatigue + delta;
    rk->fatigue = (u8)BW_CLAMP(v, 0, METER_MAX);
}

void rookie_add_trust(int delta)
{
    RookieState *rk = &g_game.rookie;
    int v = (int)rk->trust + delta;
    rk->trust = (u8)BW_CLAMP(v, 0, METER_MAX);
}

void rookie_panic(void)
{
    RookieState *rk = &g_game.rookie;
    if (rk->flags & RKF_PANIC) {
        return;
    }
    rk->flags |= RKF_PANIC;
    rookie_add_trust(-6);              /* pushed past his limit */
    audio_sfx(SFX_ROOKIE_PANIC);
    sparrow_say(SP_PANIC);

    /* Nerve decides whether he freezes (stays put) or bolts (hands the player
     * an emergency direct-control beat). */
    if (!bw_chance(rk->nerve)) {
        g_game.flags |= GF_ACTION_MODE;
        bw_log("He's bolting for the door. Take control!");
    }
}

/* ------------------------------------------------------------------------- *
 * Learning.
 * ------------------------------------------------------------------------- */

void rookie_award_xp(u8 amount, u8 play_style)
{
    RookieState *rk = &g_game.rookie;
    int x = (int)rk->xp + amount;

    while (x >= XP_STAT_STEP) {
        x -= XP_STAT_STEP;
        /* Reward the stat the player actually leaned on this campaign.
         * play_style is a Command the player used most (patient SEARCH grows
         * search/instinct; aggressive ARREST grows nerve). */
        switch (play_style) {
            case CMD_SEARCH:
                if (rk->search < 250)   { rk->search += 4; }
                if (rk->instinct < 250) { rk->instinct += 2; }
                break;
            case CMD_HIDE:
                if (rk->stealth < 250)  { rk->stealth += 4; }
                break;
            case CMD_ARREST:
                if (rk->nerve < 250)    { rk->nerve += 4; }
                break;
            case CMD_PHOTO:
                if (rk->street_sense < 250) { rk->street_sense += 4; }
                break;
            default:
                if (rk->obedience < 250) { rk->obedience += 2; }
                break;
        }
    }
    rk->xp = (u8)x;
}
