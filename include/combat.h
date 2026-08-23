/*
 * combat.h - The One Gun rule: gunfire as a catastrophe, not a mechanic.
 *
 * PORTABLE.  Doc 08 s2.  A shot is the loudest thing that can happen on the
 * floor and it is never free: it maxes the alarm into lockdown, spikes legal
 * heat, taints every capture that follows, and rattles the agent.  Guards fire
 * only when they are already chasing an agent they can see, at range, and only
 * after one shouted warning - so a good player never hears a gun, and a
 * desperate one hears it once and remembers it.
 *
 * Getting shot wounds rather than kills the first time (a limp that carries to
 * the next op); the second shot is fatal.  Being cornered at point-blank is
 * still a hands-on takedown (ai_guard.c) - the gun is the ranged menace.
 */
#ifndef BW_COMBAT_H
#define BW_COMBAT_H

#include "blackwire.h"

/* A guard opens fire at range only within this squared distance (~6 tiles),
 * and never at point-blank (d2 <= 1 is the melee takedown). */
#define GUN_RANGE_D2   36
#define GUN_MIN_D2      2
#define GUN_WARN_TICKS (2 * TICKS_PER_SEC)   /* the shouted warning before a shot */
#define GUN_REFIRE     (3 * TICKS_PER_SEC)   /* gap between shots at a pinned agent */
#define GUN_HEAT       80                    /* legal-heat spike per shot          */
#define GUN_STRESS     60                    /* what a shot does to the agent      */

/* combat_reset - clear shot count and the case-taint flag (per mission). */
void combat_reset(void);

/*
 * combat_shoot_rookie - a guard fires at the agent.  Registers the catastrophe
 * (lockdown alarm, legal-heat spike, taint, loud SFX) and resolves the hit:
 * an unhurt agent is wounded (RKF_INJURED + a limp); an already-wounded one is
 * taken down (killed or captured per the mode).  'shooter' may be NULL.
 */
void combat_shoot_rookie(Actor *shooter);

/*
 * combat_take_rookie - the single takedown chokepoint.  by_gun distinguishes a
 * ranged shot from a hands-on melee grab; the difficulty mode decides whether
 * this kills the agent (defeat) or merely captures him (a recoverable failure -
 * he's alive, in custody).  Guards and corrupt cops call this instead of
 * killing the rookie directly.
 */
void combat_take_rookie(int by_gun);

/* combat_shots_fired - shots fired this op (0 = a clean night). */
int combat_shots_fired(void);

/*
 * combat_case_poisoned - TRUE once a shot has been fired: evidence captured
 * after gunfire is challenged (chain voided in evidence_capture).
 */
int combat_case_poisoned(void);

#endif /* BW_COMBAT_H */
