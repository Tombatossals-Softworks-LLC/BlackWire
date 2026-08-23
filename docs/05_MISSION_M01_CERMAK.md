# BLACK WIRE — Mission M01: "Warehouse on Cermak" (Phase 5)

**Document status:** Phase 5, canonical for the first mission.
**Sources of truth:** map → [`data/maps/cermak_warehouse_01.map`](../data/maps/cermak_warehouse_01.map)
(machine-validated 32×24, all key tiles reachable); mission script →
[`data/missions/m01_cermak.mission`](../data/missions/m01_cermak.mission).
This document is the human-readable design behind those files.

> **Brief (in-fiction).** Cermak Road, after midnight. A front company moves
> cash for a network that reaches into the department. Tonight a bagman named
> **Malone** meets a courier in the back office. Get your rookie in, put a wire
> on that office, photograph the meet, and — if he can do it without being made
> — lift the cash ledger. Then get him out. We don't get a second night.

---

## 1. Objectives & outcomes

| Objective | Type | Target | Required? |
|-----------|------|--------|:--------:|
| Plant the wire in the back office | `PLANT_BUG` | `room_office` | ✅ |
| Photograph the Malone meeting | `PHOTO` | `suspect_malone` | ✅ |
| Extract the rookie | `EXTRACT` | exit tile `X` | ✅ |
| Lift the cash ledger | `COLLECT` | `cash_ledger` | optional |

**Fail conditions:** rookie killed · corrupt police arrive and finish the job
(`global_alarm_timer_expired`) · the key ledger is destroyed
(`key_evidence_destroyed`) · the 15:00 clock runs out before extraction.

**Outcome tiers** (evaluated per TDD §11.3):
- **SUCCESS (clean):** all required objectives, rookie out, `civ_harm == 0`,
  `legal_heat < 100`, alarm never forced corrupt response. → verdict **SOLID**
  or **AIRTIGHT** if the ledger was also lifted with chain intact.
- **PARTIAL:** required objectives + extraction, but the case is messy (alarm
  tripped, a civilian frightened, a capture made while watched). → **WEAK**.
- **FAIL:** any fail condition. Rookie down or ledger torched ends the night.

---

## 2. Map layout (32×24, validated)

```
   0         1         2         3
   0123456789012345678901234567890 1
 0 ################################
 1 #......#............#..........#     west storage | main floor | OFFICE
 2 #......#..oo........#..........#     oo = crate cover
 3 #===...#............#..........#     === = low-light infiltration strip
 4 #===...+............+..........#     + doors (west->main, main->office)
 5 #===...#.......oo...#.C.....E..#     C = office camera, E = cash ledger
 6 #===...#............#..........#
 7 #===...#............#..........#
 8 #===...#............#####+######     office sealed off; + door to east aisle
 9 #===...#............#..........#
10 #......#....oo......#..........#
11 #......#............#..........#
12 #......+............+..........#     + doors (west->main, main->east aisle)
13 #......#............#.......o..#
14 #......#............#..........#
15 #......#######+##########+######     dock wall; doors at col14 and col25
16 #......#.......................#
17 #......#.......................#     LOADING DOCK (truck arrives 05:00)
18 #......#................E......#     E = weapon crate (optional, risky)
19 #......#.......................#
20 #......#.......................#
21 #......#......X................#     X = extraction stairwell
22 #......#.......................#
23 ################################
```

Glyphs: `#` wall · `.` floor · `=` shadow (reduces detection) · `+` door ·
`o` crate cover (breaks LOS, allows HIDE) · `E` evidence anchor · `C` sensor ·
`X` extraction.

### 2.1 Rooms

| Room id | Name | Rect (x y w h) | Flags |
|:------:|------|----------------|-------|
| 0 | `room_west_storage` | 1 1 6 22 | LIT — the quiet way in (shadow strip) |
| 1 | `room_main_floor` | 8 1 12 14 | LIT — open, patrolled, crate cover |
| 2 | `room_office` | 21 1 10 7 | LIT, **OFFICE**, **HAS_PHONE** — the prize |
| 3 | `room_east_aisle` | 21 9 10 6 | LIT — back route from office to dock |
| 4 | `room_dock` | 8 16 23 7 | LIT — truck, civilian, optional weapon |

