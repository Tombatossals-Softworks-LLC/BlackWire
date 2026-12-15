/*
 * exfil.h - Object exfiltration (Director's Cut doc 05, M09).
 *
 * PORTABLE.  Some evidence cannot be photographed - it has to LEAVE the
 * building.  A mission places an EV_REEL item; the agent picks it up (SEARCH on
 * it), and while he carries it he is slow (half speed) and cannot hide.  He wins
 * the object by carrying it onto the exit (RETREAT), where its COLLECT
 * completes.  Dropped or lost with the agent, it is gone.  No RNG.
 */
#ifndef BW_EXFIL_H
#define BW_EXFIL_H

#include "blackwire.h"

/* exfil_reset - drop any carry state (call at mission start). */
void exfil_reset(void);

/* exfil_carrying - non-zero while the agent is hauling the object. */
int  exfil_carrying(void);
void exfil_request(void); /* at X after RETREAT or direct fire */
void exfil_step(void);    /* finish a pending escort extraction */

/*
 * exfil_try_pickup - if an uncollected EV_REEL sits in the agent's room and he
 * is not already carrying, hoist it (sets RKF_CARRYING, breaks cover).  Returns
 * TRUE if a pickup happened - the SEARCH command calls this first.
 */
int  exfil_try_pickup(void);

/*
 * exfil_try_deliver - if the agent is carrying, capture the object and complete
 * its COLLECT (called when he reaches the exit).  Returns TRUE if delivered.
 */
int  exfil_try_deliver(void);

#endif /* BW_EXFIL_H */
