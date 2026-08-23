# BLACK WIRE — On-disk File Formats

**Document status:** canonical for the asset pipeline and the engine loader.
**Endianness:** big-endian (68000 native) for all multi-byte values.
**Alignment:** records are sized so they load cast-friendly on the 68000
(16-bit fields land on even offsets); the variable-width header is parsed
field-by-field, not cast.

This document is the byte-level companion to TDD §15. The host tool
`tools/bwmission` produces these; `src/mission.c` (M2) consumes them.

---

## 1. BWAD container

One mission compiles to one `BWAD` file: a tiny directory followed by the
payload blobs, so the loader does one read per logical asset and streams each to
the correct pool (chip vs. slow RAM) by tag.

### 1.1 Header

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 4 | `magic` | ASCII `'BWAD'` |
| 4 | 2 | `version` | currently `0x0001` |
| 6 | 2 | `count` | number of directory entries |
| 8 | … | `entries[count]` | see below |

### 1.2 Directory entry (16 bytes each)

| Offset | Size | Field | Notes |
|-------:|-----:|-------|-------|
| 0 | 4 | `tag` | 4-char id (table below) |
| 4 | 4 | `offset` | byte offset of the payload from file start |
| 8 | 4 | `length` | payload length in bytes |
| 12 | 1 | `flags` | bit0 = RLE-compressed payload |
| 13 | 3 | `pad` | zero |

### 1.3 Tags & destination pool

| Tag | Payload | Pool |
|-----|---------|------|
| `'HDR '` | mission header (§2) | slow |
| `'MAP '` | tile map cells (§3) | slow (unpacked) |
| `'TILE'` | planar tile graphics (§4) | **chip** |
| `'PAL '` | colour table (§5) | slow → copper |
| `'ACTR'` | actor placements (§6) | slow |
| `'ROUT'` | patrol routes (§7) | slow |
| `'EVID'` | evidence records (§8) | slow |
| `'OBJV'` | objectives (§9) | slow |
| `'EVNT'` | mission events (§10) | slow |
| `'ROOM'` | room table (§11) | slow |
| `'DLG '` | radio/dialogue strings (§12) | slow |
| `'WIRE'` | wire console: channels + script + tape (§13) | slow |
| `'DOOR'` | locked/wedged door table (§13c) | slow |
| `'MOD '` | ProTracker module | **chip** |
| `'SFX '` | sample bank (§14) | **chip** |

Directory entries are emitted in load order; the loader may, however, index by
tag. Chip-pool payloads are sized against the budget in TDD §5.1; `bwmission`
fails the build if a mission's chip total would overflow.

---

## 2. `HDR ` — mission header

Parsed field-by-field (not cast) so the on-disk layout is fixed regardless of
host struct padding. Mirrors `MissionHeader` in `include/blackwire.h`.

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 16 | `id` (NUL-padded ASCII) |
| 16 | 24 | `title` (NUL-padded ASCII) |
| 40 | 16 | `map_name` (NUL-padded ASCII) |
| 56 | 2 | `time_limit` (seconds) |
| 58 | 2 | `rng_seed` |
| 60 | 1 | `tileset_id` |
| 61 | 1 | `mod_id` |
| 62 | 1 | `actor_count` |
| 63 | 1 | `objective_count` |
| 64 | 1 | `event_count` |
| 65 | 1 | `evidence_count` |
| 66 | 1 | `route_count` |
| 67 | 1 | `room_count` |
| 68 | 2 | `warrant_secs` — legality window (0 = none; doc 05 M06) |
| 70 | 2 | `reserved` (zero) |
| | **72** | total |

`warrant_secs` arms a **legality window** (`src/mission.c`): for its first N
seconds every seizure is lawful; after it lapses, a capture is a burglary — the
evidence still lands and is still usable, but its chain is void and legal heat
spikes.  An evidence record tagged `ETAG_UNWARRANTED` (`tags … UNWARRANTED`,
bit `0x80`) is *never* on the warrant — seizing it is illegal even inside the
window (fruit of the poisoned tree).  Missions with `warrant_secs == 0` are
always lawful (all of M01–M05).

