# BLACK WIRE — The Brutal Full-Spectrum Audit

**Document status:** Director's Cut, part 0 of 15. Read this first.
**Auditor stance:** nothing is protected. Every verdict below is graded against
one bar only: *could this have been whispered about in 1991 as the impossible
Amiga game?* Not "good for a homage." Legendary or nothing.

**What was audited:** the entire repository as it stands — the TDD
(`01_TECHNICAL_DESIGN.md`), the vertical slice spec, the M01 design, the
generated M02–M12 campaign, the source tree, the asset spec, and the built ADF.
This is an audit of a real project, not a pitch deck.

---

## The headline verdict

> **This is an A-grade engine wrapped around a C-grade game.**
> The machine is built. The reason to play it is not.

The engineering is genuinely excellent — top-percentile for an Amiga homebrew
project and credible as 1991 commercial discipline. The memory budget is real
and honest. The blitter strategy (row-interleaved buffers, restore-from-clean,
byte-wise text) is the correct professional layout. The deterministic
host-testable sim and the mission compiler with a winnability gate are things
most *shipped* Amiga games never had. The corrupt-police clock and
chain-of-custody are two authentically great pressure ideas.

And yet, played honestly, the current game is: **move a cursor, order a sprite
to a room, wait, take a photo, walk out, read a score.** Eleven of the twelve
missions are generated from one template with four verbs. There is no story, no
cast, no twist, no signature mechanic, no minigame, no reason a magazine would
put it on the cover. The van — the icon of the game — is a *periscope*, not an
instrument. The player watches; the player does not *listen*.

The fix is not more engine. The fix is to give the player a second job —
**working the wire itself** — and to replace the generated campaign with ten
authored operations that carry an actual story. Everything in this Director's
Cut flows from that.

---

## Area-by-area verdicts

| # | Area | Grade | One-line verdict |
|---|------|:-----:|------------------|
| 1 | Title & identity | **B−** | "BLACK WIRE" is a keeper; "The Cicero Directive" is paperwork nobody can hear. Retitle the subtitle. |
| 2 | Core fantasy | **C+** | Currently "commander of a stealth sprite." Must become "the handler on the wire." |
| 3 | Hardware realism | **A** | The TDD is the best document in the repo. The danger is the tech outclassing the design. |
| 4 | Gameplay loop | **C+** | One attention stream, four verbs, dead time between orders. Needs the second stream. |
| 5 | The surveillance van | **B−** | Beautiful chrome, alive presentation — but plays as a menu with a map. |
| 6 | The rookie | **B** | The *system* (hesitate/refuse/suggest/panic/learn) is genuinely good. The *character* does not exist. He has no name. |
| 7 | Story | **D** | A codename and a difficulty curve is not a story. No cast, no mystery, no endings. |
| 8 | Mission structure | **D+** | M01 alone is a B+. M02–M12 are one template with knobs — the exact "plant bug and leave" repetition this game must never have. |
| 9 | Signature minigame | **F** | Absent. Nothing back-of-box. |
| 10 | Evidence system | **C+** | Chain-of-custody: excellent idea. Scoring: points with extra steps. No interpretation, no uncertainty, no false evidence. |
| 11 | Infiltration & action | **B−** | Solid cheap-AI foundation. Violence is currently a stat, not an event. |
| 12 | Difficulty | **C** | One knob set. No modes, no ironman, no injury economy. |
| 13 | Art direction | **B** | The 16-colour palette is genuinely good. Missing: portraits with range, the two new screens, motif discipline. |
| 14 | Audio direction | **B−** | Infrastructure done (ptplayer, dynamic patterns). Content plan thin; no voice identity; no silence design. |
| 15 | Writing | **C** | M01's radio lines are decent. Everything else is unwritten. |
| 16 | Technical approach | **A−** | C + 68000 asm via vbcc, host-verified: the right call. Ratified unchanged. |

---

## 1. Title and identity — B−

**"BLACK WIRE" survives the audit.** It is a strong 1991 mark: two hard
syllable pairs, prints huge on a box, and it means three true things at once —
the wiretap, the severed line on the defeat screen (already in the art), and
black work. It is *not* cyberpunk as long as the art direction holds the sodium
/rain/analog line, which it currently does. The brand equity already built into
the repo (title art, the hanging-wire motif, the spark animation) is real value.