### 2.2 The intended route (par 07:00)

`west shadow → main floor (crate to crate) → office (bug + photo) → east aisle →
dock → X`. The west shadow strip lets a patient player slip past `guard_01`'s
main-floor loop; the office camera (`C`) and `guard_02`'s office loop are the
real obstacle. The east aisle is the clean way out so the player isn't forced
to backtrack across the main floor after the meeting — but the dock has its own
pressure (truck, civilian) so the exit is still a beat.

---

## 3. Actor placements

| Actor | Type | Start | Role |
|-------|------|-------|------|
| `rookie_agent` | ROOKIE | (2,18) facing N | the player's agent; enters via the west hatch |
| `guard_01` | GUARD | route `patrol_main` | walks the main-floor loop; the main detection threat |
| `guard_02` | GUARD | route `patrol_office` | walks the office perimeter; guards the meeting |
| `suspect_malone` | SUSPECT | (27,3) IDLE | the bug/photo subject; flees to burn the ledger if alarmed |
| `civilian_dock` | CIVILIAN | route `patrol_dock` | innocent dock worker; harming/scaring him weakens the case |

### 3.1 Patrol routes (compiler-verified walkable)

| Route | Mode | Waypoints |
|-------|------|-----------|
| `patrol_main` | loop | (9,2) → (18,2) → (18,13) → (9,13) |
| `patrol_office` | loop | (22,2) → (29,2) → (29,6) → (22,6) |
| `patrol_dock` | ping-pong | (10,18) ↔ (28,18) |

`guard_02`'s office loop crosses the camera tile and circles the desk, so the
player must time the bug/photo for the gap when the guard is on the far side
(cols 29) and Malone is seated (he is, until alarmed).

---

## 4. Evidence items

| Id | Type | Where | legal / reliab / risk | Tags | Notes |
|----|------|-------|:--------------------:|------|-------|
| `cash_ledger` | CASH_LEDGER | office (28,5) | 200 / 180 / 120 | KEY, FINANCIAL, CORRUPTION | optional but the spine of the case; Malone burns it if alarmed |
| `meeting_photo` | PHOTO | office | 160 / 200 / 90 | CORRUPTION | created when the player takes the shot with LOS to Malone |
| `audio_evidence_01` | BUG_RECORDING | office | 170 / 170 / 60 | CORRUPTION | **locked** until the bug is planted, then records the meet |
| `weapon_crate` | WEAPON | dock (24,18) | 120 / 150 / 140 | VIOLENT | optional, high-risk; tempts the player deeper into the dock |

**Chain of custody:** a capture made while any hunter can see the rookie is
flagged `chain_valid = 0` and raises `legal_heat`. The ledger lifted clean is
worth ~141 score; lifted while watched it still logs but won't count toward the
verdict and taints the case. The bug recording only materialises if the wire is
live *and* Malone is still talking (i.e. not yet alarmed) — rush the room and
you get the photo but lose the audio.

---

## 5. Events & scripting

| Trigger | Action |
|---------|--------|
| `at 300s` | radio: *"Truck at the dock. More bodies inbound."* (raises dock pressure) |
| `alarm > 60` | radio: *"They made something. Watch the exits."* |
| `alarm > 60` | arm `corrupt_police_arrive` after 90 s (the grace clock) |
| objective `PLANT_BUG` done | unlock `audio_evidence_01`; radio: *"Bug's live. Keep him talking."* |

The corrupt-police clock is the signature pressure (TDD §10.4): once the alarm
crosses threshold you have 90 seconds before a `CORRUPT_COP` enters at the exit
and starts both hunting the rookie *and erasing evidence on the way*. Calm the
building back down (break contact, reach cover) and the clock stands down.

---

## 6. Win / loss conditions (summary)

```
SUCCESS (clean)  : bug + photo + extract done, rookie alive,
                   civ_harm == 0, legal_heat < 100, no corrupt response.
SUCCESS+         : as above AND cash_ledger lifted chain-valid -> AIRTIGHT.
PARTIAL          : required objectives + extract, but alarm tripped / civilian
                   scared / a capture made while watched -> WEAK verdict.
FAIL             : rookie_dead | key_evidence_destroyed |
                   corrupt police finish the job | clock expired.
```