---

## 3. `MAP ` — tile map

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `w` (tiles, ≤ 64) |
| 1 | 1 | `h` (tiles, ≤ 64) |
| 2 | `w*h*4` | `MapCell[]` row-major |

`MapCell` (4 bytes, matches `include/blackwire.h`):

| Offset | Size | Field | Meaning |
|-------:|-----:|-------|---------|
| 0 | 1 | `tile` | tile-set index 0..127 |
| 1 | 1 | `flags` | `TF_*` bitmask |
| 2 | 1 | `room` | room id, `255` exterior |
| 3 | 1 | `fog` | initial fog (normally 0) |

`TF_SENSOR` (glyph `C`) is a fixed **camera** (doc 05, M08): each tick, if the
agent is operating in the open — a photo, a plant, a search, or panicking, not
just walking — within a camera's range and line of sight, it is an **incident**
(`src/camera.c`): the alarm jumps, legal heat spikes, and `GF_TRACE_LEFT`
latches, failing a silent-op / no-trace objective.  A waiter simply walking the
corridor trips nothing.

If the directory entry's `flags` bit0 is set, the payload after the 2-byte
`w,h` is **RLE**: a stream of `{count:1, MapCell:4}` runs (`count` 1..255). The
loader unpacks into the 16 KB scratch then into the map pool (TDD §15.3). A
64×64 map is 16 KB raw, typically a few KB RLE'd.

---

## 4. `TILE` — tile graphics

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (number of 16×16 tiles) |
| 1 | 1 | `pad` |
| 2 | `count*128` | planar tile data |

Each tile is 128 bytes: **16 rows × 4 bitplanes × 2 bytes/row**,
row-interleaved (row0.plane0, row0.plane1, … row0.plane3, row1.plane0, …) to
match the renderer's interleaved screen layout — one tile draw is a single
64-line blit. Index 0 is reserved as the void/unseen tile.

---

## 5. `PAL ` — palette

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (16 in-game, ≤ 32 static) |
| 1 | 1 | `pad` |
| 2 | `count*2` | colour words `$0RGB` (4 bits/channel) |

Values match `docs/04_ASSETS.md` §1 and `s_palette_ingame` in `src/renderer.c`.

---

## 6. `ACTR` — actor placements

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` |
| 1 | 1 | `pad` |
| 2 | `count*64` | `Actor[]` |

`Actor` is the 64-byte record from `include/blackwire.h`, cast-friendly. Only
the placement-relevant fields need be populated by the compiler (`type, state,
dir, tx, ty, room, route, vision_*, hearing, speed, script_flags, inv_flags,
hp`); the engine initialises the rest. `reserved[36]` keeps the record stable
across versions.

`inv_flags` carries the **escort** marker (bit `ESCF_ESCORTEE`, authored
`escort`): that actor is the informant to rescue (doc 05, M07) — held captive
until the agent reaches him, then a follower a step behind (`src/escort.c`); on
the exit his `EXTRACT` completes, and a hunter reaching him once he is loose
kills him (`FAIL_ESCORT_LOST`).

---

## 7. `ROUT` — patrol routes

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` |
| 1 | 1 | `pad` |
| 2 | `count*36` | `PatrolRoute[]` |

`PatrolRoute` (36 bytes): `id:1, count:1, loop:1, pad:1, pts[16]:{tx:1,ty:1}`.
`loop`: 0 ping-pong, 1 loop, 2 once-then-idle. Unused waypoints are zero.

---

