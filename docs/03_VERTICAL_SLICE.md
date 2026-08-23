# BLACK WIRE — Vertical Slice Specification (Phase 2)

**Document status:** Phase 2, canonical for milestone **M3**.
**Goal:** the smallest build that proves the whole loop is *fun and fair* —
issue orders from the van, watch a believable rookie, manage suspicion, capture
evidence, extract, win or lose for legible reasons.
**Non-goal:** breadth. One map, a handful of actors, two capture objectives.
Depth of *feel*, not quantity of content.

If the slice is fun, the game is fun. Everything after M3 is more of this.

---

## 1. Slice scope (in / out)

### IN — must be present and working
- The **surveillance van screen** with all four monitor zones laid out and the
  status bar live (timer / suspicion / stress / evidence).
- **One building map**: `cermak_warehouse_01` (a cut-down version of the full
  M01 map — see §3).
- **One rookie actor** with: movement, obedience roll, auto-hide on immediate
  danger, stress that rises near danger and triggers a visible panic warning.
- **Two guard actors** on waypoint patrols with cone-of-vision, personal
  suspicion, and a search sweep when suspicious.
- **One suspect** (stationary in the office) who is the PHOTO/BUG target and who
  flees + tries to spoil evidence if the alarm trips.
- **One civilian** (dock worker) to prove "civilian harm avoided" pressure.
- **One PLANT BUG objective** (office) and **one PHOTO objective** (suspect at
  desk) and **one EXTRACTION point**.
- **Basic suspicion system**: per-guard suspicion → search; global alarm rising
  on direct sighting; a simple corrupt-cop timer when alarm is high.
- **Basic event log** (MON 4) with radio/evidence/alarm lines.
- **Win / lose evaluation** and a minimal **debrief** (objectives + verdict).

### OUT — explicitly deferred past the slice
- Full 12-mission campaign, save/continue, campaign map.
- Interrogation/arrest depth, full evidence taxonomy, full legal verdicts
  (slice uses a simplified SOLID/WEAK/DISMISSED stub).
- Rookie cross-mission learning (stats are fixed for the slice).
- Title-screen 32-colour art, full MOD soundtrack (slice uses one MOD + the
  core SFX subset).
- Mouse control (joystick + keyboard only for the slice).
- Direct-control `GS_ACTION` polish (a minimal version is allowed but not
  required to be deep).

---

## 2. Slice command set

All 10 commands appear in the menu (so the layout is real), but only these are
**functional** in the slice; the rest are present-but-greyed (`disabled` flag)
with a "not in slice" log line if selected:

| Command | Slice behaviour |
|---------|-----------------|
| **MOVE** | Order rookie to a selected reachable tile (room-graph step). Obedience roll applies. |
| **WAIT** | Rookie holds position, lowers stress slightly, raises detection-avoidance. |
| **HIDE** | Rookie moves to nearest `TF_COVER`/`TF_SHADOW` and goes `ST_HIDDEN`. |
| **SEARCH** | At an `TF_INTERACT`/`TF_EVIDENCE` tile, attempt evidence find (uses `search` stat). |
| **PLANT BUG** | In `room_office`, plant the bug (objective 1). Consumes the bug item. |
| **PHOTO** | With LOS to the suspect, capture the meeting photo (objective 2). |
| INTERROGATE | *Present, disabled in slice.* |
| ARREST | *Present, disabled in slice.* |
| **RETREAT** | Order rookie toward the extraction tile; under fire, enters minimal action mode. |
| USE ITEM | *Present, disabled in slice* (only the bug exists, auto-used by PLANT BUG). |

---

## 3. Slice map: `cermak_warehouse_01` (cut-down)

A compact **24×20-tile** warehouse (the full M01 in `05_MISSION_M01_CERMAK.md`
is larger; the slice uses this trimmed core to keep iteration fast). Legend:
`#` wall, `.` floor, `+` door, `o` cover/crate, `E` evidence anchor, `X` exit,
`B` bug target (office), `S` suspect start, `R` rookie start, `g` guard start,
`c` civilian start, `=` shadow/low-light.

