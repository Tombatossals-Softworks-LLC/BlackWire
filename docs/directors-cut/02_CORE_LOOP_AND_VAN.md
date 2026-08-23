# 02 — The Redesigned Core Loop & The Van

**Document status:** Director's Cut, canonical gameplay redesign.
**Supersedes:** TDD §2 (loop) and §4 (screen layout) *conceptually*; the
engine architecture underneath (fixed timestep, 25 Hz logic, dirty-region
renderer, BWAD streaming) is unchanged.

---

## 1. The diagnosis, one more time

The current loop has one attention stream: pick order → watch rookie → react.
When the rookie waits (correct stealth play), the player idles. Evidence
arrives as a fait accompli. The van is a periscope.

The fix: **give the player a second job that competes for the same attention.**

## 2. The two streams

### Stream A — THE FLOOR (exists today, kept)
SPARROW inside the building: orders, patrols, cones, cover, suspicion, the
corrupt-police clock. All current systems preserved.

### Stream B — THE WIRE (new)
Every planted bug, body wire, and tapped phone line is a **channel**. The van
has a **channel bank** (up to 4 channels per mission) and **one pair of ears**:
exactly one channel is *monitored* (audible, transcript typing) at a time.
Paula enforces the fiction — you literally hear only the selected channel.

On the monitored channel, conversations happen **on a schedule the player
doesn't fully know** (mission-scripted with windows, so replays vary within
bounds). Speech appears as a **typed transcript** with a **signal quality**
value. Quality burns down words: at full quality every word prints; as quality
drops, words print as redaction blocks:

```
CH-2 ▌ REC ● 04:12  Q:▓▓▓░░
MALEC: the ██████ moves tuesday. brief the ██████████
VOICE2: not on the phone. tell VALE the ward stays ██████
```

Redacted blocks are not lost forever — they are what the **Wire Bench**
(doc 06) recovers after the mission. But *nothing is recoverable that was
never recorded.*

### The tape economy (the signature pressure)

- The van carries **N minutes of tape per mission** (M01: 6:00 of tape against
  a 15:00 clock; later ops get less tape and more channels).
- **REC is a toggle.** Tape only burns while recording. Only recorded speech
  becomes evidence; monitored-but-unrecorded speech is *intelligence* (it
  prints dim in the log, usable as hints, worthless in court).
- Swapping reels takes 20 real seconds during which **nothing records**.
- **The pressure sentence:** *record everything and you run dry before the
  meeting; record nothing and you have a beautiful empty case.*

This one mechanic converts every quiet stealth minute into a live decision:
Is this the conversation? Is the good stuff on channel 2? Do I burn tape on
small talk in case the price gets named? It needs zero new actors, zero new
AI, and about 2 KB of state.

### Stream interleaving (why there's pressure every ~30 seconds)

The mission scripts deliberately braid the streams: conversations start when
SPARROW is mid-crossing; guards drift toward SPARROW while the price is being
named on CH-2; the truck arrives during the reel swap. The scheduler's rule of
thumb — **never let both streams be calm for more than 20 seconds after the
first bug is live** — is a mission-design contract, checked at authoring time
(the compiler warns on dead air > 30 s in the scripted timeline).

## 3. The van as a piece on the board: VAN HEAT

The van is parked somewhere real on the mission's street edge. A new meter,
**VAN HEAT**, rises from: lookouts walking the block (scripted patrols outside
the building), SPARROW radio traffic volume (each order is a transmission),
and staying parked through scripted "sweep" beats. At threshold, a lookout
**makes the van**: suspicion inside jumps, and the player gets one hard
choice — **HOLD** (heat keeps rising, coverage intact) or **RELOCATE**
(45 seconds of *total blackout*: no camera, no wire, no orders; SPARROW is
alone with his last instruction and his instincts).

Relocation blackout is the scariest moment in the game and it costs the engine
almost nothing: freeze inputs, black the monitors to static, let the sim run.

## 4. The redesigned loop (full cycle)

```
CASE BOARD (between missions)
   review counts, assign Bench-recovered evidence, read the city react
      ↓
BRIEFING  — dossier, objectives, tape allowance, channel plan, gear
      ↓
LIVE OPERATION (the braid)
   FLOOR: infiltrate, plant, photograph, extract   [right hand]
   WIRE:  select channels, ration tape, record     [left hand]
   VAN:   heat, hold-or-relocate, the clock        [both]
      ↓  (extraction or collapse)
THE WIRE BENCH — clean, splice, certify the night's tape   [minigame]
      ↓
DEBRIEF — chain of custody, counts updated, verdict trajectory,
          SPARROW's growth and trust, consequence flags set
      ↓  back to CASE BOARD
```

Session shape: 12–18 minutes of op + 3–5 minutes of Bench + 2 minutes of
board. One evening = one operation. Twelve evenings = the case. That is a
1991 premium box's worth of game.

## 5. The van UI — full specification

PAL 320×256, 4 bitplanes, 16 colours. The chrome philosophy is unchanged
(painted once, zones dirty-redrawn). Layout revision **V2** — the wire panel
replaces the old passive camera zone's lower half; the log narrows.