**"The Cicero Directive" fails the audit.** A *directive* is a memo. You cannot
photograph a directive being handed over; you cannot *hear* a directive. It's
generic technothriller filler ("The [Place] [Noun]") and it points the fiction
at a document instead of at what the player actually does all game: **listen,
record, and take tape to court.** The subtitle must name the thing the whole
game is about.

**Final title: `BLACK WIRE: The Cicero Tapes`.**
Full 20-candidate list, scoring, and the identity kit are in
[`01_IDENTITY.md`](01_IDENTITY.md). Short version of why: *tapes* are physical,
audible, legal, and period-perfect (every juror in 1988 knew what surveillance
tapes were); "Cicero" carries seventy years of Chicago criminal weight without
naming a single real person; and the retitle costs one string and one logo line
in an existing art pipeline.

## 2. Core fantasy — C+

The pitch says "you are the brain in the van." The build says "you are a cursor
with a conscience." The difference: in the current loop the player's only
expressive act is *choosing which order to issue next*. Between orders they
spectate. That is the L.A. Crackdown weakness lovingly reproduced, and it is
the one thing a spiritual successor must fix.

The fantasy that no other Amiga game owns — defined fully in
[`01_IDENTITY.md`](01_IDENTITY.md) — is **the handler**: one ear on a young
agent's breathing, one ear on the most dangerous conversation in Chicago, a
finite reel of tape turning, and the certainty that you cannot listen to
everything at once. Command games exist. Stealth games exist. *Nobody on the
Amiga owns "attention as ammunition."*

## 3. Hardware realism — A

The TDD's budgets check out and the repo *proves* them (the ADF boots; the
planar math is host-verified pixel-for-pixel). Specific findings:

- **Chip budget (~292 KB used / ~220 KB headroom):** honest and conservative.
  The Director's Cut additions (murmur voice bank ~28 KB, bench screen art
  ~12 KB, two extra SFX) fit inside existing headroom with >150 KB spare.
  Delta table in [`12_TECH_ADDENDUM.md`](12_TECH_ADDENDUM.md).
- **The 25 Hz logic / 50 Hz render split** is right and leaves the CPU room for
  the one new hot-ish path (transcript typing — text, effectively free).
- **What should never be attempted** (and, credit due, the TDD never tries):
  digitized intelligible full speech; open-grid A*; >10 simultaneous BOBs;
  full-screen 50 Hz scrolling during van mode; real-time sample mixing on the
  CPU; a second playfield under the van. The Director's Cut adds none of these.
- **The one place the tech is *over*-invested relative to the design:** the
  campaign generator. It is a good scaffold tool and a wrong content strategy
  (see Area 8). Keep the tool, demote its output.

## 4. Gameplay loop — C+

Three structural faults:

1. **One attention stream.** The player and the rookie are the same cursor.
   When the rookie waits out a patrol (the *correct* stealth play), the player
   does nothing. The correct play must never be boring.
2. **Four shipping verbs** (MOVE/HIDE/PHOTO/PLANT_BUG — SEARCH/EXTRACT round it
   out). Every mission is therefore the same sentence with different room
   shapes. The fix is not more verbs on the floor — it is a whole second
   instrument panel in the van.
3. **Evidence is an outcome, not an activity.** You "get" the photo. You "get"
   the recording. Nothing about *getting it well* engages the player's hands.

The redesigned loop — **two interleaved attention streams (the floor and the
wire) + a finite tape economy + counts-based casework** — creates decision
pressure on a ~20–30 second cadence without a single new actor on the map.
Full redesign in [`02_CORE_LOOP_AND_VAN.md`](02_CORE_LOOP_AND_VAN.md).

## 5. The van — B−

Presentation is already alive (ticker, heartbeat bleed, static-with-suspicion,
sweep radar — all good, all kept). But functionally MON 2 is a *display* and
MON 4 is a *log*. The van becomes an instrument when:

- the **wire panel** replaces passive "bug planted → evidence unlocked" with a
  live channel the player must select, tune, and *record onto finite tape*;
- **van heat** makes the van itself a piece on the board (a lookout can make
  you; relocating costs coverage);
- the hotkey map is rebuilt around two hands: left hand on the wire
  (channels/record/filter), right hand on the floor (orders). Spec in
  [`02_CORE_LOOP_AND_VAN.md`](02_CORE_LOOP_AND_VAN.md).

## 6. The rookie — B

The behavioural system is the repo's best *design* work: the
legality-gate → obedience-roll → instinct-override pipeline, refusal that can
be *correct*, cross-mission learning weighted by playstyle. Keep all of it.

