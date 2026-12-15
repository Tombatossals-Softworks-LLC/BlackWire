/*
 * evidence.h - Evidence capture, chain of custody, scoring, and verdict.
 *
 * PORTABLE.  Evidence is the real scoreboard: "win the mission, lose the case"
 * lives here.  Captures set per-record state and compute chain-of-custody
 * validity; the debrief verdict is derived from valid legal value minus legal
 * heat (TDD section 11).
 */
#ifndef BW_EVIDENCE_H
#define BW_EVIDENCE_H

#include "blackwire.h"

/*
 * evidence_init - reset transient capture state at mission start (records are
 * loaded by the mission loader; this clears collected/timestamps as needed).
 */
void evidence_init(void);

/* Physical evidence is tied to one map square, even for two files in one room. */
Evidence *evidence_at(int tx, int ty);
Evidence *evidence_take(Evidence *e, u8 source_actor, u8 chain_valid);
void evidence_clear_tile(int tx, int ty);

/*
 * evidence_get - pointer to evidence record 'id', or NULL if invalid.
 */
Evidence *evidence_get(u8 id);

/*
 * evidence_find_at - return a hidden evidence record anchored at room/tile, or
 * NULL.  Used by SEARCH and by spoilage.
 */
Evidence *evidence_find_in_room(u8 room);

/*
 * evidence_capture - mark a record collected, stamp the tick, and set its
 * chain-of-custody validity from 'chain_valid' AND the current legal context
 * (no active sighting, warrant flags satisfied).  Returns the record, or NULL.
 */
Evidence *evidence_capture(u8 type, u8 source_actor, u8 room, u8 chain_valid);

/*
 * evidence_spoil_at - a suspect/corrupt cop destroys evidence anchored at tile
 * (tx,ty): the matching record flips to COLL_SPOILED.
 */
void evidence_spoil_at(int tx, int ty);

/*
 * evidence_recompute_chain - re-evaluate chain validity for all captured
 * records (e.g. after legal_heat rises or corrupt police arrive).
 */
void evidence_recompute_chain(void);

/*
 * evidence_total_score - sum of legal_value * reliability / 255 over captured,
 * chain-valid records, clamped to a byte for the status bar.
 */
u16 evidence_total_score(void);

/*
 * evidence_key_lost - TRUE if any ETAG_KEY evidence has been spoiled, which is
 * a mission fail condition (key_evidence_destroyed).
 */
int evidence_key_lost(void);

/*
 * evidence_verdict - derive the final Verdict from valid evidence weight minus
 * legal heat (DISMISSED / WEAK / SOLID / AIRTIGHT).
 */
u8 evidence_verdict(void);

/*
 * evidence_type_name - short display label for an EvidenceType.
 * verdict_name       - short display label for a Verdict.
 */
const char *evidence_type_name(u8 type);
const char *verdict_name(u8 verdict);

#endif /* BW_EVIDENCE_H */
