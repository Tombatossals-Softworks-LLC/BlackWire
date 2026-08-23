/*
 * sparrow.h - SPARROW: the rookie as a voice and a person.
 *
 * PORTABLE.  The behaviour system (ai_rookie.c) already models the relationship
 * - obedience, trust, instinct, panic.  This module makes it read as a person:
 * Adam Wrobel, callsign SPARROW, who says "Nest," never "boss," whose sentences
 * shorten as his nerve drops, and who speaks at the beats that reveal him
 * (in position, waiting out a cone, hesitating, refusing, ducking a near miss,
 * capturing, panicking, coming home).  Lines are drawn from doc 03/11.
 *
 * Determinism: barks rotate through fixed pools by a per-cue counter and never
 * touch bw_rand(), so the AI's random stream - and every replay - is unchanged.
 */
#ifndef BW_SPARROW_H
#define BW_SPARROW_H

#include "blackwire.h"

/* Speech cues - the moments SPARROW has something to say. */
typedef enum {
    SP_IN_POSITION = 0, /* infiltrated, first breath                          */
    SP_HOLDING,         /* waiting out a patrol at cover (calm)               */
    SP_HESITATE,        /* an order he doesn't like (delayed)                 */
    SP_REFUSE,          /* an order he won't take (kill box)                  */
    SP_NEAR_MISS,       /* instinct auto-hide: he saved himself              */
    SP_STRAINED,        /* stress crossing into the strained band            */
    SP_PANIC,           /* past his limit                                     */
    SP_CAPTURE,         /* got the shot / the tape / the book                */
    SP_EXTRACT,         /* moving to the way out                             */
    SP_CUE_COUNT
} SparrowCue;

/* sparrow_reset - new op: clear cooldowns and the bark rotation. */
void sparrow_reset(void);

/*
 * sparrow_say - speak the line for 'cue', rate-limited so he doesn't chatter.
 * High-priority cues (REFUSE, PANIC) always speak; the rest are suppressed
 * while a recent bark is still cooling down.  Routes through bw_radio so the
 * line types out on the wire ticker.
 */
void sparrow_say(u8 cue);

/* sparrow_tick - advance the bark cooldown one logic tick. */
void sparrow_tick(void);

/* --- Identity & the readable dials ----------------------------------------- */

const char *sparrow_callsign(void);   /* "SPARROW"                            */
const char *sparrow_surname(void);    /* "WROBEL"                             */

/*
 * sparrow_instinct_word - the INSTINCT dial as a single word the player reads
 * at a glance: GREEN / STEADY / SHARP / VETERAN, from the field stats.
 */
const char *sparrow_instinct_word(const RookieState *rk);

/*
 * sparrow_nerve - the NERVE dial (0..255): how far he is from breaking right
 * now - 255 = steady, 0 = about to go.  It is the inverse of stress, so the
 * gauge falls as he frays.
 */
u8 sparrow_nerve(const RookieState *rk);

#endif /* BW_SPARROW_H */
