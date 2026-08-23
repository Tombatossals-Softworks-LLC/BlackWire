/* =========================================================================
 * mail.h - between-mission "wire-room days": the intercepts, clippings and
 * memos that arrive on the Case Board so the story breathes between ops
 * (Director's Cut doc 05 campaign notes, doc 07 s6).  PORTABLE, C89, no RNG.
 *
 * The wire room is where you learn the wires you left alive kept talking:
 * a persistent channel pays out a name two ops later, Adler fishes for a
 * source in the Beacon, Sloan leaves a memo on the fourth floor.  Each item is
 * gated by how far the case has come (ops completed) and, for a few, by how
 * strong the indictment currently stands - so the drawer fills up, and reads
 * differently, as the campaign goes.
 * ========================================================================= */
#ifndef BLACKWIRE_MAIL_H
#define BLACKWIRE_MAIL_H

#include "blackwire.h"

/* What kind of paper is in the drawer (drives the tab colour + label). */
enum { MAIL_INTERCEPT = 0, MAIL_CLIPPING, MAIL_MEMO };

#define MAIL_LINES 3            /* up to three body lines per item */

typedef struct {
    u8          kind;           /* MAIL_*                                      */
    u8          after;          /* delivered once this many ops are completed  */
    u8          vmin;           /* campaign verdict must be >= this (0 = any)   */
    u8          vmax;           /* ... and <= this (3 = any)                    */
    const char *from;           /* sender / source label                       */
    const char *line[MAIL_LINES];/* body, 0-terminated                          */
    u8          need;           /* all these consequence flags must be set     */
    u8          deny;           /* none of these consequence flags may be set  */
} MailItem;

/* Recompute the delivered set from g_campaign (ops completed + verdict).
 * Call on entering the Case Board. */
void            mail_refresh(void);

/* How many items are in the drawer, and item i (newest first). */
u8              mail_count(void);
const MailItem *mail_get(u8 i);

/* Label / accent colour helpers for a kind (portable; colour is a palette ix). */
const char     *mail_kind_label(u8 kind);

#endif /* BLACKWIRE_MAIL_H */
