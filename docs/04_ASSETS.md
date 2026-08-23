# BLACK WIRE — Asset Specification (Phase 4)

**Document status:** Phase 4, canonical for art/audio production.
**Constraints reminder:** 16 colours in-game (one shared palette), 16×16 tiles,
small BOBs, mission-streamed assets, chip-RAM budget per TDD §5.1.  Tone: serious
1991 Amiga noir — Chicago industrial night, dithered, hard shadows, analog UI.
No cartoon, no neon overload, no clean modern pixel art.

All colour words below are Amiga 12-bit `$0RGB` (4 bits/channel) and match the
in-engine table in [`src/renderer.c`](../src/renderer.c) (`s_palette_ingame`)
and the `PAL ` payload in [`docs/FILE_FORMATS.md`](FILE_FORMATS.md) exactly.

---

## 1. Palette — in-game (16 colours)

A cold, desaturated base with two phosphor ramps (CRT green, amber) and a hot
alarm red, so the UI reads as analog hardware and danger pops without extra
bitplanes.

| Idx | $0RGB | Name | Use |
|----:|:-----:|------|-----|
| 0 | `$000` | Void black | background, fog-unseen, hard shadow cores |
| 1 | `$111` | Near-black | shadow body, outlines |
| 2 | `$222` | Cold dark grey | disabled UI text, deep concrete |
| 3 | `$344` | Steel blue-grey | walls in shadow, metal |
| 4 | `$566` | Concrete | floors, default tile mid-tone |
| 5 | `$788` | Pale concrete | tile highlights, normal UI text |
| 6 | `$120` | Deep green | crates, industrial trim |
| 7 | `$250` | CRT green (dim) | monitor text, map grid |
| 8 | `$481` | CRT green (bright) | live monitor highlights, rookie marker |
| 9 | `$530` | Amber (dim) | secondary monitor, paper files |
| 10 | `$a72` | Amber (bright) | warnings, suspicion mid, photo framing |
| 11 | `$700` | Alarm red (dim) | rising danger, low health |
| 12 | `$b20` | Alarm red (bright) | alarm state, fail sting, blood |
| 13 | `$320` | Warning brown | dried blood, rust, grime dither |
| 14 | `$556` | Cold light / paper | evidence docs, civilian skin in light |
| 15 | `$abc` | Hot white | monitor glare, muzzle flash, key text |

**Dithering policy:** use ordered 2×2 / 4×4 dithers between adjacent ramp
indices (e.g. 3↔4 concrete, 1↔3 shadow edges) for gradients and hard-shadow
falloff — never anti-aliased blends. Shadows are hard-edged; light is directional
(overhead sodium/industrial).

### 1.1 Palette — static screens (up to 32 colours)

Title/brief/debrief screens may run a second copper list with 5 bitplanes. The
extra 16 indices extend the noir base with: 3 deeper blues for night sky, 3 sodium
oranges for streetlight, 2 skin tones, 2 paper/manila tones, a sodium-glow rim
ramp (4), and 2 extra greys. Keep the lower 16 identical to the in-game palette
so shared chrome elements match.

---

## 2. Tile list (16×16, 4bpp, 128 bytes each)

One mission tile set ≈ 96–128 tiles (16 KB max). Reuse aggressively; rotate/flip
at blit time where the blitter allows to avoid storing mirrored copies.

> **Reference generator:** [`tools/gentiles.py`](../tools/gentiles.py) emits the
> `industrial_a` set (dithered noir wall/floor/shadow/door/crate/desk/sensor/
> exit) as an Amiga-planar `TILE` payload that `bwmission` embeds in the BWAD;
> the renderer decodes it (host) or blits it plane-by-plane (Amiga). It is the
> stand-in until hand-pixelled art replaces it.

### 2.1 Structural (industrial_a set — M01)

| Range | Tiles | Flags | Notes |
|------:|-------|-------|-------|
| 0 | Empty/void | — | unseen / out of bounds fill |
| 1–8 | Brick & block wall (N/E/S/W edges, 4 corners) | `TF_SOLID` | dithered mortar, hard shadow on S/E faces |
| 9–12 | Wall tops / pillar | `TF_SOLID` | |
| 13–20 | Concrete floor variants (clean, cracked, stained, drain) | — | tile 4-tone dither base |
| 21–24 | Floor with shadow gradient (light falloff) | `TF_SHADOW` on dark ones | hard-shadow strips under mezzanine |
| 25–28 | Doorway closed / open / frame (×2 orient) | `TF_DOOR` | open variant non-blocking |
| 29–32 | Roller shutter / loading door | `TF_SOLID`/`TF_DOOR` | dock |

### 2.2 Cover & props

