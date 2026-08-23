# BLACK WIRE — Production Roadmap

**Document status:** Phase 1 companion (production plan).
**Model:** small-team, milestone-gated, engine-first then content-driven.
**Authority for scope:** the Technical Design Document (`01_TECHNICAL_DESIGN.md`)
is frozen by the end of M2; after that, **content is data, the engine is
stable.**

This roadmap is written as if for a real 1991 commercial Amiga project but with
modern planning discipline: vertical slice first, hard memory/disk budgets,
test harness early, content streamed.

---

## 0. Team & cadence

A realistic 1991-style core team (roles may be one person wearing several hats):

| Role | Responsibility |
|------|----------------|
| Lead / engine programmer | Core loop, renderer, blitter/copper, memory |
| Gameplay / AI programmer | Rookie AI, guard AI, commands, evidence, mission |
| Tools programmer | `bwmission` compiler, asset pipeline, headless sim |
| Pixel artist / art director | Palette, tiles, BOBs, van chrome, title art |
| Musician / sound | MOD soundtrack, SFX bank, ptplayer integration |
| Designer / writer | Missions, routes, dialogue, difficulty tuning |

Cadence: weekly playable build in WinUAE; monthly real-A500 soak test from M3.

---

## 1. Milestones overview

| ID | Milestone | Exit criterion | Primary deliverable |
|----|-----------|----------------|---------------------|
| **M0** | Pre-production | This TDD + roadmap + slice spec approved | `docs/` complete |
| **M1** | Engine skeleton | Compiles `host` + `amiga`; main loop runs; stubs marked | `src/` tree (this commit) |
| **M2** | Tech foundations | Tilemap renders, BOBs draw, input + audio online, 1 map loads | Playable empty van + map |
| **M3** | **Vertical slice** | `M01` playable start→win/lose with full loop | `03_VERTICAL_SLICE.md` realised |
| **M4** | AI depth | Rookie hesitation/panic/suggest; guard search/alarm/corrupt cops | Believable agents |
| **M5** | Evidence & legal | Capture, chain-of-custody, debrief board, legal verdicts | "Win mission, lose case" works |
| **M6** | Content build-out | 12 missions authored, validated, winnable | Full campaign data |
| **M7** | Audio & polish | Full MOD set, SFX, dynamic intensity, title/debrief art | Feature complete |
| **M8** | Disk & master | 2× ADF, bootblock/trackloader, real-HW pass | Gold master ADFs |

---

## 2. Milestone detail

### M0 — Pre-production *(this phase)*
- Technical Design Document (done).
- Production roadmap (this file).
- Vertical slice specification (`03_VERTICAL_SLICE.md`).
- Asset specification (`04_ASSETS.md`) and first mission (`05_MISSION_M01_CERMAK.md`).
- Source tree + first-pass code skeleton (`src/`, `include/`, `Makefile`).
- **Gate:** budgets (memory, disk, time) and data formats agreed.

### M1 — Engine skeleton *(this commit)*
- Full subsystem API surface in `include/`.
- `src/` compiles in `host` profile; `main.c` runs the GS state machine with
  stubbed renderer/audio/input.
- Determinism harness: LFSR RNG, fixed-timestep loop.
- **Gate:** `make host && make test` green on a CI host; every public function
  declared; every stub tagged `/* STUB Mx: ... */`.

### M2 — Tech foundations
- Renderer: copper/bitplane setup, double buffer, van chrome paint, dirty-tile
  map viewport, masked BOB blit, 8×8 blitter font, gauges.
- Input: joystick + keyboard + optional mouse → `InputIntent`.
- Audio: ptplayer integrated; MOD plays; SFX one-shots on channel 3.
- Loader: `BWAD` container read; one real tileset + one map stream into pools.
- **Gate:** the van renders, a map scrolls with fog, one BOB walks a route, MOD
  plays, an SFX fires — in WinUAE at a stable 50/25 Hz.

### M3 — Vertical slice (the make-or-break milestone)
Implements `03_VERTICAL_SLICE.md` end to end:
- Van command UI with all 10 commands selectable (MOVE/SEARCH/PLANT_BUG/PHOTO/
  RETREAT functional; others stubbed-but-present).
- `M01` data: one warehouse map, rookie + 2 guards + 1 suspect + 1 civilian.
- Basic suspicion → search → alarm; basic rookie obedience + auto-hide.
- One bug-plant objective, one photo objective, one extraction.
- Event log, win/lose evaluation, a minimal debrief.
- **Gate:** a fresh player can start `M01`, succeed by playing carefully, and
  fail by being reckless — with readable feedback throughout. This proves the
  fun. **No further engine features start until this is fun.**

### M4 — AI depth
- Rookie: full order pipeline (legality gate, obedience roll, hesitation,
  refusal, instinct suggestion, panic, fatigue mistakes), trust dynamics.