## 8. `EVID` — evidence records

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` |
| 1 | 1 | `pad` |
| 2 | `count*32` | `Evidence[]` |

`Evidence` is the 32-byte record from `include/blackwire.h`. Items start
`collected = 0` (hidden). A `locked` item (e.g. a bug recording) is shipped
hidden and unlocked by an event (`ACT_UNLOCK_EVIDENCE`).

An **`EV_REEL`** item is a physical object that cannot be photographed - it must
be **carried out** (doc 05, M09): SEARCH on it hoists it (`RKF_CARRYING` - the
agent is then half-speed and cannot hide), and its `COLLECT` completes only when
he reaches the exit with it (`src/exfil.c`).

---

## 9. `OBJV` — objectives

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (≤ 8) |
| 1 | 1 | `pad` |
| 2 | `count*8` | `Objective[]` |

`Objective` (8 bytes): `type:1, param_a:1, param_b:1, flags:1, state:1, pad:3`.
The compiler resolves names (`room_office`, `suspect_malone`) to ids and writes
them into `param_a`.

---

## 10. `EVNT` — mission events

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (≤ 32) |
| 1 | 1 | `pad` |
| 2 | `count*8` | `MissionEvent[]` |

`MissionEvent` (8 bytes, `when` first so the record is naturally aligned with
no padding): `when:2, trigger:1, cond_a:1, action:1, arg_a:1, arg_b:1,
fired:1`. `when` is seconds (`TRG_AT_TIME`), an alarm threshold
(`TRG_ON_ALARM`), or an `ObjectiveType` (`TRG_ON_OBJECTIVE`).  `action` is an
`ActionType`: `RADIO_LINE` (`arg_a` = dialogue id), `CORRUPT_ARRIVE`,
`UNLOCK_EVIDENCE` (`arg_a` = evidence id), `RAISE_ALARM` (`arg_a` = amount), or
`SWEEP` (`arg_a` = room id, `arg_b` = seconds) — a bug sweep that burns any wire
channel still carrying in that room when it ends, unless the player takes it dark
(`src/wire.c`, authored as `- at Ns: sweep <room> <secs>`).

---

## 11. `ROOM` — room table

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (≤ 32) |
| 1 | 1 | `pad` |
| 2 | `count*16` | `Room[]` |

`Room` is the 16-byte record from `include/blackwire.h`
(`id, flags, x, y, w, h, sensor_cover, neighbour_count, neighbours[6],
ambient_noise, pad`). The compiler computes `neighbours` from shared doors so
the engine's `room_path_first()` BFS works without runtime analysis.

---

## 12. `DLG ` — radio / dialogue strings

Referenced by `MissionEvent.arg_a` when `action == ACT_RADIO_LINE`.

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` |
| 1 | 1 | `pad` |
| 2 | … | `count` entries, each `{len:1, chars:len}` (ASCII, no NUL) |

The loader copies these into a string pool and hands the pointer to `bw_log()`
when the event fires. Lines are clipped to 63 bytes by the compiler.

---

## 13. `WIRE` — wire console: channels, script, tape

