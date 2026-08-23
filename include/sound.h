/*
 * sound.h - Noise as a designed system (Director's Cut doc 08 s1.3).
 *
 * PORTABLE.  Every noise the agent (or the world) makes is a NOISE EVENT with a
 * loudness; it spreads from its tile, is halved crossing into another room, and
 * is masked by a room's ambient noise (a kill floor or a card game hides a lot).
 * Guards who hear it get suspicious and, if it is loud enough, come to look.
 * The van hears what the wire hears: a noise near a live bug reaches the handler.
 *
 * A footstep barely carries; a gunshot carries across the whole building.  A
 * good player spends the ambient - moves while the compressor cycles, plants
 * while the crowd roars - and never makes a sound that outruns the room.
 */
#ifndef BW_SOUND_H
#define BW_SOUND_H

#include "blackwire.h"

/* Loudness tiers (doc 08: footstep < door < crate < glass < gunshot). */
#define SND_FOOTSTEP  2
#define SND_PICK      3     /* working a lock                                 */
#define SND_DOOR      4     /* a door opening / a wedge kicked                */
#define SND_CRATE     5     /* a clipped crate                               */
#define SND_GLASS     8     /* breaking glass                                */
#define SND_GUNSHOT  14     /* the loudest thing on the floor                */

/* sound_reset - clear any per-mission sound state (currently none; kept for
 * symmetry and future echo/decay tables). */
void sound_reset(void);

/*
 * sound_emit - a noise event of 'loudness' at tile (tx,ty).  Every hunter that
 * hears it above the room's ambient mask gains suspicion proportional to how
 * loud it reaches them; a loud event sends the nearest hearer to investigate.
 * A noise near a live wire bug also reaches the van (a handler-side hint).
 */
void sound_emit(int tx, int ty, u8 loudness);

/*
 * sound_heard_at - how loud a 'loudness' event at (sx,sy) reaches (lx,ly):
 * loudness minus travel and one halving per room boundary, minus the listener
 * room's ambient mask.  0 or less = not heard.  Exposed for tests.
 */
int sound_heard_at(int sx, int sy, int lx, int ly, u8 loudness);

#endif /* BW_SOUND_H */
