/*
 * blackwire.h - Master header for BLACK WIRE: The Cicero Tapes.
 *
 * This header is the single in-code source of truth for global constants,
 * enums, and shared data structures.  It mirrors docs/01_TECHNICAL_DESIGN.md
 * sections 7 (constants) and 8 (data structures) verbatim; if they diverge,
 * the TDD wins and this header is the bug.
 *
 * Every subsystem header (input.h, renderer.h, ...) includes this file, so the
 * struct layouts and enums below are visible everywhere.  Nothing here touches
 * Amiga hardware: that is confined to renderer.c / audio.c / input.c / ui_van.c
 * (see TDD section 17.4, the portability rule).
 */
#ifndef BLACKWIRE_H
#define BLACKWIRE_H

#include "types.h"

/* ========================================================================= *
 * BUILD TARGET SELECTION
 *
 * TARGET_AMIGA  - real m68k/Amiga build (vbcc).  Platform files talk to Paula,
 *                 the blitter, the copper, and CIA hardware.
 * TARGET_HOST   - native build for unit tests and the headless mission sim.
 *                 Platform files are stubbed (no real I/O); all portable
 *                 gameplay code is identical.
 * If neither is defined we default to host so the repo is useful out of the
 * box on a machine without the Amiga cross-toolchain.
 * ========================================================================= */
#if !defined(TARGET_AMIGA) && !defined(TARGET_HOST)
#define TARGET_HOST 1
#endif

/* ========================================================================= *
 * GLOBAL CONSTANTS  (TDD section 7)
 * ========================================================================= */

/* --- Display ------------------------------------------------------------- */
#define SCREEN_W        320
#define SCREEN_H        256
#define BPLANES         4                       /* 16 colours in-game        */
#define NUM_COLORS      16
#define BYTES_PER_ROW   (SCREEN_W / 8)          /* 40                        */
#define BPL_SIZE        (BYTES_PER_ROW * SCREEN_H) /* 10240 per bitplane     */
#define FRAME_SIZE      (BPL_SIZE * BPLANES)    /* 40960 = 40 KB per buffer  */

/* --- Timing -------------------------------------------------------------- */
#define VBL_HZ          50                      /* PAL vertical blank        */
#define TICK_HZ         25                      /* game logic rate           */
#define TICKS_PER_SEC   25

/* --- Tiles & viewport ---------------------------------------------------- */
#define TILE_SIZE       16
#define TILE_SHIFT      4                       /* 1 << 4 == 16              */
#define VIEW_X          0
#define VIEW_Y          8
#define VIEW_W          192
#define VIEW_H          160
#define VIEW_TILES_W    12
#define VIEW_TILES_H    10
#define MAP_MAX_W       64
#define MAP_MAX_H       64
#define MAP_MAX_CELLS   (MAP_MAX_W * MAP_MAX_H)

/* --- Capacities (per mission) -------------------------------------------- */
#define MAX_ACTORS      24
#define MAX_ROOMS       32
#define MAX_EVIDENCE    32
#define MAX_ROUTES      16
#define MAX_WAYPOINTS   16
#define MAX_OBJECTIVES  8
#define MAX_EVENTS      32
#define MAX_INVENTORY   8
#define MAX_LOG_LINES   11                      /* MON 4 visible rows        */
#define LOG_LINE_CHARS  23                      /* MON 4 columns             */

/* --- Meters (0..255 range; displayed scaled) ----------------------------- */
#define METER_MAX       255
#define SUSPICION_ALARM 180                     /* global alarm trips here   */
#define STRESS_PANIC    200                     /* rookie panic threshold    */
#define SEARCH_TRIGGER  96                      /* per-actor search threshold*/

/* --- Audio --------------------------------------------------------------- */
#define NUM_AUDIO_CH    4
#define SFX_CHANNEL     3                       /* reserved/stolen for SFX   */

/* --- Sentinels ----------------------------------------------------------- */
#define ID_NONE         255

/* ========================================================================= *
 * ENUMS  (TDD section 8 and section 3)
 * ========================================================================= */

