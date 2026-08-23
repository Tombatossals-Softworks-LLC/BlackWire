# BLACK WIRE: The Cicero Directive — Technical Design Document

**Document status:** Phase 1, canonical.
**Audience:** engine programmers, tools programmers, level/mission designers.
**Authority:** This document is the single source of truth for every constant,
data structure, and on-disk format. Source headers in `include/` mirror these
definitions verbatim. If code and this document disagree, this document wins and
the code is a bug.

---

## Table of contents

1. [Design summary & constraints](#1-design-summary--constraints)
2. [Core loop](#2-core-loop)
3. [Game states & flow](#3-game-states--flow)
4. [Screen layout](#4-screen-layout)
5. [Memory budget](#5-memory-budget)
6. [Coordinate systems & fixed point](#6-coordinate-systems--fixed-point)
7. [Global constants](#7-global-constants)
8. [Data structures](#8-data-structures)
9. [Rookie AI model](#9-rookie-ai-model)
10. [Guard / suspect AI model](#10-guard--suspect-ai-model)
11. [Evidence & legal model](#11-evidence--legal-model)
12. [Input model](#12-input-model)
13. [Rendering strategy](#13-rendering-strategy)
14. [Audio strategy](#14-audio-strategy)
15. [File formats](#15-file-formats)
16. [Mission scripting strategy](#16-mission-scripting-strategy)
17. [Build strategy](#17-build-strategy)
18. [Risk register](#18-risk-register)

---

## 1. Design summary & constraints

BLACK WIRE is a **single-player tactical surveillance game**. The player acts as
a surveillance officer inside an unmarked van, issuing commands to one rookie
field agent inside a hostile building. The default play mode is *indirect*
(issue an order, watch it resolve, react to consequences). A minority of moments
escalate to *direct* control (joystick drives the rookie during an emergency).

### Hard hardware constraints (A500, 1 MB, OCS/ECS)

These are non-negotiable and shape every system below:

- **Paula audio DMA, the blitter, the display DMA, and hardware sprites can only
  read CHIP RAM.** All bitplanes, BOB image/mask data, sprite data, audio
  samples, and copper lists must live in the 512 KB chip region. Code, mission
  tables, AI state, and text live in slow/fast RAM.
- **68000 @ ~7.09 MHz (PAL), no cache, no FPU, no MMU.** Logic must be integer
  or fixed-point. No per-frame floating point. No general A* over open grids.
- **Blitter is the workhorse**, not the CPU, for moving rectangles, drawing
  BOBs, and clearing buffers. The CPU schedules; the blitter copies.
- **PAL vertical blank = 50 Hz.** We run rendering at 50 Hz where cheap and game
  logic at **25 Hz** (every second frame) to leave blitter/CPU headroom.
- **No virtual memory, no allocation churn.** All large buffers are allocated
  once at boot (or once per mission load) from fixed pools. No per-frame
  `malloc`.

### Design constraints (from the brief)

- 16 colours during gameplay; up to 32 only for static title/brief screens.
- Mission-based streaming: never hold all assets resident. Load a mission's map,
  tiles, actors, MOD, and SFX bank at mission start; free at mission end.
- Avoid full-screen redraws: the van chrome is static; only the live map
  viewport, gauges, and text panels are dirty-redrawn.
- Cheap AI: room-graph + waypoint routes, not open-grid pathfinding.
- Fit on 2× ADF (1.76 MB total media), comfortably within ~1.4 MB of payload.

---

## 2. Core loop

The simulation is a fixed-timestep state machine. One **game tick = 1/25 s**
(two PAL frames). Rendering may run at 50 Hz but reads an interpolation-free
snapshot — actors move on integer tile/sub-tile grids, so we simply redraw the
current state each display frame; no interpolation is required at these speeds.

```
boot()
  hw_takeover()            install copper, set up bitplanes, sprites, IRQs
  load_boot_assets()       title font, UI chrome, menu MOD
  title_loop()             until START

per mission:
  mission_load(id)         stream map + tiles + actors + MOD + SFX into pools
  brief_screen()           objectives, intel, rookie dossier
  while (mission_running):
      VBlank IRQ (50 Hz):
          input_sample()           latch joystick/keyboard/mouse edges
          audio_service()          ptplayer step + SFX channel mgmt
          if (tick_parity == 0):   // 25 Hz logic
              GAME TICK:
                  input_resolve()        translate latched input -> intents
                  van_ui_update()        menu cursor, command selection
                  command_step()         advance the rookie's active order
                  rookie_ai_step()       nerve/instinct/obedience reactions
                  actors_step()          guards, civilians, suspects
                  ai_guard_step()        vision, suspicion, search, alarm
                  evidence_step()        pending captures, chain-of-custody
                  mission_step()         timers, events, objective/fail checks
                  suspicion_step()       global alarm, corrupt-cop timer
          RENDER:
              render_map_viewport()      dirty tiles + fog
              render_bobs()              actors within viewport
              render_panels()           camera feed, vitals, log (if dirty)
              render_gauges()            timer/suspicion/stress/evidence
              swap_buffers()             copper points at the finished buffer
  mission_result()         success / partial / fail; update campaign state
  mission_unload()         release pools

debrief_screen()          evidence board, legal verdict, rookie growth
```

**Determinism:** All randomness flows through one 16-bit LFSR seeded per mission
(`g_rng`). Given the same mission seed and the same input stream, the simulation
is reproducible — essential for debugging AI and for the mission compiler's test
harness.

---

## 3. Game states & flow

A single top-level `GameState` enum drives the outer switch in `main.c`:

```
GS_BOOT          one-shot init
GS_TITLE         title screen + main menu (32 colours)
GS_BRIEF         mission briefing / intel / rookie dossier
GS_VAN           core gameplay: surveillance van command mode
GS_ACTION        direct-control emergency sub-mode (returns to GS_VAN)
GS_DEBRIEF       post-mission evidence board + legal verdict
GS_CAMPAIGN      campaign map / mission select / save
GS_GAMEOVER      campaign-ending failure
```

`GS_ACTION` is not a separate screen — it reuses the van framebuffer but expands
the map viewport and rebinds the joystick to drive the rookie directly. It is
entered by event (`evt_emergency`) or by the player issuing `CMD_RETREAT` under
fire, and exits back to `GS_VAN` when the threat clears or the rookie reaches
cover/exit.

State transitions are explicit and logged to the event log in debug builds.

---

## 4. Screen layout

PAL **320×256**, 4 bitplanes (16 colours). The screen is partitioned by the
copper into functional zones. The **van chrome** (bezels, labels, rivets, CRT
surrounds) is painted once into both buffers at mission load and never redrawn;
only the live contents of each zone are updated.

```
 x:0                                  191 192            319
   +------------------------------------+------------------+  y:0
   | STATUS BAR  TIMER  SUSP  STRESS  EV (8 px tall)       |  y:7
   +------------------------------------+------------------+  y:8
   |                                    | MON 2            |
   |  MON 1  TACTICAL MAP VIEWPORT      |  CAMERA / AUDIO  |
   |  192 x 160  (12 x 10 tiles)        |  FEED  128x80    |  y:87
   |  scrolling, fog of war, BOBs       +------------------+  y:88
   |                                    | MON 3            |
   |                                    |  ROOKIE VITALS   |
   |                                    |  128x80          |
   +------------------------------------+------------------+  y:167
   |  MON 4  EVIDENCE / RADIO LOG       | COMMAND MENU     |
   |  192 x 88  scrolling text          |  128x88          |
   |                                    |  MOVE WAIT HIDE  |
   |                                    |  SEARCH BUG PHOTO|
   |                                    |  INTERR ARREST   |
   |                                    |  RETREAT  ITEM   |
   +------------------------------------+------------------+  y:255
```

| Zone | Rect (x,y,w,h) | Tiles | Contents |
|------|----------------|-------|----------|
| Status bar | 0,0,320,8 | — | Case timer (mm:ss), suspicion bar, rookie stress bar, evidence score |
| MON 1 Tactical map | 0,8,192,160 | 12×10 visible | Scrolling tile map, fog of war, actor BOBs, vision indicators, selection cursor |
| MON 2 Camera feed | 192,8,128,80 | — | Current camera/audio view: target portrait, photo framing, audio VU |
| MON 3 Rookie vitals | 192,88,128,80 | — | Nerve/stress/fatigue gauges, posture, current order, line-of-text status |
| MON 4 Evidence/radio log | 0,168,192,88 | — | Scrolling 8×8 text: radio chatter, evidence found, alarms |
| Command menu | 192,168,128,88 | — | 10 commands in a 2-column grid; highlighted selection; context availability |

**Action mode** (`GS_ACTION`) temporarily reflows MON 1 to **256×200** by
copper-hiding the right column and the log, giving direct-control encounters a
larger field of view. The status bar persists.

**Static screens** (`GS_TITLE`, `GS_BRIEF`, `GS_DEBRIEF`) may use a separate
copper list with up to 32 colours and 5 bitplanes for richer noir art, since no
fast scrolling or BOB load occurs there.

Glyph metrics: the UI font is a fixed **8×8** mono font. MON 4 holds 24 columns
× 11 rows of text. The command menu holds 2 columns × ~9 rows.

---

## 5. Memory budget

Totals assume an A500 with 512 KB chip + 512 KB slow ("trapdoor") RAM = 1 MB.

### 5.1 Chip RAM (512 KB) — must hold all DMA-visible data

| Item | Size | Notes |
|------|-----:|-------|
| Display buffer A (320×256×4bpp) | 40 KB | front buffer |
| Display buffer B (320×256×4bpp) | 40 KB | back buffer (double buffering) |
| Clean background buffer (chrome+map) | 40 KB | source for BOB background restore |
| Tile set (128 tiles × 16×16×4bpp) | 16 KB | per-mission, streamed |
| BOB image bank (96 frames × 16×16×4bpp) | 18 KB | actor frames, all directions/poses |
| BOB mask bank (96 frames × 16×16×1bpp) | 4.5 KB | cookie-cut masks |
| Hardware sprites (cursor, cones, FX) | 4 KB | 8 sprites, double-buffered data |
| UI font (96 glyphs × 8×8×1bpp, ×4 planes for colour) | 3 KB | blitter font |
| Copper lists (×2, double-buffered) | 4 KB | display + colour + split mgmt |
| MOD module (patterns + samples) | 90 KB | per-mission; samples must be chip |
| SFX sample bank (16 samples) | 24 KB | short 8-bit samples, chip |
| Blitter scratch / mask work area | 8 KB | temporary masks, line buffers |
| Audio mix / channel state | 1 KB | ptplayer working set |
| **Chip subtotal** | **~292 KB** | **~220 KB headroom** for larger maps/MODs |

The headroom absorbs: larger tile sets on industrial maps, a bigger MOD on
key missions, or a third map buffer for seamless scroll prefetch.

### 5.2 Slow / fast RAM (512 KB) — code + non-DMA data

| Item | Size | Notes |
|------|-----:|-------|
| Program code (.text) | 140 KB | whole engine, generously estimated |
| Const tables (.data/.rodata) | 24 KB | strings, dialogue, lookup tables |
| Map cells (64×64 × 4 bytes) | 16 KB | tile id + flags + room + fog |
| Room graph (32 rooms) | 2 KB | adjacency, sensor coverage, flags |
| Actor table (24 × 64 bytes) | 1.5 KB | full actor records |
| Patrol routes (16 × 16 waypoints) | 2 KB | waypoint lists |
| Evidence DB (32 × 32 bytes) | 1 KB | per-mission evidence records |
| Mission script (events/objectives) | 8 KB | loaded mission image |
| Campaign / save state | 4 KB | rookie growth, case ledger, flags |
| Decompression scratch | 32 KB | streaming/unpack work area |
| Stack + heap pools + BSS | 64 KB | fixed pools, no churn |
| **Slow subtotal** | **~295 KB** | **~217 KB headroom** |

### 5.3 Disk budget (2× ADF, 1.76 MB)

- **Disk 1 (boot):** bootblock/loader, engine executable, title art, UI chrome,
  UI font, menu MOD, campaign data, missions M01–M04 + their tiles/maps/MODs.
- **Disk 2 (data):** missions M05–M12 + assets, cinematics/brief art, debrief
  art, larger MOD set. Disk-swap prompts occur only between missions, never
  mid-mission.

Per-mission payload target: map (≤16 KB) + tiles (16 KB) + MOD (≤90 KB) + SFX
shared bank + scripts (≤8 KB) ≈ **130–160 KB**, ~5–6 missions per disk side.

---

## 6. Coordinate systems & fixed point

Three coordinate spaces:

1. **Tile space** — integer `(tx, ty)`, the canonical space for AI, collision,
   rooms, fog, and most actor positions. Map is up to 64×64 tiles.
2. **World pixel space** — `(tx*16 + ox, ty*16 + oy)` where `ox,oy ∈ [0,15]`.
   Sub-tile offsets only used for smooth BOB movement and camera scroll.
3. **Screen space** — viewport-relative pixels, after subtracting the camera
   scroll origin. Clipped to the MON 1 rect.

**Fixed point:** sub-tile motion uses **8.8 signed fixed point** (`fix8`,
`typedef short`). `FIX_ONE = 256`, `FIX_SHIFT = 8`. Speeds are expressed in
fix8 pixels-per-tick (e.g. a walk of 2 px/tick = `2<<8`). Only position
interpolation and camera scroll use fix8; everything gameplay-relevant snaps to
tiles. No division in the hot path — use shifts and precomputed reciprocal
tables where a divide is unavoidable.

Distances for AI use **squared tile distance** (`dx*dx + dy*dy`) to avoid
`sqrt`. Vision range checks compare squared distances against squared radii.

---

## 7. Global constants

These appear verbatim in `include/blackwire.h`.

```c
/* Display */
#define SCREEN_W        320
#define SCREEN_H        256
#define BPLANES         4          /* 16 colours in-game */
#define NUM_COLORS      16
#define BYTES_PER_ROW   (SCREEN_W / 8)      /* 40 */
#define BPL_SIZE        (BYTES_PER_ROW * SCREEN_H)  /* 10240 per plane */
#define FRAME_SIZE      (BPL_SIZE * BPLANES)        /* 40960 = 40 KB */

/* Timing */
#define VBL_HZ          50         /* PAL */
#define TICK_HZ         25         /* logic */
#define TICKS_PER_SEC   25

/* Tiles & viewport */
#define TILE_SIZE       16
#define TILE_SHIFT      4          /* 1<<4 == 16 */
#define VIEW_X          0
#define VIEW_Y          8
#define VIEW_W          192
#define VIEW_H          160
#define VIEW_TILES_W    12
#define VIEW_TILES_H    10
#define MAP_MAX_W       64
#define MAP_MAX_H       64

/* Fixed point */
#define FIX_SHIFT       8
#define FIX_ONE         256

/* Capacities (per mission) */
#define MAX_ACTORS      24
#define MAX_ROOMS       32
#define MAX_EVIDENCE    32
#define MAX_ROUTES      16
#define MAX_WAYPOINTS   16
#define MAX_OBJECTIVES  8
#define MAX_EVENTS      32
#define MAX_INVENTORY   8
#define MAX_LOG_LINES   11         /* MON 4 visible rows */

/* Meters (0..255 fixed range; displayed scaled) */
#define METER_MAX       255
#define SUSPICION_ALARM 180        /* global alarm trips here */
#define STRESS_PANIC    200        /* rookie panic threshold */

/* Audio */
#define NUM_AUDIO_CH    4
#define SFX_CHANNEL     3          /* channel reserved/stolen for SFX */
```

---

## 8. Data structures

All structs are designed for **byte-packed, fixed-size** layout so the host
tools can emit them directly and the engine can `memcpy`/cast them from loaded
files. Field order is chosen for natural 68000 alignment (16-bit fields on even
offsets). `u8/u16/s16/u32` are `unsigned char / unsigned short / short /
unsigned long`.

### 8.1 Map cell (4 bytes)

```c
typedef struct {
    u8 tile;     /* index into the mission tile set (0..127)            */
    u8 flags;    /* TileFlags bitmask (see below)                       */
    u8 room;     /* room id 0..31 (255 = no room / exterior)            */
    u8 fog;      /* fog/visibility: 0 unseen, 1 seen-dim, 2 live        */
} MapCell;
```

`TileFlags`:

```c
#define TF_SOLID     0x01   /* blocks movement & sight                 */
#define TF_DOOR      0x02   /* passable when open; blocks sight closed  */
#define TF_COVER     0x04   /* breaks line of sight, allows HIDE        */
#define TF_INTERACT  0x08   /* SEARCH/USE target here                   */
#define TF_EVIDENCE  0x10   /* hidden evidence anchor                   */
#define TF_SENSOR    0x20   /* camera/motion sensor coverage            */
#define TF_EXIT      0x40   /* extraction tile                          */
#define TF_SHADOW    0x80   /* low-light: reduces detection range       */
```

### 8.2 Room (16 bytes)

```c
typedef struct {
    u8  id;
    u8  flags;            /* RF_LIT, RF_RESTRICTED, RF_HAS_PHONE ...     */
    u8  x, y, w, h;       /* bounding box in tiles                       */
    u8  sensor_cover;     /* 0..255 baseline detection inside room       */
    u8  neighbour_count;
    u8  neighbours[6];    /* adjacent room ids via doors (graph edges)   */
    u8  ambient_noise;    /* affects audio evidence quality / stealth    */
    u8  pad;
} Room;
```

### 8.3 Actor (64 bytes)

```c
typedef struct {
    u8   id;
    u8   type;            /* ActorType                                   */
    u8   state;           /* ActorState                                  */
    u8   dir;             /* Direction 0..7                              */
    u8   tx, ty;          /* tile position                               */
    s16  ox, oy;          /* sub-tile offset, fix8                       */
    u8   room;            /* current room id                             */
    u8   route;           /* patrol route id (255 = none)                */
    u8   wp;              /* current waypoint index                      */
    u8   wait;            /* ticks to wait at waypoint / in state        */
    u8   suspicion;       /* this actor's personal suspicion 0..255      */
    u8   alert_target;    /* actor id that triggered alert (255 none)    */
    s16  timer;           /* generic state timer (ticks)                 */
    u8   vision_range;    /* base sight radius in tiles                  */
    u8   vision_arc;      /* half-angle code: 0 none,1 narrow,2 wide,3 360*/
    u8   hearing;         /* hearing radius in tiles                     */
    u8   speed;           /* fix8 px/tick movement speed (low byte)      */
    u16  script_flags;    /* per-actor scripting bits                    */
    u16  inv_flags;       /* items/keys carried                          */
    u8   target_tx;       /* current movement/interest target tile       */
    u8   target_ty;
    u8   hp;              /* abstract condition; suspects/cops use it     */
    u8   anim;            /* current animation frame base                */
    /* Rookie-only extension lives in RookieState, indexed by id. */
    u8   reserved[34];    /* pad to exactly 64; keeps the file stable    */
} Actor;
```

```c
typedef enum {
    ACTOR_NONE = 0, ACTOR_ROOKIE, ACTOR_GUARD, ACTOR_CIVILIAN,
    ACTOR_SUSPECT, ACTOR_CORRUPT_COP, ACTOR_WITNESS
} ActorType;

typedef enum {
    ST_IDLE = 0, ST_PATROL, ST_SEARCHING, ST_ALERT, ST_CHASING,
    ST_FLEEING, ST_INTERROGATING, ST_HIDDEN, ST_ARRESTED, ST_DEAD
} ActorState;

typedef enum { DIR_N=0, DIR_NE, DIR_E, DIR_SE, DIR_S, DIR_SW, DIR_W, DIR_NW } Direction;
```

### 8.4 Rookie state (32 bytes) — one record, the player's agent

```c
typedef struct {
    /* Persistent stats (carry across missions, 0..255) */
    u8 nerve;          /* resistance to panic                         */
    u8 obedience;      /* likelihood to follow a risky order          */
    u8 instinct;       /* quality of auto-suggestions / auto-hide     */
    u8 stealth;        /* movement noise / detection footprint        */
    u8 search;         /* evidence find chance & speed                */
    u8 street_sense;   /* spotting setups, corrupt cops, ambushes     */
    u8 trust;          /* trust in the player (grows/erodes)          */
    u8 xp;             /* experience toward stat growth               */
    /* Volatile per-mission state */
    u8 stress;         /* 0..255; >= STRESS_PANIC triggers panic      */
    u8 fatigue;        /* 0..255; raises mistake chance               */
    u8 morale;         /* affects obedience this mission              */
    u8 posture;        /* 0 stand,1 crouch,2 prone,3 against-cover    */
    u8 active_cmd;     /* Command currently executing                 */
    u8 cmd_phase;      /* sub-step of active command                  */
    u8 last_suggest;   /* last instinct suggestion (Command)          */
    u8 disobey_cool;   /* ticks until rookie will obey again          */
    u16 cmd_timer;     /* ticks remaining on active command           */
    u16 flags;         /* RKF_HIDDEN, RKF_HASBUG, RKF_INJURED ...      */
    u8 reserved[12];   /* pad to exactly 32 bytes                      */
} RookieState;
```

### 8.5 Evidence record (32 bytes)

```c
typedef struct {
    u8  evidence_id;
    u8  type;             /* EvidenceType                              */
    u8  mission_id;
    u8  source_actor;     /* actor id evidence came from (255 none)    */
    u8  source_room;
    u8  legal_value;      /* 0..255 weight toward conviction           */
    u8  reliability;      /* 0..255 how solid in court                 */
    u8  risk;             /* 0..255 exposure cost to obtain            */
    u16 tags;             /* EvidenceTag bitmask                       */
    u8  chain_valid;      /* 1 = chain of custody intact               */
    u8  collected;        /* 0 hidden,1 captured,2 logged,3 spoiled    */
    u8  collected_tick_hi;/* tick stamp when captured (for ordering)   */
    u8  collected_tick_lo;
    u8  reserved[18];
} Evidence;

typedef enum {
    EV_PHOTO=0, EV_AUDIO, EV_DOCUMENT, EV_BUG_RECORDING, EV_WITNESS,
    EV_SERIAL_NUMBER, EV_PHONE_NUMBER, EV_CASH_LEDGER, EV_WEAPON
} EvidenceType;
```

### 8.6 Patrol route (variable, ≤ 2+2×16 bytes)

```c
typedef struct { u8 tx, ty; } Waypoint;

typedef struct {
    u8 id;
    u8 count;             /* number of waypoints                       */
    u8 loop;              /* 0 ping-pong, 1 loop, 2 once-then-idle      */
    u8 pad;
    Waypoint pts[MAX_WAYPOINTS];
} PatrolRoute;
```

### 8.7 Objective & event (mission script)

```c
typedef struct {
    u8  type;             /* ObjectiveType                             */
    u8  param_a;          /* room id / actor id / evidence id          */
    u8  param_b;
    u8  flags;            /* OF_REQUIRED, OF_HIDDEN, OF_OPTIONAL        */
    u8  state;            /* 0 pending,1 done,2 failed                 */
    u8  pad[3];
} Objective;

typedef struct {
    u16 when;             /* seconds / alarm threshold / ObjectiveType */
    u8  trigger;          /* EvtTrigger: AT_TIME, ON_FLAG, ON_ALARM... */
    u8  cond_a;           /* condition operand                         */
    u8  action;           /* EvtAction                                 */
    u8  arg_a;
    u8  arg_b;
    u8  fired;            /* 0/1 latch                                 */
} MissionEvent;           /* 8 bytes, naturally aligned (when first)   */
```

### 8.8 Mission header (in-memory, see §15 for on-disk)

```c
typedef struct {
    char id[16];          /* "M01_CERMAK..."                           */
    char title[24];
    char map_name[16];
    u16  time_limit;      /* seconds                                   */
    u16  rng_seed;
    u8   tileset_id;
    u8   mod_id;
    u8   actor_count;
    u8   objective_count;
    u8   event_count;
    u8   evidence_count;
    u8   route_count;
    u8   room_count;
    u8   reserved[4];
} MissionHeader;
```

### 8.9 Global game context (one instance, `g_game`)

```c
typedef struct {
    u8  state;            /* GameState                                 */
    u8  prev_state;
    u16 rng;              /* LFSR                                      */
    /* Mission live state */
    MissionHeader hdr;
    MapCell     *map;     /* MAP_MAX_W*MAP_MAX_H cells (slow RAM)       */
    u8           map_w, map_h;
    Room         rooms[MAX_ROOMS];
    Actor        actors[MAX_ACTORS];
    RookieState  rookie;
    Evidence     evidence[MAX_EVIDENCE];
    PatrolRoute  routes[MAX_ROUTES];
    Objective    objectives[MAX_OBJECTIVES];
    MissionEvent events[MAX_EVENTS];
    /* Meters & timers */
    u16 mission_clock;    /* ticks elapsed                             */
    u16 time_limit_ticks;
    u8  suspicion;        /* global suspicion 0..255                   */
    u8  alarm;            /* global alarm level 0..255                 */
    u16 corrupt_timer;    /* ticks until corrupt police arrive (0 off) */
    u8  legal_heat;       /* accumulates from illegal/messy actions    */
    u8  civ_harm;         /* civilian harm counter                     */
    u8  evidence_score;   /* sum of collected legal value (capped)     */
    /* Camera */
    u8  cam_tx, cam_ty;   /* top-left tile of viewport                 */
    s16 cam_ox, cam_oy;   /* fix8 scroll offset                        */
    /* UI */
    u8  menu_cursor;      /* selected command index                    */
    u8  sel_tx, sel_ty;   /* map selection cursor                      */
    u8  log_head;         /* ring buffer head for event log            */
    u8  flags;            /* GF_PAUSED, GF_ACTION_MODE, GF_DEBUG        */
} GameContext;
```

Memory note: `GameContext` is ~3.4 KB and lives in slow RAM. `map` points into a
separate 16 KB slow-RAM block. None of `GameContext` is DMA-visible.

---

## 9. Rookie AI model

The rookie is the emotional core. He is modelled as a small **utility +
gating** system, not a state machine the player fully controls.

### 9.1 Order resolution pipeline

Each time the player issues a command, and on each tick while it executes:

```
1. LEGALITY/SANITY GATE
   - Is the order suicidal (walk into a guard's live cone within N tiles)?
   - Is the order illegal in a way the rookie won't do (e.g. ARREST with no
     cause, plant evidence)?  -> may REFUSE (see 9.3).
2. OBEDIENCE ROLL
   - p_obey = obedience + morale/2 - risk_penalty - (stress>thr ? K : 0)
           + trust_bonus(trust)
   - roll g_rng; on fail -> HESITATE (delay) or REFUSE.
3. EXECUTE
   - Movement uses room-graph + waypoint stepping (no open A*).
   - Mistakes: if fatigue high, small chance to misstep (wrong tile, noise).
4. INSTINCT OVERRIDE (continuous, independent of orders)
   - If immediate danger detected and instinct check passes -> AUTO-HIDE,
     interrupting the current order and emitting a radio line.
   - If something interesting detected (evidence, suspect) -> SUGGEST.
```

### 9.2 Inputs the rookie reacts to

- Nearest guard distance & whether the rookie is inside a vision cone.
- Local suspicion / alarm level.
- Own stress and fatigue.
- Whether cover (`TF_COVER`/`TF_SHADOW`) is adjacent.
- Time pressure (case timer low).
- Trust in the player (recent orders that worked vs. got him nearly killed).

### 9.3 Hesitation, refusal, suggestion

- **Hesitate:** order is queued but delayed `disobey_cool` ticks; radio line
  ("Give me a second… I don't like this."). Stress rises slightly.
- **Refuse:** order is dropped; the rookie may auto-substitute a safer action
  (HIDE) and emit a line ("Negative. That's a kill box."). Trust unaffected if
  the refusal was correct; trust *rises* if the player then backs off.
- **Suggest:** when idle or between orders, the rookie may surface an instinct
  read in MON 3 ("There's a ledger in that office — I can feel it."). The player
  may accept (auto-issues the implied command) or ignore.

### 9.4 Panic

When `stress >= STRESS_PANIC`, the rookie enters a short **panic** sub-state:
control authority drops, he may break for the nearest exit or freeze. Panic is
the main lose vector for careless play. It is reduced by: pulling him to cover,
quiet successful actions, low suspicion, and high trust.

### 9.5 Learning across missions

After each mission, `xp` accrues from clean objectives. At thresholds, one stat
improves, weighted by how the player actually played (lots of patient SEARCH →
`search` and `instinct` grow; reckless ARRESTs → `nerve` grows but `trust`
stalls). Stats are clamped and stored in the campaign save. This is cheap
(a few comparisons at debrief), fully A500-friendly.

---

## 10. Guard / suspect AI model

Guards, suspects, civilians, and corrupt cops share the `Actor` record and a
single stepper, branching on `type` and `state`. All AI is **room- and
waypoint-scoped** — no open-grid pathfinding.

### 10.1 Movement

- **Patrol:** follow assigned `PatrolRoute` waypoints. Between waypoints, step
  one tile/tick toward the next waypoint along a precomputed straight or
  L-shaped segment (designer guarantees routes are walkable; the compiler
  validates this — see §16).
- **Investigate/Chase:** move toward a single target tile using a greedy
  room-graph step: pick the neighbour room containing the target (BFS over ≤32
  rooms, precomputed adjacency, negligible cost) then beeline within the room.
  This yields believable pursuit without per-tile A*.

### 10.2 Perception (cheap cone of vision)

```
canSee(guard, target):
    dx = target.tx - guard.tx;  dy = target.ty - guard.ty
    d2 = dx*dx + dy*dy
    if d2 > range2[guard.vision_range] -> false
    if not facingArc(guard.dir, dx, dy, guard.vision_arc) -> false
    if target on TF_SHADOW tile -> range halved (recheck)
    if rookie posture prone/crouch -> range reduced
    return lineOfSightClear(guard, target)   // Bresenham over tiles, stop on
                                              // TF_SOLID or closed TF_DOOR
```

`facingArc` is a table lookup on (octant of (dx,dy) relative to `dir`, arc
code). `lineOfSightClear` walks at most ~12 tiles (viewport-bounded interest),
cheap. Hearing is a pure squared-distance check modulated by the rookie's
`stealth` and `posture` and the actor's `hearing`.

### 10.3 Suspicion & search

- Seeing something "off" (open door that should be closed, a noise, a glimpse)
  raises the actor's personal `suspicion`. At a threshold the actor enters
  `ST_SEARCHING`: it moves to the last suspicious tile and sweeps adjacent
  rooms for a bounded number of ticks, then returns to patrol if nothing found.
- Directly seeing the rookie/agent escalates straight to `ST_ALERT` →
  `ST_CHASING` and raises **global** suspicion.

### 10.4 Global alarm escalation & corrupt police

- Global `alarm` rises with sightings, gunfire, and unconscious/dead bodies
  found; it decays slowly when no actor is alert.
- When `alarm >= SUSPICION_ALARM`, `corrupt_timer` starts (mission-defined,
  e.g. 90 s). If it expires while alarm is still high, **corrupt police
  arrive** — well-armed `ACTOR_CORRUPT_COP` units enter from map edges, hunt
  the rookie, and (critically) **destroy evidence**: any uncollected
  `TF_EVIDENCE`/suspect-held evidence may be removed, and collected evidence
  with broken chain-of-custody can be challenged. This is the "you stayed too
  long" failure pressure.

### 10.5 Evidence destruction behaviour

Suspects under alert prioritise reaching `RF_HAS_PHONE` rooms or evidence
anchors to **burn ledgers / wipe drives**: a suspect that reaches a
`TF_EVIDENCE` tile while alerted flips that evidence's `collected` to `3`
(spoiled). This makes early detection cost you the case, not just the agent.

---

## 11. Evidence & legal model

Mission success is **multi-factor**; "rookie alive" is necessary but not
sufficient.

### 11.1 Capture

Commands `PHOTO`, `PLANT_BUG`(+later recording), `SEARCH`, `INTERROGATE`, and
`ARREST` produce evidence captures. Each capture:

- Sets the source evidence record's `collected = 1`, stamps the tick.
- Computes **chain-of-custody validity** (`chain_valid`): valid if obtained
  legally (probable cause present for ARREST; warrant flag for BUG; not
  tampered), and if not later spoiled by corrupt cops or mishandling.
- Contributes `legal_value × reliability/255` to `evidence_score`, but only if
  `chain_valid`.

### 11.2 Legal heat

`legal_heat` rises from: warrantless bug without authorisation, coerced
interrogation, civilian harm, arrests without cause, leaving evidence
mishandled. High `legal_heat` can invalidate otherwise-good evidence at debrief
(the case is thrown out) — **win the mission, lose the case.**

### 11.3 Mission success criteria (evaluated at `mission_step`)

A mission is **SUCCESS** iff:

1. Rookie extracted alive (`EXTRACT` objective done, rookie not `ST_DEAD`).
2. All `OF_REQUIRED` objectives complete.
3. `legal_heat < mission threshold`.
4. `civ_harm <= mission civilian threshold`.
5. Key suspects not alerted before their scripted window (per-mission flag).

Partial outcomes (rookie out, but legal case weak) yield **PARTIAL** — the
campaign continues but with consequences (pressure from corrupt brass, harder
follow-ups). Failing (1) or any `FAIL_CONDITION` yields **FAIL**.

### 11.4 Debrief evidence board

At `GS_DEBRIEF`, the player sees each evidence item, its chain-of-custody
status, and the computed legal verdict (DISMISSED / WEAK / SOLID / AIRTIGHT).
This is the game's real scoreboard.

---

## 12. Input model

Three devices, abstracted behind `input.c` into an **intent** structure read by
the game tick. Raw hardware is sampled in the VBlank IRQ; intents are resolved
at 25 Hz.

### 12.1 Devices

- **Joystick (CIA, port 2):** primary. 8-way directions + fire. Drives the map
  selection cursor and command menu; fire = confirm. Hold-fire + direction =
  quick-issue MOVE to the pointed tile.
- **Keyboard (CIA serial / keymap):** command hotkeys for fast play —
  `M`ove, `W`ait, `H`ide, `S`earch, `B`ug, `P`hoto, `I`nterrogate, `A`rrest,
  `R`etreat, `U`se. Arrows move the selection cursor; `Space`/`Return` confirm;
  `Esc` cancels; `Tab` cycles monitor focus.
- **Mouse (port 1, optional):** point-and-click on the van UI — click a map tile
  to set the selection cursor, click a command in the menu to arm it. Purely
  additive; the game is fully playable without it.

### 12.2 Intent structure

```c
typedef struct {
    s8  dx, dy;          /* -1/0/+1 cursor delta this tick             */
    u8  confirm;         /* edge: fire/space/return pressed            */
    u8  cancel;          /* edge: esc / right-mouse                    */
    u8  hotcmd;          /* Command from hotkey, or CMD_NONE           */
    u8  point_valid;     /* mouse/joy points at a specific tile        */
    u8  point_tx, point_ty;
    u8  focus_cycle;     /* edge: tab                                  */
} InputIntent;
```

`input_sample()` (IRQ) latches raw state and computes edges into a shadow;
`input_resolve()` (tick) produces one `InputIntent`. Edge detection prevents a
held key from auto-repeating commands. In `GS_ACTION`, the same joystick stream
is reinterpreted as direct 8-way movement + fire = context action.

---

## 13. Rendering strategy

The renderer is **dirty-region + BOB**, blitter-driven. The CPU never copies
pixels in bulk.

### 13.1 Buffers

- **Double-buffered display** (A/B, 40 KB each, chip): the copper points at the
  finished buffer; the engine draws into the other and swaps at VBlank.
- **Clean background buffer** (40 KB, chip): holds the static van chrome plus
  the *current* map viewport without actors. Used as the restore source for
  BOB backgrounds (classic save/restore is replaced by restore-from-clean,
  which is simpler and blitter-cheap for our small viewport).

### 13.2 Van chrome

Painted once into the background buffer at mission load (bezels, CRT surrounds,
labels, rivets, static panel art). Because it never changes, it costs zero
per-frame. Live zones overwrite only their interiors.

### 13.3 Map viewport (MON 1)

- The map scrolls in tile steps; sub-tile scroll uses bitplane scroll registers
  (`BPLCON1` horizontal + modulo for coarse, or shifting the data window).
- Per frame, **only dirty tiles** are blitted: tiles newly exposed by scroll,
  tiles whose fog state changed, tiles under a moved BOB's restore rect. A 12×10
  viewport is 120 tiles worst case = 120 blits @ 128 bytes — trivial for the
  blitter even at 50 Hz, so a full-viewport redraw is an acceptable fallback.
- **Fog of war:** `MapCell.fog` ∈ {unseen, seen-dim, live}. Unseen tiles draw as
  black; seen-dim tiles draw through a dither/darken (a second palette ramp or a
  blitter AND with a 50% dither mask); live tiles draw normally. Fog is updated
  from the rookie's current visibility flood (bounded room-local reveal).

### 13.4 BOBs (actors)

- Actors render as **16×16 BOBs** with a 1-bitplane **mask** for cookie-cut
  transparency (blitter minterm `$0FCA`, the standard masked-BOB blit).
- Order each frame: (1) restore each BOB's previous rect from the clean buffer,
  (2) sort BOBs by Y for correct overlap (insertion sort over ≤24 — cheap),
  (3) blit each BOB masked into the back buffer. Up to ~8 actors visible in the
  viewport at once; well within blitter budget.
- **Hardware sprites** (not BOBs) are used for: the selection cursor, the
  vision-cone hint overlay, the camera-target reticle, and one-off FX (camera
  flash). Sprites are free of background restore and ideal for these overlays.

### 13.5 Text panels (MON 2/3/4) & gauges

- An **8×8 blitter font** renders text into panel interiors. Panels are
  redrawn only when their content changes (a `dirty` flag per panel), not every
  frame. MON 4 is a ring buffer of 11 lines; on a new line, scroll the panel
  (one blitter copy up 8 px) and draw the new bottom line.
- **Gauges** (status bar + vitals bars) are drawn as filled blitter rectangles
  whose width encodes the value; redrawn only on change. Colour shifts (green →
  amber → red) come from palette index choice, not extra bitplanes.

### 13.6 Frame budget (50 Hz = ~140 KB of blitter time/frame nominal)

Static chrome: 0. Dirty map tiles: typ. < 20 blits. BOB restore+draw: ≤ 24×2
blits @ small rects. Panels: only on change. The 25 Hz logic split leaves a
whole frame for the blitter when needed. This comfortably fits an A500.

### 13.7 Colour & copper

One copper list sets the 16 in-game colours and waits at zone boundaries to (a)
reload sprite pointers and (b) optionally swap a few colours per zone (e.g. the
CRT phosphor green/amber in MON 2/3 vs. the cool map palette in MON 1) — giving
the *appearance* of more than 16 colours without extra bitplanes. Static screens
use a richer copper (up to 32 colours / 5 planes).

---

## 14. Audio strategy

- **Music:** ProTracker-format MOD played by **ptplayer** (Frank Wille's
  public, A500-proven, interrupt-driven Paula player). Module patterns + samples
  live in chip RAM (samples must). Music is mixed by Paula hardware DMA across
  up to 4 channels — zero CPU mixing.
- **Channel policy:** 3 channels for music, 1 channel (`SFX_CHANNEL = 3`)
  reserved for SFX. Under heavy SFX, ptplayer's channel-steal lets a one-shot
  briefly borrow a music channel and restore it (used sparingly for stings).
- **SFX:** short 8-bit signed PCM samples (≤ 8 KHz typical, ≤ 2 KB each) in a
  per-mission **SFX bank** (chip). Triggered by gameplay via `audio_sfx(id)`,
  which sets up a one-shot Paula DMA on `SFX_CHANNEL`.
- **Mix discipline:** music must *not* mask gameplay cues. SFX get priority on
  their channel; the soundtrack is sparse, bass-led, with radio hiss and distant
  sirens — designed to leave headroom for the click/shutter/alarm cues.
- **Dynamic intensity (cheap):** the mission can switch MOD pattern position or
  raise a "tension" via ptplayer's master volume / pattern jump at suspicion
  thresholds — no second module needed.

SFX IDs (see `docs/04_ASSETS.md` for the full bank): radio click, camera
shutter, evidence found, bug planted, alarm, suspicion rise, door open, tape
rewind, rookie panic, mission-fail sting, mission-success sting.

---

## 15. File formats

All multi-byte values are **big-endian** (68000 native). Files are produced by
host tools (§17) from text/PNG sources and are designed to load as flat blocks
with minimal fixup. Full byte-level tables live in
[`docs/FILE_FORMATS.md`](FILE_FORMATS.md); this section gives the model.

### 15.1 Containers

A simple tagged container, `BWAD` ("Black Wire Archive Directory"), holds a
mission's assets so the loader does one seek/read per logical file:

```
BWAD header:
  magic   'BWAD'        4 bytes
  version u16
  count   u16           number of entries
  entries[count]:
     tag    4 bytes     'MAP ' 'TILE' 'ACTR' 'EVID' 'ROUT' 'OBJV' 'EVNT'
                        'MOD ' 'SFX ' 'PAL ' 'HDR '
     offset u32         from start of file
     length u32
```

The loader reads the directory, then streams each entry into its destination
pool (chip vs. slow chosen by tag).

### 15.2 Key payloads

- **`HDR `** — `MissionHeader` (§8.8), on-disk variant with explicit field
  widths.
- **`MAP `** — `u8 w, h;` then `w*h` × `MapCell` (4 bytes each), row-major.
- **`TILE`** — raw planar tile data: `count`, then `count × 128` bytes
  (16×16×4bpp, interleaved planar, blitter-ready).
- **`ACTR`** — `count`, then `count × Actor` records (initial placements).
- **`EVID`** — `count`, then `count × Evidence` records.
- **`ROUT`** — `count`, then packed `PatrolRoute`s.
- **`OBJV` / `EVNT`** — objective and event arrays.
- **`MOD `** — a standard 31-instrument ProTracker module, byte-for-byte.
- **`SFX `** — `count`, then a small table of `{offset,len,rate}` plus 8-bit PCM.
- **`PAL `** — 16 (or 32) × `u16` Amiga colour words (`$0RGB`, 4 bits/channel).

### 15.3 Map compression

Maps are RLE-compressed per plane field where it helps (large solid/floor runs
are common). The container stores a `flags` bit per entry; the loader unpacks
into the 16 KB scratch then into the map pool. RLE keeps a 64×64×4 = 16 KB map
down to a few KB on disk.

---

## 16. Mission scripting strategy

Missions are authored in a **human-readable text format** (`.mission`) and a
**plain ASCII map** (`.map`), then compiled by a host tool into the binary
`BWAD` container. This keeps designers in text, keeps the engine loading flat
binary, and gives us a validation pass.

### 16.1 Text mission grammar

Line-oriented, `#` comments, `KEY: value` and indented blocks. (Full example in
[`data/missions/m01_cermak.mission`](../data/missions/m01_cermak.mission).)

```
MISSION_ID: M01_CERMAK_WAREHOUSE
TITLE: Warehouse on Cermak
MAP: cermak_warehouse_01
TILESET: industrial_a
MOD: bw_tension_01
TIME_LIMIT: 900
SEED: 0x4F2A

OBJECTIVES:
  - PLANT_BUG room_office        required
  - PHOTO suspect_meeting        required
  - EXTRACT rookie               required
  - COLLECT cash_ledger          optional

FAIL_CONDITIONS:
  - rookie_dead
  - global_alarm_timer_expired
  - key_evidence_destroyed

ACTORS:
  - rookie_agent      at 6,18   dir N
  - guard_01          route patrol_route_a
  - guard_02          route patrol_route_b
  - suspect_malone    at office  state IDLE
  - civilian_dock     route patrol_route_c

ROUTES:
  patrol_route_a: 10,4  18,4  18,12  10,12
  patrol_route_b: 22,6  22,18
  patrol_route_c: 3,20  9,20

EVENTS:
  - at 300s: truck_arrives
  - if alarm > 60: corrupt_police_arrive after 90s
  - if bug_in office: unlock audio_evidence_01

EVIDENCE:
  - cash_ledger    type CASH_LEDGER  room office   legal 200 reliability 180 risk 120
  - meeting_photo  type PHOTO        room floor    legal 160 reliability 200 risk 90
```

### 16.2 ASCII map format

A `.map` file is a grid of glyphs (one per tile) plus a legend mapping glyphs to
`(tile id, flags, room)`. Designers draw the building directly. Example glyphs:
`#` wall (TF_SOLID), `.` floor, `+` door (TF_DOOR), `o` cover, `E` evidence
anchor, `X` exit, `1`/`2` named rooms. The compiler resolves glyphs via the
tileset's legend file.

### 16.3 Compiler (`tools/bwmission`)

A host program (Python reference, optional C reimplementation) that:

1. Parses `.mission` + `.map` + tileset legend.
2. **Validates**: routes are walkable & inside the map; objective targets exist;
   evidence rooms exist; actor count ≤ `MAX_ACTORS`; no overlapping exits; LOS
   for scripted photos is achievable; budgets within limits.
3. Resolves names → ids (rooms, actors, evidence, routes).
4. Emits the big-endian `BWAD` container with RLE map and packed tables.
5. Optionally runs the **headless sim** (engine compiled for host) for N ticks
   with a scripted input to smoke-test that the mission is winnable and not
   trivially losable.

This is the "data-driven mission format that can later be converted into binary
data for Amiga" the brief asks for — text in, validated binary out.

---

## 17. Build strategy

### 17.1 Toolchain

- **Compiler:** `vbcc` (m68k-amigaos), `-cpu=68000`, optimise for size/speed
  balance (`-O2`), with the Amiga NDK 3.x includes for OS calls used only during
  load (`dos.library` for file I/O, `graphics`/`exec` for allocation and to
  cleanly take/give-back the machine).
- **Assembler:** `vasm` (`-Fhunk`, `mc68000`) for the small amount of
  performance asm: the copper/IRQ glue, the BOB blit inner setup, and linking
  **ptplayer** (distributed as asm).
- **Linker:** `vlink` producing an AmigaDOS **hunk** executable.
- **Packaging:** `xdftool` (from **amitools**) writes the executable + `BWAD`
  data + a `startup-sequence` onto an 880 KB ADF; a second ADF holds disk-2
  data. A later milestone adds a custom **bootblock + trackloader** for a
  faster, OS-light final master.

### 17.2 Two build profiles

1. **`amiga`** — the real target: hunk executable, runs in WinUAE/FS-UAE.
   Initially OS-friendly (opens a screen / allocates via exec, uses dos.library
   to load) for fast iteration; later optionally takes over the machine.
2. **`host`** — the engine logic compiled natively (GCC/Clang) with the
   platform layer (`renderer`, `audio`, `input`) replaced by stubs/SDL, used for
   unit-testing AI, evidence, and mission logic and for the compiler's
   headless sim. Platform code is isolated behind the headers in `include/` so
   the same `actors.c`, `ai_*.c`, `evidence.c`, `mission.c` compile on both.

### 17.3 Makefile concept

```
make amiga      # cross-build hunk exe via vbcc/vasm/vlink
make adf        # build + xdftool pack disk1.adf / disk2.adf
make host       # native test build of portable subsystems
make test       # run host unit tests + headless mission smoke test
make missions   # run tools/bwmission over data/missions -> BWAD
make clean
```

The real [`Makefile`](../Makefile) implements this with toolchain paths
overridable by environment variables, and degrades gracefully (prints how to
install vbcc) when the cross-toolchain is absent — so the repo is useful even on
a host without the Amiga tools installed.

### 17.4 Portability rule

`renderer.c`, `audio.c`, `input.c`, and `ui_van.c` are the **only** files
allowed to touch Amiga hardware/OS. Everything else (`actors`, `ai_guard`,
`ai_rookie`, `commands`, `evidence`, `mission`, `tilemap`) is portable C and
compiles in the `host` profile unchanged. This rule is what makes the headless
test harness and the AI's determinism guarantee possible.

---

## 18. Risk register

| Risk | Impact | Mitigation |
|------|--------|------------|
| Chip RAM exhaustion on big missions | Crash / no load | Hard per-mission asset budget enforced by `bwmission`; ~220 KB headroom; stream tiles/MOD per mission |
| Blitter overrun at 50 Hz with many BOBs | Frame drops | 25 Hz logic; ≤8 visible BOBs; dirty-tile redraw; restore-from-clean buffer |
| AI cost spikes (search/chase) | Tick overrun | Room-graph BFS over ≤32 nodes, squared-distance checks, no open A* |
| MOD too large for chip budget | Load fail | 90 KB MOD cap; share SFX bank; compress maps to free chip headroom |
| Mission unwinnable / unfair | Player churn | Compiler validation + headless winnability smoke test |
| OS takeover instability | Hangs on real HW | Ship OS-friendly profile first; trackloader/bootblock only after soak-testing in WinUAE + real-HW pass |
| Scope creep (12 missions) | Slip | Vertical slice first (see Phase 2); content is data, engine frozen early |

---

*End of Technical Design Document. Cross-references: data structures →
`include/*.h`; formats → `docs/FILE_FORMATS.md`; first content →
`docs/05_MISSION_M01_CERMAK.md`; build → `Makefile`.*