Present only in missions with a wire console (Director's Cut docs 02/06).
Consumed by `src/wire.c` (`wire_load`).

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `chan_count` (≤ 4) |
| 1 | 1 | `line_count` (≤ 24) |
| 2 | 2 | `tape_seconds` — the reel the van carries |
| 4 | `chan_count*16` | channel records |
| … | … | `line_count` variable-length transcript lines |

Channel record (16 bytes): `id:1`, `kind:1` (0 BUG, 1 BODY, 2 TAP), `anchor:1`,
`state:1` (0 dead — armed by PLANT_BUG — or 1 live at start), `name:12` (ASCII,
NUL-padded).  The `anchor` byte is a **room id** for a BUG/TAP and an **actor
id** for a BODY wire (`src/wire.c` reads it by kind).  A **body wire** rides its
informant actor: each tick `wire.c` recomputes a relay signal from the
informant's distance to the rookie — full within `RELAY_NEAR` tiles, dead air at
`RELAY_FAR` — so the channel only carries while the player keeps SPARROW close,
and a capture made on a weak relay comes in below the redaction floor (a Bench
beat).  Authored as `- name BODY actor <actor_name> [live]`; `bwmission` checks
the actor resolves.

Transcript line (9 + `text_len` + alt bytes): `t_start:2`, `t_end:2` (mission
seconds on the air), `chan:1`, `quality:1` (below 160 renders `~redacted~`
spans as blocks), `elem:1` (evidence id this line proves, 255 = colour only),
`flags:1`, `text_len:1`, then the ASCII text; then `n_alts:1` followed by
`n_alts` decoy candidates, each `{len:1, chars:len}`.  `~` pairs in the text
delimit a redaction span, stripped at display time; the span's content is the
true word, and the decoys are the wrong-but-plausible Bench candidates
(`src/bench.c`).

Rules enforced by `bwmission --validate`: channels ≤ 4, lines ≤ 24, text ≤ 44
chars, ≤ 2 alts of ≤ 12 chars each, alts require a `~span~`, line
channel/room/evidence names resolve, `t_end > t_start`, lines end inside
`TIME_LIMIT`, every `RECORD` objective is covered by a wire line, and
`TAPE_SECONDS` is at least the total evidence-speech duration.

## 13b. The Wire Bench

The Bench (`src/bench.c`, state `GS_BENCH`) needs no new on-disk payload — it
is built at runtime from the `WIRE` lines the player got on tape that still
carry a `~redacted~` span (quality < 160).  Filter-slider targets are derived
from `rng_seed` (deterministic, RNG-free), and the certification candidates are
the span's true word plus the authored decoys above.  A wrong certification
sets `ETAG_FALSE` on the evidence and voids its chain at the debrief.

## 13c. `DOOR` — locked / wedged door table

Present only in missions that lock or pre-wedge a door (Director's Cut doc 08
§1.4).  Consumed by `src/door.c` (`door_load`).  A `TF_DOOR` tile is passable by
default; this table upgrades specific doors to blocking state.  State otherwise
lives in a small per-mission table (there is no spare `MapCell` flag bit), so the
map art stays plain terrain.

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (≤ 16) |
| 1 | 1 | `pad` (zero) |
| 2 | `count*3` | door records |

Door record (3 bytes): `tx:1`, `ty:1`, `state:1` (0 open — a no-op — , 1 locked,
2 wedged).  A locked door blocks movement (`tile_is_solid` consults `door_blocks`)
until the agent picks it (SEARCH while adjacent: pick time scales with his
`search` stat and each rattle is a `SND_PICK` noise event).  Any open door can be
WEDGED with the DIVERT/USE item — it holds shut for ten seconds so a pursuer has
to route around, then the wedge pops.

Rules enforced by `bwmission --validate`: doors ≤ 16, each door sits on a
`TF_DOOR` (`+`) tile and inside the map bounds, and the state name is one of
`open` / `locked` / `wedged`.

---

## 14. `SFX ` — sample bank

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `count` (== `SFX_COUNT`) |
| 1 | 1 | `pad` |
| 2 | `count*8` | sample table |
| … | … | concatenated 8-bit signed PCM |

Sample-table entry (8 bytes): `offset:4` (from bank start to PCM), `length:2`
(bytes), `rate:2` (playback period / sample rate hint). Order matches `SfxId`
in `include/audio.h`. PCM is signed 8-bit, even-length (Paula requirement).
Each PCM sample begins with a zero word so ptplayer's one-shot replay idles
silently after playback instead of looping the first word (the "beep").

**Shared, not embedded.** Payloads identical for every mission live at the disk
root and load **once**, never inside a BWAD: the SFX bank (`sfx.bank`, 33 KB),
the actor sprite bank (`actors.bwsprites`, 17 KB), the portrait bank
(`portraits.bwport`, 11 KB), the HUD icon bank (`icons.bank`, 8x8 chunky
glyphs - clock/tape/heat/eye/folder - that lead the status strip's readouts;
`tools/genicons.py`, `render_set_icons`) and the in-mission music bed
(`bw_tension_01.mod`, bound in `frontend_assets_ensure`; a BWAD carrying its
own `MOD ` chunk still overrides).  The menu bed (`bw_menu_01.mod`) also lives
at the root and binds at boot via `frontend_audio_load`.  Both songs come from
`tools/genmod.py` (`--song tension|menu`), which can render a listenable WAV
preview of either (`--wav`). Embedding them duplicated ~53 KB into
all ten BWADs (~530 KB) — that alone filled the 880 KB disk (no room for hero
art) and made every floppy load haul 53 KB it already had. Dropping the embed
shrinks each BWAD from ~70 KB to ~17 KB (much faster loads), frees the disk for
baked backdrops, and saves chip RAM (one shared copy, not ten). `sfx.bank`
binds via the frontend; `actors.bwsprites` / `portraits.bwport` bind in
`mission_load` (`frontend_assets_ensure`). A BWAD that carried its own `SFX `,
`SPGR` or `PORT` chunk would still override the shared bank.

---

## 14b. `.bwimg` — hero-art screen bitmap (`tools/genimage.py`)

Hand-drawn full-screen art, baked from a PNG/PPM into the native
5-bitplane (up to 32-colour) planar format the static screens display —
the "real painted art on the real chipset" path, versus the procedural
generators. Big-endian throughout:

| off | field       | type     | notes                                        |
|-----|-------------|----------|----------------------------------------------|
| 0   | magic       | `'BWIM'` |                                              |
| 4   | width       | u16      | <= 320                                       |
| 6   | height      | u16      | <= 256                                       |
| 8   | planes      | u8       | 5 (=> up to 32 colours)                      |
| 9   | ncol        | u8       | palette entries actually used                |
| 10  | pad         | u16      | 0                                            |
| 12  | palette[32] | u16      | `$0RGB` (12-bit Amiga colour) each           |
| 76  | planes      | —        | **plane-major**: plane 0's whole bitmap, then plane 1's, … each `ceil(w/16)*2*h` bytes, rows top-down, MSB first |

The body is **plane-major** (all of plane 0, then all of plane 1, …), which
is exactly the engine's static-screen buffer layout (`s_static_chip`: plane
`p` at `p*BPL_SIZE`). So a full-screen picture loads with one flat copy per
plane — no bitplane de-interleave on the 68000 — and its palette drops
straight into the copper (`render_set_splash` → `static_load_image`, then
`SCREEN_SPLASH`). A 320×256 5-plane image is `76 + 5*10240 = 51276` bytes.