| Range | Tiles | Flags | Notes |
|------:|-------|-------|-------|
| 33–40 | Crates / pallets / stacked drums | `TF_COVER` | breaks LOS, allows HIDE |
| 41–44 | Shelving / racking | `TF_COVER`/`TF_SOLID` | |
| 45–48 | Desk, filing cabinet, safe | `TF_INTERACT` | office furniture |
| 49–52 | Ledger/papers, phone, briefcase, radio | `TF_EVIDENCE`/`TF_INTERACT` | hidden-evidence anchors |
| 53–56 | Puddle, oil, debris, grating | — | cosmetic; oil = noise tile (future) |

### 2.3 Sensors, markers, FX

| Range | Tiles | Flags | Notes |
|------:|-------|-------|-------|
| 57–60 | Wall camera / motion sensor / light cone base | `TF_SENSOR` | coverage tiles |
| 61–62 | Extraction marker (stairwell / exit door) | `TF_EXIT` | |
| 63–70 | Light pool, hard shadow caps, grime overlays | — | atmosphere |
| 71–96 | Reserved / mission-specific (dock water, rail, truck) | varies | per-mission |

**Authoring:** tiles are drawn in a host paint tool, exported as a planar
blob by the asset pipeline (TDD §15.2 `TILE`). The `.map` legend
([§5](#5-map--legend-format)) maps ASCII glyphs to `(tile, flags, room)`.

---

## 3. Sprite / BOB list

Actors are **16×16 masked BOBs** unless noted. Each direction that reads
differently needs its own frame; we use **4 cardinal facings** for actors
(diagonals reuse the nearest cardinal, mirrored at blit) to keep the bank small.
Budget: ≤ 96 frames total (~18 KB image + 4.5 KB mask, TDD §5.1).

| Actor | Frames | Detail |
|-------|-------:|--------|
| Rookie | 12 | 4 facings × (stand, walk-A, crouch) ; plus 1 prone, 1 hidden, 1 down |
| Guard | 10 | 4 facings × (stand, walk) ; +1 search, +1 down |
| Suspect (Malone) | 6 | 4 facings stand + sit-at-desk + flee |
| Civilian | 6 | 4 facings + work-pose + panic |
| Corrupt cop | 8 | 4 facings × (walk) ; heavier silhouette, coat |
| Witness | 4 | 4 facings stand (reuses civilian rig) |

### 3.1 Hardware sprites (overlays, not BOBs)

8 sprites available; we use them for things that must not disturb the BOB
background-restore:

| Sprite | Use | Colours |
|--------|-----|---------|
| 0 | Map selection cursor (blinking reticle) | green ramp |
| 1 | Vision-cone hint (when a guard's cone overlaps a tile of interest) | amber, low-alpha dither |
| 2 | Camera-target reticle in MON 2 | green |
| 3 | Camera flash / muzzle FX (one-shot) | hot white |
| 4–5 | Reserved (rookie status halo, danger ping) | red/amber |
| 6–7 | Reserved (mouse pointer for van UI) | white/grey |

---

## 4. UI panel mockup (the surveillance van)

The whole screen is one analog console. Chrome is static (painted once, TDD
§13.2); only zone interiors update. ASCII mock (not to pixel scale; see TDD §4
for exact rects):

```
+======================================================================+
| 12:43  SUSPECT? [|||||...........]  STRESS [||||......]  EV  138      |  status bar (8px)
+============================================+=========================+
| .####+####.  o  .  .  .  .  .  .  .  .  .  | [ MON 2  CAMERA ]       |
| .#..........#......o....................   |   .---------------.     |
| .#..#OFFICE#......(R)...................   |   |  MALONE       |     |
| .#..# [B] #.....................o..o....   |   |  o-o   desk   |     |  camera/audio
| .#..#  S  #.............................   |   |  audio: ||||.  |     |  feed
| .#..#######.............................   |   '---------------'     |
| .#......................................   +=========================+
| MON 1  TACTICAL  (fog: ::: unseen)         | [ MON 3  ROOKIE ]       |
| .........:::::::::::::::::::::::::::::::    |  NERVE  [|||||||..]     |
| ...............X........................   |  STRESS [||||.....]     |  vitals
+============================================+  FATIG  [||........]     |
| [ MON 4  LOG ]                             |  ORDER: PLANT BUG       |
|  > Bug is live. Audio feed open.           +=========================+
|  > Guard heard something. Investigating.   | MOVE   WAIT             |
|  > Suspect is talking. Keep recording.     | HIDE   SEARCH           |
|  > Truck at the dock. More bodies inbound. | >BUG   PHOTO            |  command menu
|  > Alarm's up. Watch the exits.            | INTER  ARREST           |  (>=cursor,
|                                            | RETRT  USE              |   greyed=disabled)
+============================================+=========================+
```

Visual treatment: scanline dither over monitor interiors; bezels in `$3`/`$4`
with `$1` hard shadow on lower-right; phosphor text in green (`$7/$8`) for MON 1
& MON 4, amber (`$9/$10`) for MON 2 & MON 3; rivets and a worn metal frame; a
faint reflection highlight (`$5`) top-left of each CRT.

---

## 5. Map & legend format

`.map` files are ASCII grids (one glyph per tile) plus a legend, drawn by
designers and compiled by `tools/bwmission`. Canonical glyphs:

| Glyph | Meaning | tile / flags |
|:-----:|---------|--------------|
| `#` | wall | wall tile, `TF_SOLID` |
| `.` | floor | floor tile |
| `=` | shadow floor | floor, `TF_SHADOW` |
| `+` | door | door tile, `TF_DOOR` |
| `o` | cover (crate) | crate, `TF_COVER` |
| `E` | evidence anchor | desk/papers, `TF_EVIDENCE`+`TF_INTERACT` |
| `I` | interact only | `TF_INTERACT` |
| `C` | sensor/camera | `TF_SENSOR` |
| `X` | extraction | floor, `TF_EXIT` |
| `1`..`9` | room id paint | sets `MapCell.room`; flags from underlying terrain |

Room rectangles and special flags (`RF_OFFICE`, `RF_HAS_PHONE`) are declared in
the `.mission` file, not the grid (see [`05_MISSION_M01_CERMAK.md`](05_MISSION_M01_CERMAK.md)).

---

## 6. Font requirements

- **UI font:** fixed **8×8** monospace, 96 printable ASCII glyphs (`$20`–`$7F`).
  Heavy, slightly condensed, terminal feel; legible at 1× on a CRT. Stored as
  1 bitplane, blitted in any palette colour. ~3 KB (TDD §5.1).
- **Numerals/gauges:** the same font; gauges are blitter rectangles, not glyphs.
- **Title font:** a larger **16×16** display face for the title and act cards
  only (lives with static-screen assets, not resident in-game). Distressed,
  stencilled, "case file" feel.
- No proportional font (keeps text layout integer-simple). No lower-case in the
  title face is acceptable; the 8×8 UI font has full case.

---

## 7. MOD music requirements

ProTracker 4-channel `.mod`, 31-instrument, played by ptplayer (TDD §14). Per
module ≤ 90 KB (samples must fit chip). Tone: dark minimal bass, industrial
percussion, radio hiss/tape-noise textures, distant sirens. **Sparse** — it must
leave headroom for SFX cues and never mask gameplay sound.

> **Reference generator:** [`tools/genmod.py`](../tools/genmod.py) authors
> `bw_tension_01` — a real, structurally-valid `M.K.` module (sub-bass, kick,
> detuned pad, radio hiss) whose three patterns are the CALM / TENSE / ALARM
> song positions `audio_set_intensity()` jumps between. `bwmission` embeds it as
> the `MOD ` payload. Placeholder synthesis until a musician tracks the final
> bed. Waveform (CALM → TENSE → ALARM):
>
> ![bw_tension_01 waveform](screenshots/mod_wave.png)

| Module id | Name | Use | Notes |
|----------:|------|-----|-------|
| 0 | `bw_tension_01` | M01 & default infiltration bed | 3 patterns: CALM / TENSE / ALARM positions for dynamic intensity |
| 1 | `bw_title` | Title screen | fuller arrangement; OK to be 32-col-screen heavy |
| 2 | `bw_debrief` | Debrief / evidence board | cold, resolved, a little mournful |
| 3+ | per-act beds | later missions | reuse instruments to save chip |

**Dynamic intensity (TDD §14):** each gameplay bed contains CALM/TENSE/ALARM
song positions; `audio_set_intensity()` jumps between them at suspicion/alarm
thresholds. Sample set is shared across beds to conserve chip RAM.

Instrument palette: sub-bass (sine/triangle, short), filtered noise hat, metal
hit (sampled clang), low tom, a single detuned pad, a radio-static loop, and a
distant-siren one-shot. ≈ 8–12 small samples, ~3–6 KB each.

---

## 8. SFX list

Short 8-bit signed PCM, ≤ 8 KHz, ≤ 2 KB each (the gunshot and murmur are the
allowed exceptions, ~4 KB — Director's Cut doc 10 §5/§6), one shared per-mission
bank in chip RAM (TDD §14). **Order and ids must match `SfxId` in
[`include/audio.h`](../include/audio.h).**

> **Reference generator:** [`tools/gensfx.py`](../tools/gensfx.py) synthesizes
> all effects into an `SFX ` payload (count + `{offset,len,rate}` table + PCM)
> that `bwmission` embeds; `audio.c` plays them through ptplayer's `mt_playfx`.
> Placeholder synthesis until final samples are recorded.

| Id | Enum | Sound | Character |
|---:|------|-------|-----------|
| 0 | `SFX_RADIO_CLICK` | radio key-up click | dry, short; precedes orders |
| 1 | `SFX_CAMERA_SHUTTER` | camera shutter | mechanical clack + film advance |
| 2 | `SFX_EVIDENCE_FOUND` | evidence secured | soft confirm tone, analog |
| 3 | `SFX_BUG_PLANTED` | bug live | tiny electronic chirp + tape start |
| 4 | `SFX_ALARM` | alarm trips | harsh buzzer, not a klaxon loop |
| 5 | `SFX_SUSPICION_RISE` | suspicion rising | low rising tick/sting |
| 6 | `SFX_DOOR_OPEN` | door / shutter | heavy metal hinge |
| 7 | `SFX_TAPE_REWIND` | tape rewind | reel whirr (evidence review) |
| 8 | `SFX_ROOKIE_PANIC` | rookie panic | sharp breath / heartbeat thud |
| 9 | `SFX_FAIL_STING` | mission fail | descending minor hit, tape stop |
| 10 | `SFX_SUCCESS_STING` | mission success | restrained resolved chord |
| 11 | `SFX_UI_MOVE` | menu cursor step | tiny square blip |
| 12 | `SFX_UI_SELECT` | menu confirm | two-note up |
| 13 | `SFX_UI_BACK` | menu cancel | two-note down |
| 14 | `SFX_FOOTSTEP` | a step on a tile | soft thud, low |
| 15 | `SFX_SPOTTED` | caught in the open | sharp stab |
| 16 | `SFX_HEARTBEAT` | stress bleeding in | low lub-dub |
| 17 | `SFX_OBJECTIVE` | an objective falls | rising three-note motif |
| 18 | `SFX_GUNSHOT` | a gunshot (doc 10 #19) | full-scale crack + long city-echo tail; the one frightening sound |
| 19 | `SFX_SHOUT` | guard's warning (doc 10 #20) | pitched-down grunt, pre-gunfire cue |
| 20 | `SFX_LOCKPICK` | working a locked door (#16) | dry scrapes, no click |
| 21 | `SFX_WEDGE` | a door wedged shut (#17) | dull wooden knock |
| 22 | `SFX_MURMUR` | the wire's voice bed (#5) | muffled talk-through-a-wall |

Priority (doc 10 §6): CRITICAL cues (`SFX_GUNSHOT`, `SFX_ALARM`) always play and
may steal a music channel; stings (2,3,8,9,10,15) may briefly steal; ambient
ticks (0,5,6,7,20,21) play only on `SFX_CHANNEL`.  The gunshot and the tape-out
flap are the only sounds allowed above −3 dB — the two that mean *you can't take
it back*.  Every warning has an audio **and** a visual tell.

---

## 9. Title screen art direction

A single 320×256 static image (up to 32 colours, 5 bitplanes). The pitch frame
for the whole game's tone:

- **Subject:** the unmarked surveillance van, rear doors ajar, parked under a
  failing sodium streetlight on a wet Chicago industrial street at night. Inside,
  the glow of CRT monitors spills onto the operator's hands and a wall of paper
  files / an evidence board with photos and red string.
- **Light:** one hard sodium key from upper-left (oranges `$9/$10` + the static
  palette's sodium ramp), cold blue fill from the monitors (`$3/$7/$8`), deep
  black elsewhere. Rain streaks as fine vertical dither. Reflections in wet
  asphalt.
- **Composition:** van in left two-thirds, title locked to lower-right over
  shadow. Negative space (sky, brick) carries grain/dither, not detail.
- **Title treatment:** `BLACK WIRE` in the distressed 16×16 stencil face, hot
  white (`$15`) with a `$12` red underglow on "WIRE"; subtitle `THE CICERO
  DIRECTIVE` smaller in amber. A faint "CONFIDENTIAL — CPD INTERNAL" case-file
  stamp, rotated, half-off-frame.
- **Mood words for the artist:** analog, surveilled, complicit, raining,
  fluorescent-vs-sodium, paperwork, danger you can't see yet.
- **Motion (optional, cheap):** copper colour-cycle the sodium light flicker and
  a slow scanline roll on the monitor glow — no bitplane animation needed.

Act/brief cards reuse this palette and the case-file stamp motif: manila folder,
typed mission header, a redacted line, a photo paper-clipped in.

---

*Cross-references: palette → `src/renderer.c`; SFX ids → `include/audio.h`;
glyphs → `docs/05_MISSION_M01_CERMAK.md` & `data/maps/`; formats →
`docs/FILE_FORMATS.md`.*
