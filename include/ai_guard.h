/*
 * ai_guard.h - Guard, suspect, civilian, and corrupt-police behaviour, plus
 * global alarm escalation.
 *
 * PORTABLE.  All AI is room- and waypoint-scoped (no open-grid pathfinding).
 * Each stepper takes the actor it drives; actors_step() dispatches to the right
 * one by ActorType.  See TDD section 10.
 */
#ifndef BW_AI_GUARD_H
#define BW_AI_GUARD_H

#include "blackwire.h"

/* --- Per-type steppers (called from actors_step) ------------------------- */

/*
 * ai_guard_step - patrol -> perceive -> accumulate suspicion -> search ->
 * alert/chase.  Raises global alarm on a confirmed sighting.
 */
void ai_guard_step(Actor *a);

/*
 * ai_suspect_step - suspects idle/converse until alerted, then flee toward a
 * phone room or evidence anchor to destroy records (TDD section 10.5).
 */
void ai_suspect_step(Actor *a);

/*
 * ai_civilian_step - civilians wander/work and panic-flee on gunfire; harming
 * or alarming them raises g_game.civ_harm and hurts the legal outcome.
 */
void ai_civilian_step(Actor *a);

/*
 * ai_corruptcop_step - corrupt police hunt the rookie and spoil evidence; they
 * spawn when the alarm stays high past the corrupt timer.
 */
void ai_corruptcop_step(Actor *a);

/* --- Investigation ------------------------------------------------------- */

/*
 * guard_investigate - send an actor into ST_SEARCHING toward (tx,ty) for a
 * bounded sweep, after which it returns to patrol if nothing is found.
 */
void guard_investigate(Actor *a, int tx, int ty);

/* --- Global alarm -------------------------------------------------------- */

/*
 * alarm_raise - add 'amount' to the global alarm (clamped).  Arms the corrupt
 * timer when the alarm crosses SUSPICION_ALARM.
 */
void alarm_raise(u8 amount);

/*
 * alarm_step - per-tick alarm decay and corrupt-timer countdown; fires the
 * corrupt-police arrival when the timer expires with alarm still high.
 */
void alarm_step(void);

#endif /* BW_AI_GUARD_H */