```
   0         1         2
   0123456789012345678901234
 0 ########################   row 0
 1 #......o....+....o......#
 2 #..gg..#....#....#......#     gg = guard_01 start area
 3 #......#....#....#......#
 4 #......#....#....######.#
 5 #......+....+..........+#
 6 #=====.#....#..........##
 7 #=====.#....#...oo......#
 8 #......#....#...oo......#
 9 #......######...........#
10 #......#BBBB#...........#     BBBB = office, bug + suspect
11 #......#B SB#....g......#     S = suspect_malone, g = guard_02
12 #......#BBBB#...........#
13 #......+....+...........#
14 #..oo..#....#.....oo....#
15 #..oo..#....#.....oo....#
16 #......#....#..........E#     E = cash_ledger anchor (optional)
17 #......#....#...........#
18 #..R...#....#..........c#     R = rookie start, c = civilian
19 #......#....#...........#
20 #####X##################      X = extraction
```

(The compiler reads a clean grid; the annotations above are for humans.)

- **Rooms:** `room_west_floor` (left), `room_office` (the `BBBB` box),
  `room_east_floor` (right), `room_dock` (bottom-right around the civilian).
- **Office** is the objective hub: bug target + suspect + a sight-line for the
  photo from the adjacent floor tile.
- **Extraction** `X` is bottom-centre, deliberately past patrol coverage so the
  exit is itself a tension beat.

---

## 4. Slice actors

| Actor | Type | Start | Behaviour in slice |
|-------|------|-------|--------------------|
| `rookie_agent` | ROOKIE | (3,18) | Player-commanded; obedience roll; auto-hide; stress/panic |
| `guard_01` | GUARD | (3,2) | Patrol `route_a` (west floor loop), cone vision, search-on-suspicion |
| `guard_02` | GUARD | (16,11) | Patrol `route_b` (east floor sweep), cone vision |
| `suspect_malone` | SUSPECT | (9,11) office | Idle at desk = PHOTO/BUG subject; flees + spoils evidence on alarm |
| `civilian_dock` | CIVILIAN | (23,18) | Wanders dock; harming/alarming him hurts the legal outcome |

Stats for the slice (fixed; no cross-mission growth yet):

```
rookie:  nerve 140  obedience 170  instinct 150  stealth 130
         search 140  street_sense 120  trust 160  (stress/fatigue start 0)
guard:   vision_range 5  vision_arc wide  hearing 3  speed 1.0px/tick
suspect: vision_range 4  vision_arc narrow  hearing 2  (flees on alarm)
```

---

## 5. Slice systems (minimum viable)

### 5.1 Suspicion / alarm
- A guard whose cone touches the rookie (LOS clear) adds to its `suspicion`.
- At `suspicion ≥ 96`, the guard enters `ST_SEARCHING` and walks to the
  last-seen tile, sweeping for ~6 s, then returns to patrol if nothing found.
- Direct, close sighting (`d2 ≤ 4`, clear LOS) → `ST_ALERT`/`ST_CHASING` and
  global `alarm += 80`.
- Global `alarm` decays by 1/tick when no actor is alert.
- When `alarm ≥ SUSPICION_ALARM (180)`, start `corrupt_timer = 60 s`. If it
  expires while alarm is still high → **corrupt cops arrive** (slice: a single
  `ACTOR_CORRUPT_COP` enters at `X`, hunts the rookie; suspect tries to reach
  the office evidence anchor to spoil it). This is enough to demonstrate the
  "stayed too long" failure.

### 5.2 Rookie reactions (slice subset)
- **Obedience roll** on each issued order (TDD §9.1 formula, simplified): if it
  fails and the order is risky, the rookie **hesitates** (1–2 s delay + radio
  line); if the order is plainly suicidal (steps into a live cone ≤2 tiles), he
  **refuses** and auto-`HIDE`s.
- **Auto-hide:** if a guard goes alert within 3 tiles, instinct check → rookie
  ducks to adjacent cover without an order.
- **Stress:** rises when inside a cone, near alert, or under time pressure;
  decays on `WAIT`/`HIDE` in safety. At `stress ≥ STRESS_PANIC`, MON 3 flashes a
  **PANIC WARNING** and authority drops (he may bolt) — the slice's clearest
  "you pushed him too hard" signal.

### 5.3 Evidence (slice subset)
- **Bug** (`PLANT_BUG` in office) → sets objective 1 done; arms
  `audio_evidence_01` (a passive capture if the suspect speaks — slice logs it).
- **Photo** (`PHOTO` with LOS to suspect) → sets objective 2 done; creates a
  `PHOTO` evidence record with fixed legal/reliability values.
