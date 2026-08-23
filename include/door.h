/*
 * door.h - Doors as gameplay (Director's Cut doc 08 s1.4).
 *
 * PORTABLE.  A TF_DOOR tile is passable by default, but a mission can mark a
 * door LOCKED: it blocks movement until the agent picks it (SEARCH while
 * adjacent - pick time scales with his search stat, and it makes noise).  Any
 * open door can be WEDGED with the DIVERT/USE item: it holds shut for a few
 * seconds so a pursuer has to route around (the room graph does that for free).
 *
 * State lives in a small per-mission door table (no spare MapCell bit), loaded
 * from the BWAD 'DOOR' payload; the map stays plain terrain.
 */
#ifndef BW_DOOR_H
#define BW_DOOR_H

#include "blackwire.h"

#define MAX_DOORS 16

#define DOOR_OPEN   0
#define DOOR_LOCKED 1
#define DOOR_WEDGED 2      /* temporarily held shut (timer)                   */

typedef struct {
    u8  tx, ty;
    u8  state;
    u8  pick;              /* pick progress 0..255 while being worked         */
    u16 timer;            /* ticks left on a wedge                            */
} Door;

/* door_reset - drop the door table (per mission load). */
void door_reset(void);

/* door_load - parse a 'DOOR' payload: count, then {tx,ty,state} triples. */
int door_load(const u8 *p, u32 len);

/* door_add - register a door at (tx,ty) with an initial state. */
void door_add(u8 tx, u8 ty, u8 state);

/* door_at - the door record at (tx,ty), or NULL. */
Door *door_at(int tx, int ty);

/* door_blocks - TRUE if a door at (tx,ty) currently blocks movement (locked or
 * wedged).  tile_is_solid consults this. */
int door_blocks(int tx, int ty);

/*
 * door_pick_step - the agent works the locked door at (tx,ty) for one tick,
 * pick speed scaled by 'search' (0..255).  Emits lock noise; returns TRUE the
 * tick it springs open.
 */
int door_pick_step(int tx, int ty, u8 search);

/*
 * door_wedge_adjacent - wedge an open door next to (tx,ty) shut for a few
 * seconds against pursuers.  Returns TRUE if one was wedged.
 */
int door_wedge_adjacent(int tx, int ty);

/* door_step - advance wedge timers one tick (a wedge pops when it runs out). */
void door_step(void);

/* door_count - number of doors (UI / tests). */
u8 door_count(void);

#endif /* BW_DOOR_H */
