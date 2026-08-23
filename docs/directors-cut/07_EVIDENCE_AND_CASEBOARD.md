# 07 — Evidence, Counts, and the Case Board

**Document status:** Director's Cut, canonical. Replaces the
`evidence_score` sum (TDD §11) as the player-facing model. The `Evidence`
record and chain-of-custody machinery survive; scoring semantics change.

---

## 1. The principle

Evidence is not points. Evidence is **testimony waiting to be attacked.**
Every design decision below exists to make the player feel, at debrief, like
a prosecutor reading their own case with a defense lawyer's eyes.

## 2. The counts model

The campaign's scoreboard is an **indictment**: a fixed set of 8 **counts**
(charges) authored across the campaign, e.g. *Count 3: Bribery of a public
official — G. Malec*. Each count needs three **elements**:

| Element | Question | Typical sources |
|---------|----------|-----------------|
| **WHO** | Is the person identified beyond alias? | photo with face, voiceprint match, self-identification on tape |
| **ACT** | Is a criminal act established? | recorded words, documents, the ledger |
| **CORROBORATION** | Does a second *independent* source confirm? | a different evidence type, from a different mission or channel |

A count is **DISMISSED / WEAK / SOLID / AIRTIGHT** by: elements present ×
their reliability × chain-of-custody validity × accumulated legal_heat.
The campaign verdict aggregates counts — the existing epilogue logic gets a
real substrate instead of a sum.

**Why this fixes everything at once:**
- Evidence becomes **combinatorial** (a photo from M02 corroborates a tape
  from M05 — cross-mission connection falls out for free).
- **Partial success has shape**: you know *which leg* of which count you're
  missing, so "go get corroboration on Roan" is a player-formed goal.
- The score can't be grinded — a tenth photo of Malec adds nothing to a count
  that needs a voice.

## 3. Evidence taxonomy (all types shippable, all in current record format)

`type` (existing enum, kept) × new `tags`:

| Tag | Meaning | Play effect |
|-----|---------|-------------|
| LEGAL | inside warrant/authorization | full weight |
| ILLEGAL | outside authorization | see §4 — usable, never free |
| CONTAMINATED | chain broken (existing `chain_valid=0`) | weight → 0 for counts; still usable as intelligence |
| INCOMPLETE | element missing words/frames | partial weight; Bench can upgrade |
| FALSE | wrong Bench certification, or the Firm's decoys | looks identical; detonates on verdict roll or contradiction |
| PLANTED | placed to be found (the Firm salts scenes from M06) | as FALSE, plus street_sense/SPARROW may flag it ("This is sitting too pretty, Nest.") |
| HOT | politically dangerous (names a cop/judge/the unit) | entering it raises campaign pressure (Sloan scenes, Muran retaliation) |
| INADMISSIBLE | true, useful, never courtroom-legal (e.g. the 1968 reel pre-M10 choice) | intelligence only: unlocks routes, briefings, leverage |

## 4. Legality as a live choice (not a scold)

ILLEGAL evidence is deliberately *strong as intelligence*: it reveals map
intel, schedules, and channels — it makes the *next* mission easier while
making the *case* weaker (legal_heat, and any count touching it risks
poisoning). The game never wags a finger; it prices the shortcut and lets the
player meet themselves. INTERNAL AFFAIRS mode audits harder (doc 08).

## 5. Uncertainty, misreading, and communication

- Reliability is **shown as language, not numbers**: each element renders as a
  clerk's annotation — `(clear)`, `(muffled)`, `(disputed)`, `(uncorroborated)`,
  `(defense will challenge)`. Players learn the register fast, and it keeps
  the fiction airtight.
- **The player can be wrong**: false Bench words, the Firm's decoys, and honest
  misreads (the M05 "allocation" tape supports two theories until M08). The
  **contradiction mechanic**: when two entered elements logically conflict,
  the Board marks both with `※ CONTRADICTS` and Carini's margin note asks the
  question. Resolving (withdraw one, or find a third source) is Case Board
  play — the absorbed "testimony cross" candidate from doc 06.
- **Anti-overwhelm rules:** max 8 counts; max 3 elements each; everything else
  is automatically filed as intelligence (a one-line archive). The Board never
  shows more than one count's detail at once.

## 6. The Case Board screen (new state `GS_CASEBOARD`)

A 32-colour static screen between missions: a cork-and-steel board, the
8 counts as index cards in a column, red wool threads to evidence tags,
Carini's green-ink margin notes, and a drawer of intelligence items. Cursor
moves card to card; fire opens a count's detail (elements, annotations,
attack risks); `A` assigns a Bench-certified element to a count slot;
contradictions pulse amber.

Between-mission mail (persistent-channel fragments, Adler clippings, Sloan
memos) arrives here — the Board is also where the story breathes between ops.

**Scoring that isn't points:** the Board's bottom line is a single sentence in
the clerk's voice, updated each visit: *"The State can presently sustain two
counts; Count 3 will not survive suppression."* That sentence is the score.

## 7. Engineering notes

- Counts state: 8 × (3 element slots × evidence id + status) < 200 bytes in
  the campaign save. Case codes (existing password system) extend by 6
  characters to carry it.
- Contradiction table: authored pairs in campaign data (a list of mutually
  exclusive element ids) — no inference engine, pure data, feels like one.
- New module `caseboard.c`; screen art budget in doc 09. No sim, no hot path.