/* Top-level game state machine, driven by the outer switch in main.c.       */
typedef enum {
    GS_BOOT = 0,    /* one-shot init                                         */
    GS_SPLASH,      /* boot hero card (baked .bwimg), before the teletype     */
    GS_INTRO,       /* boot-time teletype intro (skippable, auto-advances)   */
    GS_TITLE,       /* title + main menu (up to 32 colours)                  */
    GS_BRIEF,       /* mission briefing / intel / rookie dossier             */
    GS_VAN,         /* core gameplay: surveillance van command mode          */
    GS_ACTION,      /* direct-control emergency sub-mode (returns to GS_VAN) */
    GS_BENCH,       /* the Wire Bench: post-mission tape work                */
    GS_DEBRIEF,     /* post-mission evidence board + legal verdict           */
    GS_CAMPAIGN,    /* campaign map / mission select / save                  */
    GS_CASEBOARD,   /* the indictment: counts, elements, the clerk's line    */
    GS_FINALCHOICE, /* the M10 endgame branch: what to do with the 1968 reel */
    GS_GAMEOVER,    /* campaign-ending failure                               */
    GS_QUIT         /* leave the main loop                                   */
} GameState;

/* Actor archetypes.  All share the Actor record; the stepper branches here. */
typedef enum {
    ACTOR_NONE = 0,
    ACTOR_ROOKIE,
    ACTOR_GUARD,
    ACTOR_CIVILIAN,
    ACTOR_SUSPECT,
    ACTOR_CORRUPT_COP,
    ACTOR_WITNESS
} ActorType;

/* Actor behaviour states (brief section C).                                 */
typedef enum {
    ST_IDLE = 0,
    ST_PATROL,
    ST_SEARCHING,
    ST_ALERT,
    ST_CHASING,
    ST_FLEEING,
    ST_INTERROGATING,
    ST_HIDDEN,
    ST_ARRESTED,
    ST_DEAD
} ActorState;

/* Eight facing directions, clockwise from north.                            */
typedef enum {
    DIR_N = 0, DIR_NE, DIR_E, DIR_SE, DIR_S, DIR_SW, DIR_W, DIR_NW
} Direction;

/* Player commands (brief section A).  CMD_NONE is the "no command" sentinel.*/
typedef enum {
    CMD_NONE = 0,
    CMD_MOVE,
    CMD_WAIT,
    CMD_HIDE,
    CMD_SEARCH,
    CMD_PLANT_BUG,
    CMD_PHOTO,
    CMD_INTERROGATE,
    CMD_ARREST,
    CMD_RETREAT,
    CMD_USE_ITEM,
    CMD_SHADOW,          /* tail a suspect at a distance to learn his route   */
    CMD_COUNT
} Command;

/* Evidence categories (brief section F).                                    */
typedef enum {
    EV_PHOTO = 0,
    EV_AUDIO,
    EV_DOCUMENT,
    EV_BUG_RECORDING,
    EV_WITNESS,
    EV_SERIAL_NUMBER,
    EV_PHONE_NUMBER,
    EV_CASH_LEDGER,
    EV_WEAPON,
    EV_REEL,             /* a physical object carried out, not photographed    */
    EV_TYPE_COUNT
} EvidenceType;

/* Final legal verdict shown on the debrief board (TDD section 11.4).        */
typedef enum {
    VERDICT_DISMISSED = 0,
    VERDICT_WEAK,
    VERDICT_SOLID,
    VERDICT_AIRTIGHT
} Verdict;

/* Mission outcome (TDD section 11.3).                                       */
typedef enum {
    RESULT_RUNNING = 0,
    RESULT_SUCCESS,
    RESULT_PARTIAL,
    RESULT_FAIL
} MissionResult;

/* Why an op failed - drives the defeat screen's message (0 = not failed).   */
typedef enum {
    FAIL_NONE = 0,
    FAIL_AGENT_DOWN,     /* the rookie was killed                             */
    FAIL_EVIDENCE,       /* the key evidence was destroyed                    */
    FAIL_TIME,           /* the window closed                                 */
    FAIL_CAPTURED,       /* the rookie was taken alive (recoverable)          */
    FAIL_ESCORT_LOST     /* the informant being escorted was killed (doc 05)  */
} FailReason;

/* ========================================================================= *
 * BITMASK FLAGS
 * ========================================================================= */