- **Optional ledger** (`SEARCH` the `E` anchor) → `CASH_LEDGER` evidence, bonus
  score, raises risk (you lingered).
- Chain-of-custody in the slice is a single flag: valid unless the rookie was
  spotted while capturing or the corrupt cops spoiled it.

### 5.4 Event log (MON 4)
Ring buffer, 11 lines, scroll-up on new line. Slice must emit lines for: bug
planted, photo taken, evidence found, suspicion rising, guard searching, alarm
raised, corrupt police inbound, rookie panic, mission success/fail. (Exact
strings in `05_MISSION_M01_CERMAK.md` §dialogue.)

### 5.5 Win / lose (slice rules)
- **SUCCESS:** objectives 1+2 done **and** rookie reaches `X` alive **and**
  `civ_harm == 0` **and** `alarm` never forced a corrupt-cop spawn.
- **PARTIAL:** objectives done and rookie extracted, but alarm tripped or
  civilian alarmed → debrief shows WEAK case.
- **FAIL:** rookie dead, OR corrupt-cop timer expired with evidence spoiled, OR
  time limit hit before extraction.

### 5.6 Debrief (slice stub)
A single screen listing: each objective (✓/✗), evidence items captured, a
one-line verdict (`AIRTIGHT` / `SOLID` / `WEAK` / `DISMISSED`) computed from
captured evidence minus a simplified `legal_heat`, and the rookie's final stress.
No campaign progression yet — `RESTART` / `QUIT` only.

---

## 6. Slice audio (minimum)
- One MOD: `bw_tension_01` (sparse bass + radio hiss), looped.
- Core SFX subset: `radio_click`, `camera_shutter`, `evidence_found`,
  `bug_planted`, `alarm`, `suspicion_rise`, `door_open`, `rookie_panic`,
  `fail_sting`, `success_sting`.
- Dynamic intensity: at `alarm ≥ 120`, jump the MOD to its tension pattern.

---

## 7. Slice acceptance tests (the M3 gate)

The slice is **done** when all of these pass in WinUAE/FS-UAE (A500, 1 MB):

1. **Boots** to the van screen showing the warehouse map, rookie at start, MOD
   playing, status bar live.
2. **Careful win path:** a player can MOVE the rookie via cover to the office,
   PLANT BUG, line up and PHOTO the suspect, SEARCH nothing risky, RETREAT to
   `X`, and get **SUCCESS / SOLID or AIRTIGHT**.
3. **Reckless fail path:** walking the rookie straight through a cone trips
   suspicion → search → alarm → corrupt timer; staying triggers corrupt cops,
   evidence spoils, and the run ends **FAIL** with legible log lines.
4. **Rookie believability:** issuing a suicidal MOVE makes him refuse/auto-hide;
   pushing him near danger raises stress to a visible PANIC WARNING.
5. **Civilian pressure:** alarming/harming the dock worker downgrades a win to
   **PARTIAL / WEAK** at debrief.
6. **Performance:** stable 50 Hz display / 25 Hz logic; no chip-RAM overflow at
   load; no audio dropouts during alarm SFX.
7. **Determinism:** same seed + same recorded input → identical outcome (proves
   the RNG/timestep harness).

When 1–7 hold and the loop is *fun to replay*, M3 is signed off and content
build-out (M6) begins on the frozen engine.

---

## 8. Mapping slice → source files

| Slice feature | Owning file(s) |
|---------------|----------------|
| Van screen / monitors / menu | `ui_van.c`, `renderer.c` |
| Map render / fog / scroll | `tilemap.c`, `renderer.c` |
| Rookie order/obedience/auto-hide/panic | `ai_rookie.c`, `commands.c` |
| Guard patrol/vision/search/alarm | `ai_guard.c`, `actors.c` |
| Bug/photo/ledger capture, chain flag | `evidence.c` |
| Objectives/events/win-lose/debrief | `mission.c` |
| Joystick+keyboard intents | `input.c` |
| MOD + SFX | `audio.c` |
| Loop / state machine | `main.c` |

Every one of these files exists in the `src/` skeleton with the relevant slice
functions declared and tagged `/* STUB M3: ... */` where a body is still owed.

---

*Next: the source skeleton (`src/`, `include/`) realises these APIs; then
`04_ASSETS.md` and `05_MISSION_M01_CERMAK.md` provide the slice's content.*