What's missing is that he is nobody. "The rookie" has no name, no neighborhood,
no family in the blast radius, no arc, and about fifteen lines. A relationship
mechanic without a person is a meter. He becomes **Adam Wróbel, callsign
SPARROW** — full character and the readable three-dial player-facing model in
[`03_ROOKIE_SPARROW.md`](03_ROOKIE_SPARROW.md). (The existing `RookieState`
struct survives unmodified; this is fiction and presentation, not a refactor.)

## 7. Story — D

The campaign doc names twelve locations and one MacGuffin. There is no
antagonist, no informant, no judge, no journalist, no boss with a secret, no
twist, no ending. For a game whose scoreboard is *a legal case*, the absence of
anyone to prosecute is fatal. Full story bible — cast, mystery, the 1968 root,
the devastating twist, three endings — in [`04_STORY_BIBLE.md`](04_STORY_BIBLE.md).

## 8. Mission structure — D+ (M01 alone: B+)

M01 is genuinely well-designed: the shadow strip, the office gap, the
greed-trap weapon crate, the four authored failure stories. It stays (rebuilt
around the wire).

M02–M12 are the audit's biggest single finding. `gencampaign.py` produces
*validated, winnable, connected* — and **identical** — missions: same four
objectives, same office-with-ledger center, same corner start, difficulty
scaled by room count and clock. That is the "plant bug and leave" death spiral
with a CI pipeline. Procedural generation is the right tool for *layout
scaffolds* and the wrong tool for *shipping campaign content* in a story game.

**Ruling:** the generator is demoted to a designer's scaffolding tool. The
shipping campaign is **ten authored operations**, each introducing a mechanic,
a location type, and a moral problem, specified mission-by-mission in
[`05_CAMPAIGN.md`](05_CAMPAIGN.md).

## 9. Signature minigame — F

Absent entirely, and the brief is right to demand one. The winner — **the Wire
Bench** (tape cleaning, splicing, and word certification on a government reel
deck, where every word you certify goes to court and a wrong certification is
*planted false evidence*) — plus the nine candidates it beat, in
[`06_WIRE_BENCH.md`](06_WIRE_BENCH.md). It is back-of-box material and it is
cheap: text, blitter bars, and four filtered murmur loops on Paula.

## 10. Evidence — C+

Chain-of-custody and "win the mission, lose the case" are keepers — they are
the game's soul. But `legal_value × reliability` summed into `evidence_score`
is points wearing a tie. Nothing can be misread, nothing can be false, nothing
connects across missions except a number.

**Ruling:** replace the score with **counts**. An indictment is a set of
charges; each count needs a WHO, an ACT, and independent CORROBORATION. Evidence
items stop being points and become *elements* that slot into counts on a case
board — including elements that are wrong, planted, inadmissible, or that the
player certified falsely at the Bench. Full model in
[`07_EVIDENCE_AND_CASEBOARD.md`](07_EVIDENCE_AND_CASEBOARD.md).

## 11. Infiltration & action — B−

The cheap-AI architecture (room graph, cone tables, bounded LOS) is correct and
stays. Gaps: doors as gameplay (locks, noise, wedges), sound as a designed
system rather than a radius check, pursuit that ends somewhere, and above all
**violence that is an event** — one gunshot should change the whole night, not
decrement `hp`. Redesign in [`08_INFILTRATION_AND_DIFFICULTY.md`](08_INFILTRATION_AND_DIFFICULTY.md).

## 12. Difficulty — C

One tuning table is not a difficulty design. Four modes (PATROL / DETECTIVE /
TASK FORCE / INTERNAL AFFAIRS), the injury-not-death economy, save rules per
mode, and how consequence — not punishment — carries between missions:
[`08_INFILTRATION_AND_DIFFICULTY.md`](08_INFILTRATION_AND_DIFFICULTY.md).

## 13–14. Art & audio — B / B−

The 16-colour palette with dual phosphor ramps is the correct signature and is
retained nearly verbatim. What's missing is scoped in the two bibles:
portraits with emotional range (already prototyped at 32×32 — good), the Bench
and Case Board screens, the motif rules (verticals, wet reflections, one red
maximum per frame), twelve track concepts, thirty SFX, the murmur-voice
technique, and — the most 1991-confident move in the whole plan — **the silence
policy**: when the wire is live and clean, the music stops.
[`09_ART_BIBLE.md`](09_ART_BIBLE.md) · [`10_AUDIO_BIBLE.md`](10_AUDIO_BIBLE.md).