Producer quantises to the 32 most-frequent colours (exact when the source
already uses <= 32, i.e. real pixel art) and maps the rest to the nearest
kept colour. `genimage.py --selftest` round-trips the format; `--decode
out.ppm` dumps a blob back to an image for inspection. `tools/gensplash.py`
paints the boot splash and bakes it through this pipeline to
`build/splash.bwimg`, shown by `SCREEN_SPLASH` before the teletype.

**Backdrop + live text.** A dynamic screen (the briefing) can bake only its
BACKDROP and composite live text over it - the Speedball-2 / Cannon-Fodder
pattern. `tools/genbrief.py` (the briefing folder) and `tools/genending.py` (dawn over
the city, the epilogue) paint in INDEX space locked to the engine's own
32-colour `s_pal32` (so the image palette *is* the engine palette), bake to
`build/brief.bwimg` / `build/ending.bwimg`, and the engine draws the live text
over each (renderer.c `brief_overlay` / `ending_overlay`) in matching `s_pal32`
indices. `render_set_static_image(which, blob)` binds a backdrop to a static
screen; a missing file falls back to the procedural paint. (Screens whose look
depends on a per-scanline copper gradient exceeding 32 colours - the title -
stay procedural; a single 32-colour image can't hold them.)

---

## 15. Versioning & validation

- `version` in the BWAD header gates breaking layout changes; the loader
  refuses a newer major it does not understand.
- `bwmission --validate` enforces: counts within capacities (TDD §7), route
  segments walkable, objective/evidence/room name resolution, chip-pool budget,
  and (optionally) a headless winnability smoke test (TDD §16.3 / §5).
- Records carry `reserved` padding so fields can be added without changing on-
  disk sizes within a `version`.

---

*Cross-references: structs → `include/blackwire.h`; container model → TDD §15;
producer → `tools/bwmission`; consumer → `src/mission.c`.*
