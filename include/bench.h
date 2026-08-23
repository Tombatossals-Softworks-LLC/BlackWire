/*
 * bench.h - The Wire Bench: post-mission tape work on the Meridian 5-40.
 *
 * PORTABLE.  The Director's Cut's signature minigame (docs/directors-cut/
 * 06_WIRE_BENCH.md), v1 realisation: every line the player got on tape that
 * carries a ~redacted~ span becomes a SEGMENT.  Per segment the player tunes
 * three filter sliders until the waveform settles (the target profile is
 * derived from the mission seed - deterministic, no RNG consumed), which
 * resolves the redaction into CANDIDATES: the true word plus authored decoys.
 *
 * CERTIFY is testimony.  A correct certification firms the evidence; a wrong
 * one looks identical at the bench and detonates at the debrief - the defense
 * catches it, the item's chain is voided and legal heat spikes.  Leaving a
 * word uncertified is always legal, and always weaker.
 *
 * Runs in its own game state (GS_BENCH) between the operation and the
 * debrief; no world simulation is active.
 */
#ifndef BW_BENCH_H
#define BW_BENCH_H

#include "blackwire.h"

#define BENCH_MAX_SEGMENTS 8
#define BENCH_SLIDERS      3
#define BENCH_SLIDER_MAX   7          /* slider positions 0..7               */

/* Per-segment phase. */
#define BP_TUNE     0                 /* working the filters                  */
#define BP_RESOLVED 1                 /* candidates up, pick and certify      */

/* Certification bonuses / penalties (evidence reliability + legal heat). */
#define BENCH_CERT_BONUS   30
#define BENCH_SKIP_PENALTY 20
#define BENCH_FALSE_HEAT   40

/*
 * bench_begin - build the session from the wire's captured, still-redacted
 * lines.  Returns the number of segments (0 = nothing to work; skip GS_BENCH).
 */
int bench_begin(void);

/*
 * bench_update - one 25 Hz tick of bench interaction: slider work, candidate
 * selection, certify (confirm) or leave-redacted (cancel).  Advances through
 * the segments; after the last one it finalises consequences (false
 * certifications void their evidence's chain and add legal heat).
 */
void bench_update(const InputIntent *in);

/*
 * bench_done - TRUE once every segment is certified or skipped and the
 * consequences are applied; the caller moves on to GS_DEBRIEF.
 */
int bench_done(void);

/*
 * bench_render - draw the bench screen with renderer primitives (called from
 * state_render; render_begin_frame/render_end_frame bracket it).
 */
void bench_render(void);

/* --- Introspection (UI + host tests) --------------------------------------- */
u8   bench_segment_count(void);
u8   bench_current(void);             /* current segment index                */
u8   bench_phase(void);               /* BP_* of the current segment          */
u8   bench_candidate_count(void);
const char *bench_candidate(u8 idx);
u8   bench_truth_index(void);         /* which candidate is the real word     */
void bench_debug_targets(u8 out[BENCH_SLIDERS]);
void bench_set_sliders(u8 a, u8 b, u8 c);

#endif /* BW_BENCH_H */
