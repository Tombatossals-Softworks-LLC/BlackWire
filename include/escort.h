/*
 * escort.h - The rescue objective: an informant to escort out (doc 05, M07).
 *
 * PORTABLE.  A mission can mark one actor an ESCORTEE (Actor.inv_flags bit,
 * authored `escort`).  He starts captive - held, immobile, safe - until the
 * agent reaches him; then he is freed and FOLLOWS the agent a step behind.  Get
 * him onto the exit and his EXTRACT objective completes; let a hunter reach him
 * once he is loose and he dies (FAIL_ESCORT_LOST - a lost rescue, canon on the
 * campaign).  Deterministic: no RNG.
 */
#ifndef BW_ESCORT_H
#define BW_ESCORT_H

#include "blackwire.h"

/* escort_reset - clear the module's per-mission latch (call at mission start). */
void escort_reset(void);

/*
 * escort_step - one tick of the rescue: free the escortee when the agent is on
 * top of him, walk him a step behind once loose, complete his EXTRACT at the
 * exit, and kill him if a hunter catches him in the open.
 */
void escort_step(void);

/* escort_find - the live escortee actor, or NULL (UI / tests). */
Actor *escort_find(void);

/* escort_active - non-zero while an escortee is still in play (captive or
 * following, not yet out).  escort_freed - non-zero once he is loose. */
int escort_active(void);
int escort_freed(void);

/* escort_lost - non-zero if the escortee was killed (mission_step fails on it). */
int escort_lost(void);

#endif /* BW_ESCORT_H */
