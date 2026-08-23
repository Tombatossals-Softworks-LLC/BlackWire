/*
 * ai_rookie.h - The rookie: obedience, hesitation, refusal, instinct, panic,
 * fatigue, and cross-mission learning.
 *
 * PORTABLE.  The rookie is a utility-plus-gating model, not a state machine the
 * player fully controls (TDD section 9).  command.c drives the *execution* of
 * an order; this module decides whether the rookie obeys, hesitates, refuses,
 * auto-hides, or suggests, and tracks stress/fatigue/trust.
 */
#ifndef BW_AI_ROOKIE_H
#define BW_AI_ROOKIE_H

#include "blackwire.h"

/* --- Lifecycle ----------------------------------------------------------- */

/*
 * ai_rookie_init - reset the volatile per-mission fields of a RookieState
 * (stress, fatigue, morale, active command) while preserving persistent stats.
 */
void ai_rookie_init(RookieState *rk);

/*
 * ai_rookie_step - per-tick: instinct override (auto-hide near danger),
 * stress/fatigue drift, panic check, and idle suggestion.  Runs every tick,
 * independent of whether an order is active.
 */
void ai_rookie_step(void);

/* --- Order gating (called by commands.c when issuing/continuing orders) --- */

/*
 * rookie_obedience_roll - decide whether the rookie obeys an order of the given
 * command with the given risk (0..255).  Returns:
 *   2 = obey, 1 = hesitate (delay then obey), 0 = refuse.
 * Folds obedience, morale, trust, stress, and the risk penalty (TDD 9.1).
 */
int rookie_obedience_roll(u8 command, u8 risk);

/*
 * rookie_order_is_suicidal - TRUE if the order would step the rookie into a
 * live vision cone within a couple of tiles, or is otherwise a "kill box".
 * Such orders are refused outright by the legality/sanity gate.
 */
int rookie_order_is_suicidal(u8 command, int tx, int ty);

/* --- Instinct ------------------------------------------------------------ */

/*
 * rookie_suggest - return a Command the rookie would suggest right now based on
 * instinct (nearby evidence, a clean photo line, imminent danger), or CMD_NONE.
 */
u8 rookie_suggest(void);

/* --- Stress / fatigue / panic -------------------------------------------- */

/*
 * rookie_add_stress - apply a signed delta to stress (clamped 0..255).  Crossing
 * STRESS_PANIC triggers rookie_panic().
 */
void rookie_add_stress(int delta);

/*
 * rookie_add_fatigue - apply a signed delta to fatigue (clamped 0..255).  High
 * fatigue raises the per-tick mistake chance.
 */
void rookie_add_fatigue(int delta);

/*
 * rookie_add_trust - apply a signed delta to trust (clamped 0..255).  Trust
 * rises when the player's orders pay off cleanly and erodes when the rookie has
 * to save himself; it feeds back into the obedience roll.
 */
void rookie_add_trust(int delta);

/*
 * rookie_panic - enter the panic sub-state: drop control authority, emit a
 * radio line and SFX, and (by nerve roll) bolt for an exit or freeze.
 */
void rookie_panic(void);

/*
 * rookie_dive_to_cover - move the rookie into an adjacent cover/shadow tile and
 * mark him hidden; returns TRUE if cover was found.  Used by the direct-control
 * fire action and by instinct auto-hide.
 */
int rookie_dive_to_cover(void);

/* --- Learning ------------------------------------------------------------ */

/*
 * rookie_award_xp - grant experience at debrief based on how cleanly the player
 * achieved objectives; may raise one persistent stat at a threshold.
 */
void rookie_award_xp(u8 amount, u8 play_style);

#endif /* BW_AI_ROOKIE_H */