```
 x:0                                  191 192            319
   +------------------------------------+------------------+ y:0
   | STATUS: CLOCK 11:42  TAPE ▓▓▓░ 3:12 | HEAT ▓▓░░  SUSP ▓ | y:7
   +------------------------------------+------------------+ y:8
   |                                    | MON-2  CAMERA    |
   |  MON-1  TACTICAL MAP               |  feed / photo    |
   |  192 x 160  (12 x 10 tiles)        |  128 x 56        | y:63
   |  fog, cones, BOBs, crosshair       +------------------+ y:64
   |                                    | MON-3  THE WIRE  |
   |                                    |  CH1 CH2 CH3 CH4 |
   |                                    |  Q:▓▓▓░ REC ●    |
   |                                    |  transcript 3 ln | y:127
   |                                    +------------------+ y:128
   |                                    | MON-4  SPARROW   |
   |                                    |  portrait 32x32  |
   |                                    |  NERVE ▓▓▓░ TRUST| y:167
   +------------------------------------+------------------+ y:168
   |  MON-5  LOG / RADIO TICKER         | COMMAND MENU     |
   |  192 x 88, 24 col x 11 rows        | MOVE  WAIT  HIDE |
   |                                    | SRCH  BUG   PHOTO|
   |                                    | TAP   MARK  RETRT|
   |                                    | HOLD/RELOC  ITEM |
   +------------------------------------+------------------+ y:255
```

| Zone | Rect | Contents |
|------|------|----------|
| Status bar | 0,0,320,8 | mission clock · **tape remaining** (the number that matters) · van heat · global suspicion |
| MON-1 map | 0,8,192,160 | unchanged from current build (viewport, fog, cones, crosshair, radar inset) |
| MON-2 camera | 192,8,128,56 | camera/photo feed, static-with-suspicion (kept, shorter) |
| MON-3 **wire** | 192,64,128,64 | channel tabs, signal quality bar, REC lamp, tape counter, 3-line live transcript |
| MON-4 SPARROW | 192,128,128,40 | portrait (kept — the emotional gauge), NERVE and TRUST bars, current order |
| MON-5 log | 0,168,192,88 | radio ticker + event log (kept) |
| Command menu | 192,168,128,88 | verbs, context-lit (kept, two new verbs) |

**New verbs:** `TAP` (splice a phone line at a junction tile — a third capture
type), `MARK` (flag the current transcript moment as priority for the Bench —
free, but only while recording). `HOLD/RELOC` appears only when the van is made.

### 5.1 Controls — the two-hands doctrine

Right hand (joystick, port 2): floor. Left hand (keyboard): wire. Fully
playable on joystick alone (the menu exposes everything), but the box and the
manual teach two hands, because feeling like a wire-room operator *is* the
game feel.

| Input | Action |
|-------|--------|
| Joystick 8-way | map cursor / (ACTION mode: drive SPARROW) |
| Fire | confirm order / context action |
| Fire hold + dir | quick MOVE |
| `1 2 3 4` | select wire channel |
| `SPACE` | **REC toggle** (the most important key in the game) |
| `M` | MARK moment |
| `TAB` | cycle monitor focus |
| `F1` | surveillance hold (pause-with-monitors, kept) |
| `O` | order menu focus · `H` hide · `W` wait · `S` search · `B` bug · `P` photo · `T` tap · `R` retreat |
| `ESC` | cancel / back |
| Mouse (optional) | click tiles, menu, channel tabs — additive only |

(Hotkey collision with the old map: `R` moves from RETREAT-mnemonic conflict
by making RETREAT `R` and removing old `U`se → `I`tem. Final table lives here,
not in the TDD.)

### 5.2 Presentation rules (the van must feel like equipment)

Kept from current build: phosphor CRT scanlines, static climbing with
suspicion, typed ticker, heartbeat bleed, sweep radar, copper status-bar pulse
on alarm. Added:

- **VU needle** on MON-3 driven by the murmur sample envelope (a 8-px bar,
  table lookup, no DSP).
- **REC lamp** — index-15 white dot that blinks 1 Hz while recording; the eye
  learns to check it obsessively. Tape counter digits flip like a mechanical
  counter (3-frame roll).
- **Reel-swap animation:** MON-3 goes to two rotating reel circles for the
  20-second swap. Cheap, agonizing.
- **Relocation blackout:** all right-column monitors to LFSR static; MON-1 to
  the radar ghost only; engine audio = idle van engine loop + SPARROW's
  breathing. The most atmosphere per byte in the whole game.
- Palette within zones via copper (kept): map cool greys, MON-3 amber
  phosphor, MON-2 green phosphor.

## 6. What this does to the four old complaints

| Complaint | Resolution |
|-----------|------------|
| "Menu simulator" | The wire is played on dedicated keys in real time, not menus; the menu is only the floor verbs. |
| "Passive van" | Tape, channels, REC, MARK, heat, relocate — the van has more live inputs than the floor. |
| "Evidence is boring" | You *make* the evidence with your hands, under-informed, against tape you can't get back. |
| "No pressure cadence" | Braided scheduling contract: no double-calm > 20 s after first bug. |

## 7. Cost accounting (A500 honesty)

| Addition | CPU | Chip RAM | Slow RAM | Risk |
|----------|-----|----------|----------|------|
| Channel bank + tape state | trivial | — | <1 KB | none |
| Transcript typing | ~text draw, already byte-wise | — | 4–8 KB text/mission | none |
| Murmur audio (4 loop variants) | Paula DMA | ~28 KB | — | low |
| VU/REC/reel widgets | small blits on change | ~2 KB art | — | none |
| Van heat + relocate | trivial | — | <256 B | none |
| Wire Bench screen | separate state, no sim | ~12 KB art | ~6 KB | low (doc 06) |

Everything fits inside the TDD's existing ~220 KB chip headroom with >150 KB
to spare. No new hot paths at 25 Hz.