/* Tile flags packed into MapCell.flags.                                     */
#define TF_SOLID     0x01   /* blocks movement & sight                       */
#define TF_DOOR      0x02   /* passable when open; blocks sight when closed  */
#define TF_COVER     0x04   /* breaks line of sight, allows HIDE             */
#define TF_INTERACT  0x08   /* SEARCH / USE target here                      */
#define TF_EVIDENCE  0x10   /* hidden evidence anchor                        */
#define TF_SENSOR    0x20   /* camera / motion-sensor coverage               */
#define TF_EXIT      0x40   /* extraction tile                               */
#define TF_SHADOW    0x80   /* low-light: reduces detection range            */

/* Fog-of-war levels stored in MapCell.fog.                                  */
#define FOG_UNSEEN   0
#define FOG_DIM      1      /* seen before, drawn darkened                   */
#define FOG_LIVE     2      /* currently visible                             */

/* Room flags.                                                               */
#define RF_LIT        0x01
#define RF_RESTRICTED 0x02
#define RF_HAS_PHONE  0x04  /* suspects flee here to wipe records            */
#define RF_OFFICE     0x08

/* Rookie volatile flags (RookieState.flags).                                */
#define RKF_HIDDEN    0x0001
#define RKF_HASBUG    0x0002
#define RKF_INJURED   0x0004
#define RKF_PANIC     0x0008
#define RKF_HASCAMERA 0x0010
#define RKF_CARRYING  0x0020  /* hauling the exfil object: slow, can't hide   */

/* Escort/rescue flags (Actor.inv_flags on the escortee; doc 05 M07).        */
#define ESCF_ESCORTEE 0x0001  /* this actor is an informant to escort out     */
#define ESCF_FREED    0x0002  /* freed from captivity - now follows the agent */

/* Evidence tag bits (Evidence.tags) - cross-references between items.       */
#define ETAG_KEY        0x0001  /* key evidence; losing it can fail mission   */
#define ETAG_CORRUPTION 0x0002
#define ETAG_FINANCIAL  0x0004
#define ETAG_VIOLENT    0x0008
#define ETAG_HEARSAY    0x0010  /* weak on its own                           */
#define ETAG_LOCKED     0x0020  /* sealed until a script event unlocks it     */
#define ETAG_FALSE      0x0040  /* a wrong Bench certification (hidden until
                                 * the defense finds it at the debrief)       */
#define ETAG_UNWARRANTED 0x0080 /* outside the warrant: seizing it is always
                                 * illegal - usable, chain-voided, and hot
                                 * (fruit of the poisoned tree; doc 05 M06)   */

/* Vision arc codes (Actor.vision_arc).                                      */
#define ARC_NONE   0
#define ARC_NARROW 1
#define ARC_WIDE   2
#define ARC_FULL   3        /* 360 degrees (cameras)                         */

/* Game context flags (GameContext.flags).                                   */
#define GF_PAUSED      0x01
#define GF_ACTION_MODE 0x02
#define GF_RUSH        0x10   /* stakeout time, until traffic or danger       */
#define GF_DEBUG       0x04
#define GF_TRACE_LEFT  0x08   /* the block turned: a no-trace op is blown      */

/* ========================================================================= *
 * DATA STRUCTURES  (TDD section 8)
 *
 * All structs are fixed-size and field-ordered for natural 68000 alignment
 * (16-bit fields on even offsets) so host tools can emit them and the engine
 * can load them as flat blocks.
 * ========================================================================= */

/* --- Map cell (4 bytes) -------------------------------------------------- */
typedef struct {
    u8 tile;   /* index into the mission tile set (0..127)                   */
    u8 flags;  /* TF_* bitmask                                               */
    u8 room;   /* room id 0..31 (ID_NONE = exterior)                         */
    u8 fog;    /* FOG_UNSEEN / FOG_DIM / FOG_LIVE                            */
} MapCell;

/* --- Room (16 bytes) ----------------------------------------------------- */
typedef struct {
    u8 id;
    u8 flags;            /* RF_* bitmask                                     */
    u8 x, y, w, h;       /* bounding box in tiles                            */
    u8 sensor_cover;     /* baseline detection inside room (0..255)          */
    u8 neighbour_count;
    u8 neighbours[6];    /* adjacent room ids via doors (graph edges)        */
    u8 ambient_noise;    /* affects audio-evidence quality / stealth         */
    u8 pad;
} Room;