- Guards/suspects: cone-of-vision tuning, suspicion accumulation, search sweeps,
  global alarm escalation, corrupt-police arrival + evidence destruction.
- **Gate:** designers can express "tense but fair" through stats/routes alone.

### M5 — Evidence & legal
- All evidence types capturable; chain-of-custody computed; `legal_heat` and
  `civ_harm` tracked; spoilage by corrupt cops.
- Debrief evidence board with DISMISSED/WEAK/SOLID/AIRTIGHT verdicts.
- Campaign consequences for PARTIAL outcomes.
- **Gate:** at least one mission is winnable tactically but loseable legally,
  and the debrief explains *why* clearly.

### M6 — Content build-out
- 12 missions authored in text, compiled, validated, headless-smoke-tested.
- Difficulty curve from training op to the Cicero finale.
- Rookie growth arc across the campaign (stat progression tuned).
- **Gate:** every mission passes `bwmission --validate` and the winnability
  smoke test; full campaign completable.

### M7 — Audio & polish
- Complete MOD soundtrack; full SFX bank; dynamic intensity hooks.
- Title (32-colour), briefing, and debrief art.
- Readability, colour, and feel pass (noir palette lock).
- **Gate:** feature-complete; content-locked; bug-fix only after this.

### M8 — Disk & master
- 2× ADF layout; disk-swap UX between missions; save/load.
- Bootblock + trackloader for OS-light master; real-A500 soak (1 MB).
- Compatibility matrix (A500 OCS, A500+ ECS) in WinUAE + at least one real unit.
- **Gate:** gold master ADFs verified on real hardware and emulator.

---

## 3. Dependency graph (build order, not calendar)

```
TDD/format freeze ──► loader (BWAD) ──► tileset+map render ──► BOB render
        │                   │                  │                  │
        ▼                   ▼                  ▼                  ▼
   bwmission tool ──► M01 data ──────────► vertical slice (M3) ◄── input + audio
                                                 │
                          ┌──────────────────────┼───────────────────────┐
                          ▼                       ▼                       ▼
                   rookie AI (M4)          guard AI (M4)          evidence/legal (M5)
                          └───────────────► content build (M6) ◄──────────┘
                                                 │
                                                 ▼
                                        audio/polish (M7) ──► disk/master (M8)
```

The critical path is **format freeze → loader → render → slice**. The tools
track (`bwmission`) is parallelisable and must not block the slice; until it
exists, `M01` data can be hand-assembled into a `BWAD` by a throwaway script.

---

## 4. Memory & disk gates (enforced every milestone)

- Chip RAM resident must stay **≤ ~292 KB** (per TDD §5.1); CI fails a mission
  whose streamed assets would exceed the chip budget.
- Slow RAM resident **≤ ~295 KB**.
- Per-mission payload **≤ 160 KB**; `bwmission` rejects oversize missions.
- 2× ADF: disk-1 boot set + M01–M04; disk-2 M05–M12 + heavy art/MOD.

These are not aspirations; `bwmission --validate` and a CI memory-report step
treat a breach as a build failure.

---

## 5. Testing strategy

1. **Host unit tests** (`make test`): evidence scoring, chain-of-custody,
   suspicion math, rookie obedience rolls, LFSR determinism, LOS, route stepping.
2. **Headless mission sim**: run a mission for its full time limit with a
   scripted "good" input and a scripted "reckless" input; assert good→SUCCESS,
   reckless→FAIL. Catches unwinnable/trivial missions in CI.
3. **Emulator soak**: weekly WinUAE/FS-UAE full-playthrough; watch for blitter
   glitches, audio dropouts, chip-RAM exhaustion.
4. **Real-hardware pass** (from M3, monthly): A500 1 MB, floppy boot.

---

## 6. Risk-burndown schedule

| Risk | Retired by |
|------|-----------|
| "Is the loop fun?" | M3 vertical slice gate |
| Chip RAM fits real missions | M2 (first real asset load) + M6 budget CI |
| Blitter/AI cost at 50/25 Hz | M2 perf probe + M4 worst-case mission |
| MOD + SFX coexist in 4 ch | M2 audio bring-up |
| OS takeover stability | M8 (kept OS-friendly until then) |
| Mission fairness | M6 headless winnability harness |

---

## 7. Definition of done (campaign)

- Boots from ADF on A500 (1 MB) in WinUAE and on real hardware.
- 12 missions, each winnable and loseable for legible reasons.
- Rookie demonstrably learns and reacts across a playthrough.
- At least one mission teaches "win the fight, lose the case."
- Stable 50 Hz display / 25 Hz logic; no chip-RAM overflow; no audio dropouts.
- 2× ADF master, save/continue, clean disk-swap UX.

---

*Next: `03_VERTICAL_SLICE.md` defines exactly what M3 must contain.*
