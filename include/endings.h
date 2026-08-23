/* =========================================================================
 * endings.h - the campaign's final branch: what SPARROW's handler does with
 * the 1968 reel (PORTABLE, C89, no RNG).
 *
 * The ending is a product of three things the whole game has been building
 * toward (doc 04 s6):
 *
 *     (state of the counts at M10)  x  (one explicit final choice)
 *                                   x  (SPARROW's trust band)
 *
 * The explicit choice is the reel:
 *     FC_VERDICT - enter it into evidence          -> A  THE VERDICT
 *     FC_FIRE    - give the reels to Roz Adler      -> B  THE FIRE
 *     FC_DEAL    - trade it to Vale for the meeting  -> C  THE QUIET ROOM
 *
 * The counts state colours the verdict badge; trust selects each ending's
 * personal coda.  This module owns the branch logic and all ending copy so it
 * is host-testable independent of the renderer.
 * ========================================================================= */
#ifndef BLACKWIRE_ENDINGS_H
#define BLACKWIRE_ENDINGS_H

#include "blackwire.h"

/* The three roads out of the Cicero case. */
enum {
    FC_VERDICT = 0,   /* enter the reel into evidence   -> Ending A            */
    FC_FIRE,          /* give the reels to the press    -> Ending B            */
    FC_DEAL           /* trade the reel to Vale         -> Ending C            */
};
#define FINAL_CHOICE_COUNT 3

/* Trust at or above this reads as the "warm" coda; below it, the cold one
 * (doc 04 s6).  Ending C's coda is trust-independent by design. */
#define ENDING_TRUST_HIGH 150

/* Longest ending body is 5 lines; the renderer can size to this. */
#define ENDING_MAX_LINES  5

void        endings_reset(void);            /* cursor/choice back to FC_VERDICT */
void        endings_set_choice(u8 fc);      /* commit the player's pick         */
u8          endings_choice(void);           /* FC_* currently committed         */
int         endings_high_trust(void);       /* 1 = warm coda, 0 = cold          */

/* Final-choice screen copy (indexed by FC_*). */
const char *endings_menu_label(u8 fc);      /* the option's short title         */
const char *endings_menu_hint(u8 fc);       /* its one-line consequence         */

/* Which roads are open depends on what the campaign remembers (doc 04 s6):
 *   A  THE VERDICT    - always open (press the case as it stands)
 *   B  THE FIRE       - needs the 1968 reel AND a press contact
 *   C  THE QUIET ROOM - needs the 1968 reel (nothing to trade otherwise)
 * Both read g_campaign.cflags. */
int         endings_road_open(u8 fc);       /* 1 if selectable given the flags   */
const char *endings_road_lock(u8 fc);       /* why it's locked, or "" if open     */

/* Committed-ending copy (reads the committed choice). */
const char *endings_title_of(u8 fc);        /* the ending a road leads to        */
const char *endings_title(void);            /* "THE VERDICT" / ...              */
const char *endings_epilogue_tag(void);     /* flag-aware closing beat, or ""     */
const char *endings_case_note(void);        /* procedural note (warrant/trace)    */
const char *endings_line(u8 i);             /* body line i, or 0 past the end   */
const char *endings_coda(void);             /* the trust-selected personal coda */

#endif /* BLACKWIRE_ENDINGS_H */