/* --- Actor (64 bytes) ---------------------------------------------------- */
typedef struct {
    u8  id;
    u8  type;            /* ActorType                                        */
    u8  state;           /* ActorState                                       */
    u8  dir;             /* Direction 0..7                                   */
    u8  tx, ty;          /* tile position                                    */
    s16 ox, oy;          /* sub-tile offset, fix8                            */
    u8  room;            /* current room id                                  */
    u8  route;           /* patrol route id (ID_NONE = none)                 */
    u8  wp;              /* current waypoint index                           */
    u8  wait;            /* ticks to wait at waypoint / in state             */
    u8  suspicion;       /* this actor's personal suspicion 0..255           */
    u8  alert_target;    /* actor id that triggered alert (ID_NONE = none)   */
    s16 timer;           /* generic state timer (ticks)                      */
    u8  vision_range;    /* base sight radius in tiles                       */
    u8  vision_arc;      /* ARC_*                                            */
    u8  hearing;         /* hearing radius in tiles                          */
    u8  speed;           /* fix8 px/tick movement speed (low byte)           */
    u16 script_flags;    /* per-actor scripting bits                         */
    u16 inv_flags;       /* items / keys carried                             */
    u8  target_tx;       /* current movement / interest target tile          */
    u8  target_ty;
    u8  hp;              /* abstract condition                               */
    u8  anim;            /* current animation frame base                     */
    u8  step_cool;       /* ticks until this actor may enter the next tile   */
    u8  wp_tx, wp_ty;    /* doorway sub-target while crossing rooms          */
    u8  wp_from;         /* the room that waypoint leads out of (ID_NONE)    */
    u8  wp_next;         /* the room that waypoint leads INTO (ID_NONE)      */
    u8  wp_goal;         /* the room the route was planned TOWARD (ID_NONE)  */
    u8  reserved[28];    /* pad to exactly 64 bytes; keeps on-disk stable    */
} Actor;

/* The Actor record is load-bearing: 24 of them sit in GameContext and the
 * mission format's actor table is written against this layout.  A stray field
 * that pushes it past 64 bytes must break the BUILD, not a play session. */
typedef char bw_assert_actor_is_64[(sizeof(Actor) == 64) ? 1 : -1];

/* --- Rookie state (32 bytes) - the player's agent ------------------------ */
typedef struct {
    /* Persistent stats (carry across missions, 0..255). */
    u8 nerve;            /* resistance to panic                              */
    u8 obedience;        /* likelihood to follow a risky order               */
    u8 instinct;         /* quality of auto-suggestions / auto-hide          */
    u8 stealth;          /* movement noise / detection footprint             */
    u8 search;           /* evidence find chance & speed                     */
    u8 street_sense;     /* spotting setups, corrupt cops, ambushes          */
    u8 trust;            /* trust in the player (grows / erodes)             */
    u8 xp;               /* experience toward stat growth                    */
    /* Volatile per-mission state. */
    u8 stress;           /* 0..255; >= STRESS_PANIC triggers panic           */
    u8 fatigue;          /* 0..255; raises mistake chance                    */
    u8 morale;           /* affects obedience this mission                   */
    u8 posture;          /* 0 stand,1 crouch,2 prone,3 against-cover         */
    u8 active_cmd;       /* Command currently executing                      */
    u8 cmd_phase;        /* sub-step of active command                       */
    u8 last_suggest;     /* last instinct suggestion (Command)               */
    u8 disobey_cool;     /* ticks until the rookie will obey again           */
    u16 cmd_timer;       /* ticks remaining on active command                */
    u16 flags;           /* RKF_* bitmask                                    */
    u8 reserved[12];     /* pad to exactly 32 bytes                          */
} RookieState;

