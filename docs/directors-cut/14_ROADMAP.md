# 14 — The Slice That Proves the Cut & The Production Roadmap

**Document status:** Director's Cut, canonical production plan. Supersedes
`02_ROADMAP.md` from milestone M3′ onward (M0–M2 achievements stand — the
engine work already done is the foundation, not waste).

---

## PART A — Vertical Slice 2: "Night One"

The original slice (03_VERTICAL_SLICE.md) proved the floor. **Slice 2 must
prove the braid** — floor + wire + Bench + counts in one continuous evening
of play. If Slice 2 is fun, the game is fun.

### Mission: **M01 "Warehouse on Cermak"** (Director's Cut build)
- **Map:** the existing validated 32×24 `cermak_warehouse_01` — unchanged.
  (Reusing the proven map de-risks the slice and isolates the new systems.)
- **Actors:** rookie (SPARROW stats per M01 tuning table), guard_01
  (patrol_main), guard_02 (patrol_office), suspect_malone, courier_vann
  *(new: arrives 01:40, sits with Malone until 03:30)*, civilian_dock.
- **Channels/tape:** `ch_office` (BUG, armed by PLANT_BUG) · 6:00 tape ·
  one reel swap available.

### Exact objectives
1. PLANT_BUG room_office *(required)*
2. RECORD ≥2 count elements from the Malone–courier meet *(required — the
   new objective type `RECORD_ELEMENTS`)*
3. PHOTO suspect_meeting *(required)*
4. EXTRACT *(required)*
5. COLLECT cash_ledger *(optional)*
6. HIDDEN: courier's plate through the dock door during the truck window.

### Exact wire script (the braid, timeline from 00:00)
- 00:40 ch dead — office empty; small-talk on the dock (audible if… no
  channel: teaches that unbugged rooms are silence).
- 01:40 courier arrives (log line). 02:00–03:30 THE MEET, in three phases:
  small talk (worthless, 50 s) → **the fixtures sentence** (element: ACT,
  redact-damaged: HUM) → **the Tuesday schedule** (element: ACT#2, clean)
  → 03:10 "you hear about the rail yard?" (story seed, MARK-worthy).
- 02:20 guard_01 shifts route toward SPARROW's likely position (scripted
  squeeze — the meet's best material lands while the floor is hottest).
- 05:00 truck at dock (existing event). 05:30 sweep rumor line on ticker
  (foreshadow only, no sweep in M01).
- Malone alarmed at any point → burns ledger (existing behaviour).

### Exact Bench session (3 segments, guided)
1. Clean segment (certify tutorial — no candidates, one CERTIFY).
2. HUM segment — the fixtures sentence; slider profile teach; 2 candidates
   ("fixtures"/"figures" — certifying "figures" is the tutorial's live-fire
   false-evidence lesson, flagged gently by Carini's note at the Board).
3. Out-of-order splice pair (clock reference clue).

### Exact dialogue
Briefing per doc 11 §4; floor barks from doc 11 §5 (lines 1–10, 19–28);
fail/win lines from the existing M01 table (kept); one new debrief beat:
Sloan line 1 (doc 11 §9) over the verdict card.

### Exact win/loss
- **SUCCESS:** required objectives + rookie out + ≥2 elements certified
  true + chain intact → Board shows Count 1 at SOLID. **AIRTIGHT** with
  ledger clean + 3 elements.
- **PARTIAL:** extraction + <2 usable elements (tape mismanaged) → the
  slice's signature lesson: *you can ghost the building and still lose.*
- **FAIL:** existing conditions (rookie dead / corrupt clock / ledger
  burned / time out).

### Exact technical scope (the M3′ gate)
`wire.c` + MON-3 panel + tape/REC/MARK + reel swap · murmur bank + silence
policy state machine · `bench.c` + Bench screen (3-segment content) ·
counts v1 (1 count, 3 elements) + a one-card Board · `RECORD_ELEMENTS`
objective in `bwmission.py` + wire-script validation · van heat **stubbed
to display-only** (full system is M4′) · everything host-tested +
screenshot targets (`screenshot-wire`, `screenshot-bench`, `screenshot-board`).

**Acceptance tests (all in WinUAE A500/1 MB, plus host determinism):**
1. The braid: a player who parks SPARROW safely and works only the wire
   still experiences three decision points; a player who ignores the wire
   extracts clean and gets PARTIAL. Both legible at the Board.
2. Tape pressure: recording from 00:00 runs dry before the Tuesday
   sentence — provably, via the deterministic harness.
3. Bench: the false candidate ("figures") is choosable, detonates at the
   Board with a legible note, and the session is completable by a
   first-time player in <5 minutes.
4. Silence policy audible: music exits on quality-high monitoring and
   re-enters on alarm, no clicks.
5. 50/25 Hz stable through the meet + truck + typing worst case;
   chip ≤ 340 KB measured.
6. **The whisper test:** a cold playtester, asked afterward "what is this
   game?", answers with some version of *"you're listening"* — not
   *"you sneak."* If they say sneak, the braid isn't braided; iterate.

## PART B — Roadmap

Team assumption unchanged (02_ROADMAP §0). Weekly WinUAE build, monthly
real-A500 soak. **Content freeze discipline:** the engine froze at M2;
the *systems* freeze at M5′; after that, missions are data and writing.

| ID | Phase | Exit criterion / deliverable | Risk |
|----|-------|------------------------------|:----:|
| **M3′** | **Slice 2 "Night One"** (Part A) | all 6 acceptance tests + the whisper test pass | **HIGH — the make-or-break** |
| M4′ | Systems complete | van heat + relocate blackout · doors/sound/witness/lockdown · One Gun · body-wire channel kind · voice-needle beat · injury/capture · difficulty modes plumbed | MED |
| M5′ | Casework complete | full 8-count Board · contradictions · mail · consequence-flag bus · case codes v2 · **systems freeze** | MED |
| M6′ | Campaign Alpha | M01–M10 authored, compiled, winnable; placeholder Bench data everywhere; story text first-pass; both ADFs close with margin | MED (the grind) |
| M7′ | Audio & art beta | 12 MODs (decimation-tested) · 30 SFX · all screens final · portraits · Bench/Board final art | LOW-MED |
| M8′ | Tuning & endings | difficulty passes on all 4 modes · trust/refusal tuning vs. harness (the doc 13 hill) · 3 endings + failure epilogue playable from real campaign states | MED |
| M9′ | Hardening | real-HW soak (A500 512+512, A500+, A1200 compat run) · trackloader/bootblock master · save/code torture tests · full-campaign playthroughs ×20 seeds | MED |
| M10′ | Gold | 2× ADF master, manual copy (incl. Meridian 5-40 spec pages), case-code card | LOW |
| — | AGA/enhanced (post-gold) | side ops, Darkroom, 11 kHz bank | LOW |

**Build first:** `wire.c` on the host harness with a scripted M01 timeline
— *before any art*. The tape economy must prove itself in a text-mode test
where the only output is the transcript log and the tape counter. If it's
tense there, it's tense everywhere.

**Build last:** endings, title-screen retitle art, the manual.

**Do not build until their gate:** anything in doc 13 §1 (never), van heat
(M4′), the 1968 double-session (M6′ content, after Bench UX is proven).

**Standing acceptance criteria (every milestone):** `make test` green ·
winnability + wire-script gates pass · chip/slow budgets measured under
ceiling · determinism replay byte-identical on host and emulator ·
no doc/code divergence (the TDD authority rule extends to this folder).
