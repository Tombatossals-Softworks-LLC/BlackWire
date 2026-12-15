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
 *
 * PACE: an actor enters at most one tile every actor_step_period() ticks and
 * refuses (returns FALSE) in between, so a figure WALKS its route instead of
 * teleporting a tile per tick - 25 tiles a second, faster than the eye and
 * far faster than the walk cycle could ever show.  Callers issue the same
 * order every tick; the gate does the pacing.
 */
int actor_step_toward(Actor *a, int tx, int ty);

/*
 * actor_step_period - ticks this actor spends crossing one tile, from its
 * type and state: an unhurried patrol is slower than a chase, a wounded or
 * loaded agent slower than a clean walk.  Never 0.
 */
u8 actor_step_period(const Actor *a);

/*
 * actor_walk_toward - like actor_step_toward, but ROUTED: a goal in another
 * room is approached via the doorway onto the next room of the room-graph
 * route, so an actor walks through the building instead of grinding against
 * the first wall between it and the goal.  Same one-stride-per-period pace.
 */
int actor_walk_toward(Actor *a, int tx, int ty);

/*
 * actor_try_step - move directly onto the adjacent tile (nx,ny) if it is
 * free AND this actor's step timer has expired; the direct-control path uses
 * it so the joystick walks at the same pace an order does.  Returns TRUE if
 * the actor entered the tile.
 */
int actor_try_step(Actor *a, int nx, int ny);

/*
 * actors_motion_tick - once per logic tick: run every actor's step timer down
 * and ease its sub-tile offset (ox,oy) toward zero, so the renderer can draw
 * the figure gliding between tiles instead of snapping.  Call before the AI /
 * command steps that ask actors to move.
 */
void actors_motion_tick(void);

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