/* --- Evidence record (32 bytes) ------------------------------------------ */
typedef struct {
    u8  evidence_id;
    u8  type;            /* EvidenceType                                     */
    u8  mission_id;
    u8  source_actor;    /* actor id evidence came from (ID_NONE = none)     */
    u8  source_room;
    u8  legal_value;     /* 0..255 weight toward conviction                  */
    u8  reliability;     /* 0..255 how solid in court                        */
    u8  risk;            /* 0..255 exposure cost to obtain                   */
    u16 tags;            /* ETAG_* bitmask                                   */
    u8  chain_valid;     /* 1 = chain of custody intact                      */
    u8  collected;       /* 0 hidden,1 captured,2 logged,3 spoiled           */
    u8  collected_tick_hi;
    u8  collected_tick_lo;
    u8  anchored, tx, ty; /* physical item, zero flag for legacy records */
    u8  reserved[15];
} Evidence;

/* Evidence.collected states spelled out for readability.                    */
#define COLL_HIDDEN   0
#define COLL_CAPTURED 1
#define COLL_LOGGED   2
#define COLL_SPOILED  3

/* --- Patrol route -------------------------------------------------------- */
typedef struct { u8 tx, ty; } Waypoint;

typedef struct {
    u8 id;
    u8 count;            /* number of waypoints                              */
    u8 loop;             /* 0 ping-pong, 1 loop, 2 once-then-idle            */
    u8 pad;
    Waypoint pts[MAX_WAYPOINTS];
} PatrolRoute;

/* --- Objective ----------------------------------------------------------- */
typedef enum {
    OBJ_PLANT_BUG = 0,
    OBJ_PHOTO,
    OBJ_EXTRACT,
    OBJ_INTERROGATE,
    OBJ_ARREST,
    OBJ_COLLECT,
    OBJ_AVOID_ALARM,
    OBJ_RECORD,          /* get a wire element on tape (param_a = evidence id) */
    OBJ_TYPE_COUNT
} ObjectiveType;

#define OF_REQUIRED 0x01
#define OF_HIDDEN   0x02
#define OF_OPTIONAL 0x04

typedef struct {
    u8 type;             /* ObjectiveType                                    */
    u8 param_a;          /* room id / actor id / evidence id                 */
    u8 param_b;
    u8 flags;            /* OF_*                                             */
    u8 state;            /* 0 pending, 1 done, 2 failed                      */
    u8 pad[3];
} Objective;

/* --- Mission event ------------------------------------------------------- */
typedef enum {
    TRG_AT_TIME = 0,     /* fire once when clock >= when                     */
    TRG_ON_ALARM,        /* fire when alarm >= when                          */
    TRG_ON_FLAG,         /* fire when a script flag is set                   */
    TRG_ON_OBJECTIVE     /* fire when objective param completes              */
} EvtTrigger;

typedef enum {
    ACT_NONE = 0,
    ACT_SPAWN_ACTOR,     /* arg_a = actor template, arg_b = entry point      */
    ACT_CORRUPT_ARRIVE,  /* start / spawn corrupt police                     */
    ACT_UNLOCK_EVIDENCE, /* arg_a = evidence id                              */
    ACT_RADIO_LINE,      /* arg_a = dialogue id                              */
    ACT_RAISE_ALARM,     /* arg_a = amount                                   */
    ACT_SET_FLAG,        /* arg_a = flag bit                                 */
    ACT_SWEEP            /* arg_a = room id, arg_b = duration seconds        */
} EvtAction;

typedef struct {
    u16 when;            /* seconds / alarm threshold / ObjectiveType        */
    u8  trigger;         /* EvtTrigger                                       */
    u8  cond_a;          /* condition operand                                */
    u8  action;          /* EvtAction                                        */
    u8  arg_a;
    u8  arg_b;
    u8  fired;           /* 0/1 latch                                        */
} MissionEvent;          /* 8 bytes, naturally aligned (when first)          */

/* --- Mission header (in-memory) ------------------------------------------ */
typedef struct {
    char id[16];         /* "M01_CERMAK_WAREHOUSE"                           */
    char title[24];
    char map_name[16];
    u16  time_limit;     /* seconds                                          */
    u16  rng_seed;
    u8   tileset_id;
    u8   mod_id;
    u8   actor_count;
    u8   objective_count;
    u8   event_count;
    u8   evidence_count;
    u8   route_count;
    u8   room_count;
    u16  warrant_secs;   /* legality window in seconds (0 = none); doc 05 M06 */
    u8   reserved[2];
} MissionHeader;

