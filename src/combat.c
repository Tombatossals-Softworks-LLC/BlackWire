/*
 * combat.c - The One Gun rule (PORTABLE).
 *
 * Every shot on the floor routes through here so it always costs the same
 * catastrophe: the block hears it (alarm to lockdown), the case is tainted
 * (legal heat + every later capture challenged), and the agent is either
 * wounded or, if he was already hit, killed.  There is no ammo count and no
 * HUD for it - the manual says six rounds, the game never does.
 */
#include "combat.h"
#include "actors.h"
#include "ai_guard.h"     /* alarm_raise */
#include "ai_rookie.h"    /* rookie_add_stress / trust */
#include "difficulty.h"   /* who dies, who is only captured */
#include "sound.h"        /* the loudest noise on the floor */
#include "audio.h"

static u8 s_shots;
static u8 s_poisoned;

void combat_reset(void)
{
    s_shots = 0;
    s_poisoned = 0;
}

int combat_shots_fired(void)   { return s_shots; }
int combat_case_poisoned(void) { return s_poisoned; }

/* The bookkeeping every gunshot shares: the loudest possible event. */
static void register_shot(void)
{
    if (s_shots < 255) {
        s_shots++;
    }
    s_poisoned = 1;
    alarm_raise(METER_MAX);                     /* the whole block, at once */
    g_game.legal_heat = (u8)BW_MIN(METER_MAX, (int)g_game.legal_heat + GUN_HEAT);
    audio_sfx(SFX_GUNSHOT);                      /* its own frightening sound */
    {   /* the shot itself is a noise event - the whole floor hears it */
        Actor *rk = actor_rookie();
        if (rk != NULL) sound_emit(rk->tx, rk->ty, SND_GUNSHOT);
    }
    bw_radio("SHOTS FIRED. THE BLOCK HEARD THAT.");
}

void combat_take_rookie(int by_gun)
{
    Actor *rk = actor_rookie();
    if (rk == NULL || rk->state == ST_DEAD) {
        return;
    }
    if (difficulty_lethal(by_gun)) {
        actor_kill(rk);                         /* down for good (defeat / Wren) */
        bw_log("They took him down.");
    } else if (g_game.result == RESULT_RUNNING) {
        /* Captured, not killed: the op fails, but he's alive - a recoverable
         * loss, not a defeat (PATROL never dies; DETECTIVE survives a grab). */
        g_game.result = RESULT_FAIL;
        g_game.fail_reason = FAIL_CAPTURED;
        bw_log("They've got him. Alive - in custody. Pull everyone.");
    }
}

void combat_shoot_rookie(Actor *shooter)
{
    Actor *rk = actor_rookie();
    RookieState *rs = &g_game.rookie;
    BW_UNUSED(shooter);
    if (rk == NULL || rk->state == ST_DEAD) {
        return;
    }
    register_shot();
    rookie_add_stress(GUN_STRESS);              /* a shot rattles him hard */
    rookie_add_trust(-10);

    if (rs->flags & RKF_INJURED) {
        /* The second hit of the night is a takedown - fatal or a capture,
         * per the mode. */
        combat_take_rookie(1);
    } else {
        /* Wounded: a limp he carries into the next op (ai_rookie / campaign). */
        rs->flags |= RKF_INJURED;
        bw_log("Agent's hit. He's still moving - barely.");
    }
}