## 15. Writing — C

Fifteen good lines exist. The game needs ~400. All samples demanded by the
brief — opening crawl, box copy, manual intro, 40 barks, 20 evidence
descriptions, interrogations, panic, the corrupt boss, the journalist, ending
narrations — are written in [`11_WRITING.md`](11_WRITING.md).

## 16. Technical approach — A− (ratified)

C + targeted 68000 asm, vbcc/vasm/vlink, host-verified portable core, BWAD
streaming, ptplayer. This was the right decision and it is *proven in the
repo* — no relitigation. Scorpion/AMOS/Blitz are formally rejected with reasons
in [`12_TECH_ADDENDUM.md`](12_TECH_ADDENDUM.md), along with the exact deltas
the Director's Cut requires (three new game states, four new modules, format
extensions — all additive).

---

## The ten rulings (what actually changes)

1. **Retitle** to `BLACK WIRE: The Cicero Tapes`.
2. **Add the second attention stream:** the live wire panel, channel selection,
   and the **finite tape economy**. This is the core-loop fix.
3. **Add the Wire Bench** debrief minigame — the back-of-box feature.
4. **Replace evidence scoring with counts** and add the cross-mission
   **Case Board** screen.
5. **Name the rookie** — Adam Wróbel, SPARROW — and ship his arc.
6. **Write the story bible** — Vale, Sloan, DEACON, Carini, Adler, the 1968
   root, three endings.
7. **Replace the generated campaign** with ten authored operations; demote
   `gencampaign.py` to a scaffold tool.
8. **Make violence an event** (the One Gun rule) and doors/sound real systems.
9. **Ship four difficulty modes** including INTERNAL AFFAIRS ironman.
10. **Cut ruthlessly** (list in [`13_CUTS.md`](13_CUTS.md)): no driving, no
    disguise system, no multi-agent teams, no full interrogation sim, no
    procedural shipping content, no digitized intelligible speech.

## What is explicitly preserved (do not re-break these)

- The entire memory/rendering/audio architecture and the portability rule.
- Determinism, the mission compiler, the winnability gate.
- The corrupt-police clock. Chain of custody. The rookie behaviour pipeline.
- The 16-colour palette, the 32-colour static-screen system, case codes,
  the attract loop, the controls card.
- M01's map and its four authored failure stories.

---

## Reading order for the Director's Cut

| File | Contents |
|------|----------|
| [`01_IDENTITY.md`](01_IDENTITY.md) | Title decision (20 candidates), core fantasy, box/manual copy |
| [`02_CORE_LOOP_AND_VAN.md`](02_CORE_LOOP_AND_VAN.md) | Redesigned loop, tape economy, full van UI spec |
| [`03_ROOKIE_SPARROW.md`](03_ROOKIE_SPARROW.md) | The rookie as character + system, 20 stress lines |
| [`04_STORY_BIBLE.md`](04_STORY_BIBLE.md) | Cast, mystery, twist, endings |
| [`05_CAMPAIGN.md`](05_CAMPAIGN.md) | Ten authored operations, full spec each |
| [`06_WIRE_BENCH.md`](06_WIRE_BENCH.md) | Ten minigame candidates + the winner, fully designed |
| [`07_EVIDENCE_AND_CASEBOARD.md`](07_EVIDENCE_AND_CASEBOARD.md) | Counts model, evidence taxonomy, case board screen |
| [`08_INFILTRATION_AND_DIFFICULTY.md`](08_INFILTRATION_AND_DIFFICULTY.md) | Stealth systems, the One Gun rule, four modes, saves |
| [`09_ART_BIBLE.md`](09_ART_BIBLE.md) | Full art direction + asset lists |
| [`10_AUDIO_BIBLE.md`](10_AUDIO_BIBLE.md) | 12 tracks, 30 SFX, channel policy, silence design |
| [`11_WRITING.md`](11_WRITING.md) | All copy and dialogue samples |
| [`12_TECH_ADDENDUM.md`](12_TECH_ADDENDUM.md) | Engine ratification + exact technical deltas |
| [`13_CUTS.md`](13_CUTS.md) | Ruthless cuts, fakes, AGA deferrals |
| [`14_ROADMAP.md`](14_ROADMAP.md) | Revised production plan with gates |
| [`15_DIRECTORS_CUT_PROPOSAL.md`](15_DIRECTORS_CUT_PROPOSAL.md) | The final decision document |