/* --- Player input intent (TDD section 12.2) ------------------------------ */
typedef struct {
    s8 dx, dy;           /* -1/0/+1 KEYBOARD cursor delta this tick          */
    s8 mdx, mdy;         /* -1/0/+1 MOUSE delta - map-cursor pointing only;
                          * menus ignore it so a nudged mouse can't skip
                          * options or flip screens                          */
    u8 confirm;          /* edge: fire / space / return                      */
    u8 cancel;           /* edge: esc / right-mouse                          */
    u8 hotcmd;           /* Command from a hotkey, or CMD_NONE               */
    u8 point_valid;      /* mouse / joystick points at a specific tile       */
    u8 point_tx, point_ty;
    u8 click, click_y;   /* left button only, screen coordinates at press */
    u16 click_x;
    u8 rush_key;         /* F2: stakeout time */
    u8 focus_cycle;      /* edge: tab                                        */
    u8 pause_key;        /* edge: F1 - hold / resume surveillance            */
    /* Wire console (Director's Cut doc 02: left hand on the wire). */
    u8 rec_toggle;       /* edge: space - tape REC on/off                    */
    u8 mark_key;         /* edge: M - priority-mark the current line         */
    u8 chan_sel;         /* 0 = none, 1..4 = monitor that channel            */
    u8 power_key;        /* edge: D - take the monitored channel dark / hot  */
} InputIntent;

/* --- Global game context (one instance, g_game) -------------------------- */
typedef struct {
    u8  state;           /* GameState                                        */
    u8  prev_state;
    u16 rng;             /* LFSR (mirrors g_rng for save/restore)            */

    /* Mission live state. */
    MissionHeader hdr;
    MapCell      *map;   /* MAP_MAX_CELLS in slow RAM (allocated once)        */
    u8  map_w, map_h;
    Room         rooms[MAX_ROOMS];
    Actor        actors[MAX_ACTORS];
    RookieState  rookie;
    Evidence     evidence[MAX_EVIDENCE];
    PatrolRoute  routes[MAX_ROUTES];
    Objective    objectives[MAX_OBJECTIVES];
    char         intro[2][34];        /* BWAD NOTE: case leads */
    char         caption[MAX_OBJECTIVES][17];
    MissionEvent events[MAX_EVENTS];

    /* Meters & timers. */
    u16 mission_clock;       /* ticks elapsed                                */
    u16 time_limit_ticks;
    u8  suspicion;           /* global suspicion 0..255                      */
    u8  alarm;               /* global alarm level 0..255                    */
    u16 corrupt_timer;       /* ticks until corrupt police arrive (0 = off)  */
    u8  legal_heat;          /* accumulates from illegal / messy actions     */
    u8  civ_harm;            /* civilian harm counter                        */
    u8  evidence_score;      /* sum of collected legal value (capped)        */
    u8  result;              /* MissionResult                                */
    u8  fail_reason;         /* FailReason: why the op failed (0 = none)     */

    /* Camera. */
    u8  cam_tx, cam_ty;      /* top-left tile of the viewport                */
    s16 cam_ox, cam_oy;      /* fix8 scroll offset                           */

    /* UI. */
    u8  menu_cursor;         /* selected command index                       */
    u8  sel_tx, sel_ty;      /* map selection cursor                         */
    u8  rookie_id;           /* actor id of the rookie (cache)               */
    u8  flags;               /* GF_*                                         */

    /* Learning: how the player actually played (obeyed commands), used at
     * debrief to grow the stat the rookie leaned on (TDD section 9.5).       */
    u8  cmd_uses[CMD_COUNT];
} GameContext;

/* --- The indictment: counts & elements (Director's Cut doc 07) ----------- *
 * The campaign's real scoreboard is an indictment of NUM_COUNTS charges; each
 * charge needs three elements - WHO (identity), ACT (the crime), and
 * CORROBORATION (an independent second source).  Evidence captured across
 * missions fills the slots; a fabricated element poisons its count.  The
 * counts model lives in counts.c; these structs persist in the save.         */
#define NUM_COUNTS   8
#define COUNT_ROLES  3          /* WHO, ACT, CORROBORATION                    */

