/*
 * counts.h - The indictment: counts, elements, and the campaign case.
 *
 * PORTABLE.  Replaces the flat evidence score with the counts model (Director's
 * Cut doc 07).  The campaign is an eight-count indictment; each count needs a
 * WHO, an ACT, and independent CORROBORATION.  Evidence captured in any mission
 * is ingested at that op's debrief and slots into whatever count elements it
 * satisfies - so a photo from one night corroborates a tape from another for
 * free.  A fabricated element (a wrong Bench certification, ETAG_FALSE) fills
 * its slot poisoned and dismisses the whole count.
 *
 * "Win the mission, lose the case" gets its teeth here: a clean extraction with
 * no corroboration is a WEAK count; a fabricated word is a DISMISSED one.
 *
 * Persistence: the indictment lives in CampaignState and round-trips through
 * the .sav.  The 18-char case code does NOT yet carry it (doc 07 s7 extension),
 * so a code-only restore rebuilds progress but starts the indictment empty.
 */
#ifndef BW_COUNTS_H
#define BW_COUNTS_H

#include "blackwire.h"

/* A count's overall standing (reuses the Verdict ladder). */
/* VERDICT_DISMISSED / WEAK / SOLID / AIRTIGHT - see blackwire.h */

/* counts_reset - clear the whole indictment (fresh campaign). */
void counts_reset(void);

/*
 * counts_ingest_mission - walk g_game.evidence after an op and slot every
 * captured item into the counts it satisfies.  Higher-reliability sources win
 * a contested slot; a chain-valid true source fills ELEM_FILLED; an ETAG_FALSE
 * source fills ELEM_FALSE (poisoning that count).  Independence is enforced:
 * CORROBORATION must be a different evidence type than the ACT.  Called once
 * per debrief; idempotent for the same evidence set.
 */
void counts_ingest_mission(u8 mission_id);

/* count_status - the Verdict for count 'i' from its filled elements,
 * their reliabilities, and the campaign's legal heat. */
u8 count_status(u8 i);

/* counts_sustained - how many counts are SOLID or better (the number the
 * State can presently take to trial). */
u8 counts_sustained(void);

/*
 * count_contradiction - TRUE if count 'i' holds a fabricated element alongside
 * genuine ones: the false testimony conflicts with the real evidence, and the
 * defense will find it.  The Board flags these and Carini asks the question
 * (doc 07 s5).
 */
int count_contradiction(u8 i);

/* counts_any_contradiction - TRUE if any charge is in contradiction. */
int counts_any_contradiction(void);

/*
 * count_withdraw_false - resolve a contradiction by withdrawing the count's
 * fabricated element(s): the slot empties and the charge recovers to whatever
 * the honest evidence supports.  The legal heat already spent on the forgery
 * is not refunded - you tried.  Returns TRUE if anything was withdrawn.
 */
int count_withdraw_false(u8 i);

/* counts_campaign_verdict - the aggregate Verdict over the whole indictment. */
u8 counts_campaign_verdict(void);

/* --- Display ---------------------------------------------------------------- */

/* count_title - the charge's headline ("BRIBERY - G. MALEC"). */
const char *count_title(u8 i);

/* count_role_name - "WHO" / "ACT" / "CORROB". */
const char *count_role_name(u8 role);

/*
 * count_elem_note - the clerk's annotation for one element slot: "(clear)",
 * "(muffled)", "(uncorroborated)", "(FABRICATED)", or "--" when empty.
 */
const char *count_elem_note(u8 i, u8 role);

/*
 * counts_clerk_line - the one-sentence bottom line in the clerk's voice, e.g.
 * "THE STATE CAN SUSTAIN 2 COUNTS."  This is the score.
 */
const char *counts_clerk_line(void);

#endif /* BW_COUNTS_H */
