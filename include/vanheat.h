/*
 * vanheat.h - Van heat and the relocation blackout.
 *
 * PORTABLE.  The van is a piece on the board (Director's Cut doc 02 s3): it
 * is parked on a real street, and it can be MADE.  Heat rises from radio
 * traffic (every order the handler transmits), from the wire radiating while
 * it records, and from simply sitting on the block too long.  When a lookout
 * makes the van the handler faces one hard choice:
 *
 *   HOLD     - coverage intact, but the heat keeps climbing and the building's
 *              suspicion has jumped: they are watching now.
 *   RELOCATE - 45 seconds of total blackout.  No camera, no wire, no orders.
 *              The agent is alone with his last instruction and his instincts
 *              while the van moves.  The scariest, cheapest beat in the game.
 *
 * No world simulation stops during a blackout - guards patrol, the meet talks,
 * tape you cannot see runs out.  The handler is simply blind.
 */
#ifndef BW_VANHEAT_H
#define BW_VANHEAT_H

#include "blackwire.h"

/* --- Tuning (heat is a 0..255 meter) -------------------------------------- */
#define VANHEAT_MADE_AT     200   /* a lookout makes the van at/above this    */
#define VANHEAT_ORDER        14   /* each transmitted order adds this          */
#define VANHEAT_REARM        40   /* after HOLD, re-arm only this much higher   */
#define BLACKOUT_SECONDS     45   /* the relocation blackout, in mission secs   */

/* --- Lifecycle ------------------------------------------------------------- */

/* vanheat_reset - clear heat/made/blackout (called on mission load). */
void vanheat_reset(void);

/* vanheat_start - mission start: cold van, no blackout, armed. */
void vanheat_start(void);

/*
 * vanheat_step - one 25 Hz tick: ambient rise from being parked and from the
 * recording wire, fire the "made" decision when heat crosses the threshold,
 * and count down an active blackout (restoring the console at zero).
 */
void vanheat_step(void);

/* vanheat_add - a transmission (an issued order) raised the van's heat. */
void vanheat_add(u8 amount);

/* --- The made decision ----------------------------------------------------- */

void vanheat_hold(void);      /* keep coverage; heat climbs; they watch        */
void vanheat_relocate(void);  /* go dark for BLACKOUT_SECONDS                   */

/* --- Queries (UI + tick gating + tests) ------------------------------------ */

u8  vanheat_level(void);        /* 0..255                                      */
int vanheat_made(void);         /* TRUE while a HOLD/RELOCATE choice is pending */
int vanheat_blackout(void);     /* TRUE during a relocation blackout            */
u16 vanheat_blackout_left(void);/* whole seconds of blackout remaining          */

/*
 * vanheat_locked - TRUE when the console must not accept orders or wire input
 * this tick (a made-decision is pending, or the van is dark).  tick_van gates
 * van_update on this.
 */
int vanheat_locked(void);

#endif /* BW_VANHEAT_H */