#define ROLE_WHO     0
#define ROLE_ACT     1
#define ROLE_CORROB  2

/* Element-slot fill state. */
#define ELEM_EMPTY   0
#define ELEM_FILLED  1          /* a valid source is in the slot              */
#define ELEM_FALSE   2          /* a fabricated source poisoned the slot      */

typedef struct {
    u8 state;                   /* ELEM_*                                     */
    u8 reliability;             /* 0..255 of the source that filled it        */
    u8 src_type;               /* EvidenceType that filled it (for independence)*/
    u8 src_mission;             /* mission id it came from (cross-mission)     */
} CountElement;

typedef struct {
    CountElement elem[COUNT_ROLES];
} Count;

/* --- Campaign / save state (persists across missions) -------------------- */
/* The Director's Cut is ten authored operations (doc 11 s4); M10 "The Quiet
 * Rooms" is the finale, after which the endgame branch and its three endings
 * resolve.  (The vestigial M11/M12 procedural scaffold was retired here.) */
#define CAMPAIGN_COUNT 10
#define SAVE_VERSION   6         /* bumped: consequence flags (cflags) added */

/* Consequence flags - the campaign's memory (doc 05).  Booleans set at debrief
 * from what the player actually did; read by the endgame branch (and, in time,
 * later missions) so the ending reflects the case you built. */
#define CF_REEL_SECURED  0x01    /* the 1968 reel was exfiltrated (M09)         */
#define CF_PRESS_CONTACT 0x02    /* Adler was traded a tip (M08) - press road   */
#define CF_TRACE_LEFT    0x04    /* an op was left with a trace on the wire     */
#define CF_CARINI_BURNED 0x08    /* Carini's warrant was blown (M06)            */

typedef struct {
    u8  version;                     /* SAVE_VERSION                          */
    u8  unlocked;                    /* number of unlocked missions (>= 1)    */
    u8  selected;                    /* mission-select cursor                 */
    u8  rookie_injured;              /* 1 = the agent carries a wound (limp)   */
    u8  results[CAMPAIGN_COUNT];     /* MissionResult per mission (0=unplayed)*/
    u8  verdicts[CAMPAIGN_COUNT];    /* Verdict per mission                   */
    RookieState rookie;              /* the rookie carried across missions    */
    u16 total_score;                 /* accumulated case weight               */
    Count counts[NUM_COUNTS];        /* the indictment, built across missions */
    u8  mode;                        /* Difficulty                            */
    u8  retries_used;                /* recoverable-failure retries on the op */
    u8  is_wren;                     /* 1 = the carried agent is Wren (IA swap)*/
    u8  cflags;                      /* consequence flags CF_* (campaign memory)*/
    u8  pad[2];
} CampaignState;

/* ========================================================================= *
 * GLOBALS  (defined in main.c)
 * ========================================================================= */
extern GameContext    g_game;      /* the entire mutable world               */
extern CampaignState  g_campaign;  /* persistent campaign / save state       */
extern u16            g_rng;       /* 16-bit LFSR; see bw_rand()             */

/* ========================================================================= *
 * SHARED UTILITY API  (implemented in main.c)
 * ========================================================================= */

/*
 * bw_rand - advance the global LFSR and return a 16-bit pseudo-random value.
 * Deterministic given the mission seed; the basis of reproducible AI/tests.
 */
u16 bw_rand(void);

/*
 * bw_rand_range - uniform-ish value in [0, n) using bw_rand().  n must be > 0.
 */
u16 bw_rand_range(u16 n);

/*
 * bw_chance - return TRUE with probability pct/255.  Used by AI rolls.
 */
int bw_chance(u8 pct);

/*
 * bw_log - push a one-line message to the event log (MON 4) and, in debug
 * builds, to the host console.  Lines longer than LOG_LINE_CHARS are clipped.
 */
void bw_log(const char *line);

/*
 * bw_radio - like bw_log, but the line is also typed out live on the van's
 * wire ticker (radio traffic gets heard, not just archived).
 */
void bw_radio(const char *line);

/*
 * bw_dist2 - squared tile distance between two points (no sqrt; AI uses this).
 */
s32 bw_dist2(int ax, int ay, int bx, int by);

#endif /* BLACKWIRE_H */