---

## 7. Dialogue / radio lines

Authored in the mission's `DIALOGUE` block; surfaced in MON 4 and timed to
beats. Tone: terse, professional, frightened underneath.

| Cue | Line |
|-----|------|
| Mission start | "Comms check. Rookie, you read me?" |
| Approaching office | "Two of them inside. One's Malone. Camera over the door." |
| Bug planted | "Bug's live. I can hear them breathing." |
| Photo taken | "Got the shot. Faces and all." |
| Suspicion rising | "Somebody's getting twitchy out there." |
| Guard searching | "He heard me. He's looking. Don't move me, don't move me." |
| Near miss (auto-hide) | "That was close. Too close." |
| Alarm tripped | "They made something. Watch the exits." |
| Corrupt police inbound | "Those aren't backup. Pull out. NOW." |
| Rookie panic | "I can't-- I can't do this!" |
| Ledger taken | "I've got the book. Cash, names, dates. This is it." |
| Win (clean) | "Clean exfil. The case holds." |
| Win (messy) | "He's out. But a defense lawyer eats this for breakfast." |
| Fail (rookie down) | "Agent down. We're done here." |
| Fail (ledger torched) | "They torched the ledger. We've got nothing." |

---

## 8. Difficulty tuning

A teaching mission that is still losable. It introduces, in order: shadow
movement, crate cover, cone-of-vision timing, the office camera, the bug/photo
window, the corrupt-police clock, and the legal cost of being seen.

| Knob | Value | Intent |
|------|------:|--------|
| Time limit | 900 s | generous; the clock is rarely the killer here |
| Par time (clean) | ~420 s | a careful run has slack to wait out patrols |
| Rookie stats | nerve 140 / obed 170 / instinct 150 / stealth 130 / search 140 / street 120 / trust 160 | competent but green; panics if pushed |
| `suspicion_to_search` | 96 | a glimpse won't alarm; lingering in a cone will |
| `alarm_on_sighting` | 80 | one clean sighting ≈ half the alarm bar |
| `corrupt_delay` | 90 s | enough to recover from one mistake, not two |
| `legal_heat_dismiss` | 100 | being watched twice typically costs the clean win |
| `civ_harm_threshold` | 0 | the dock worker is a trap for trigger-happy players |
| Guard vision | range 5, WIDE | readable cones; shadow halves them |
| Suspect vision | range 4, NARROW | Malone is easy to flank for the photo |

### 8.1 Designer notes / failure stories the mission should produce

- **The greedy run:** player goes for the weapon crate in the dock first, trips
  the dock-area sightlines after the 05:00 truck, alarm climbs, corrupt clock
  starts, Malone bolts and burns the ledger → **FAIL (key evidence)**. Lesson:
  evidence priority and the cost of greed.
- **The rushed photo:** player shoots the meeting while `guard_02` is on the near
  side → capture is `chain_valid = 0`, `legal_heat` jumps → clean win downgraded
  to **WEAK**. Lesson: patience and chain of custody.
- **The push too far:** repeatedly ordering the rookie through cones spikes
  stress to panic; he bolts into the open → likely **FAIL**. Lesson: the rookie
  is a person; manage his nerve.
- **The model run:** shadow in, wait out `guard_01`, bug + photo in the office
  gap, lift the ledger clean, slip out the east aisle to the dock and `X` before
  the truck crowd thickens → **AIRTIGHT**. This is the fantasy the mission sells.

---

## 9. Engine mapping

The in-code placeholder mission (`src/mission.c`, `build_m01_*`) is a compact
24×20 stand-in that exercises the same systems while the BWAD loader and
`tools/bwmission` are built (milestone M2). At M2 the loader streams this
mission's compiled `BWAD` (from the `.map` + `.mission` above) and the
placeholder is deleted — the design in this document is the target the data
realises, unchanged.

---

*Cross-references: systems → `docs/01_TECHNICAL_DESIGN.md` §§9–11; slice scope →
`docs/03_VERTICAL_SLICE.md`; assets → `docs/04_ASSETS.md`; on-disk format →
`docs/FILE_FORMATS.md`.*
