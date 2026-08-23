/*
 * actors.h - Actor table, spawning, movement, and perception primitives.
 *
 * PORTABLE.  Owns the g_game.actors[] table and the shared per-tick dispatch
 * that routes each live actor to its type-specific stepper in ai_guard.c /
 * ai_rookie.c.  Movement is greedy room-graph stepping; perception is a cheap
 * cone-of-vision plus LOS (TDD section 10).
 */
#ifndef BW_ACTORS_H
#define BW_ACTORS_H

#include "blackwire.h"

/* --- Table management ---------------------------------------------------- */

/*
 * actors_init - clear the actor table to ACTOR_NONE.  Called at mission load.
 */
void actors_init(void);

/*
 * actor_get - pointer to actor 'id', or NULL if id is ID_NONE / out of range /
 * an empty slot.
 */
Actor *actor_get(u8 id);

/*
 * actor_rookie - convenience pointer to the rookie actor (cached id).
 */
Actor *actor_rookie(void);

/*
 * actor_spawn - claim a free slot, initialise an actor of 'type' at (tx,ty),
 * and return it (NULL if the table is full).  Used by the loader and by
 * spawn events (e.g. corrupt police).
 */
Actor *actor_spawn(u8 type, u8 tx, u8 ty);

/*
 * actor_kill - transition an actor to ST_DEAD and update derived state (alarm
 * pressure, room counts).
 */
void actor_kill(Actor *a);

/* --- Per-tick dispatch --------------------------------------------------- */

/*
 * actors_step - advance every live non-rookie actor one tick by calling its
 * type-specific stepper.  The rookie is advanced separately by ai_rookie_step.
 */
void actors_step(void);

/* --- Movement helpers ---------------------------------------------------- */

/*
 * actor_face - set an actor's 'dir' toward tile (tx,ty) (8-way quantised).
 */
void actor_face(Actor *a, int tx, int ty);

/*
 * actor_step_toward - move one tile toward (tx,ty) using room-graph guidance,
 * respecting collision.  Returns TRUE if the actor advanced this tick.
 */
int actor_step_toward(Actor *a, int tx, int ty);

/* --- Perception ---------------------------------------------------------- */

/*
 * actor_can_see - TRUE if 'watcher' can currently see tile (tx,ty): within
 * vision range, inside the facing arc, LOS clear, modulated by shadow/posture.
 */
int actor_can_see(const Actor *watcher, int tx, int ty);

/*
 * actor_facing_arc - TRUE if the vector (dx,dy) lies inside 'watcher' facing
 * 'dir' with arc width 'arc' (ARC_*).  Table-driven, no trig.
 */
int actor_facing_arc(u8 dir, int dx, int dy, u8 arc);

/*
 * actor_set_state - change an actor's state and reset its state timer / anim.
 */
void actor_set_state(Actor *a, u8 state);

#endif /* BW_ACTORS_H */
