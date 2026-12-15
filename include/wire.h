/*
 * wire.h - The live wire: channel bank, tape economy, transcript capture.
 *
 * PORTABLE.  The Director's Cut's second attention stream (docs/directors-cut/
 * 02_CORE_LOOP_AND_VAN.md): every planted bug is a CHANNEL, only one channel
 * is monitored at a time, and speech only becomes evidence while the finite
 * TAPE is rolling.  Record everything and you run dry before the meeting;
 * record nothing and you own a beautiful empty case.
 *
 * Data comes from the mission BWAD's 'WIRE' payload (docs/FILE_FORMATS.md);
 * missions without one simply have no wire console (all queries read empty,
 * PLANT_BUG falls back to the legacy instant-capture path in commands.c).
 */
#ifndef BW_WIRE_H
#define BW_WIRE_H

#include "blackwire.h"

/* --- Capacities ----------------------------------------------------------- */
#define MAX_WIRE_CHANNELS 4
#define MAX_WIRE_LINES    24
#define WIRE_TEXT_MAX     44
#define WIRE_NAME_MAX     11
#define WIRE_MAX_ALTS     2
#define WIRE_ALT_MAX      12

/* --- Channel kinds --------------------------------------------------------- */
#define WK_BUG   0          /* room bug, armed by PLANT_BUG                    */
#define WK_BODY  1          /* body wire on an informant (campaign, later ops) */
#define WK_TAP   2          /* phone-line tap (TAP verb, later ops)            */

/* --- Channel states -------------------------------------------------------- */
#define WS_DEAD  0          /* not armed yet: silence                          */
#define WS_LIVE  1          /* armed and carrying audio                        */

/* --- Line flags ------------------------------------------------------------ */
#define WLF_MARKED     0x01 /* player hit MARK during this line                */
#define WLF_CERT_TRUE  0x02 /* Bench: certified with the true word             */
#define WLF_CERT_FALSE 0x04 /* Bench: certified with a decoy (testimony lies)  */

typedef struct {
    u8   id;                /* channel index 0..3 (display: CH-1..CH-4)        */
    u8   kind;              /* WK_*                                            */
    u8   room;              /* anchor room id (WK_BUG/WK_TAP), else ID_NONE    */
    u8   state;             /* WS_*                                            */
    u8   chain;             /* 1 = planted clean; captures inherit this        */
    u8   actor;            /* informant actor id (WK_BODY), else ID_NONE       */
    u8   signal;           /* WK_BODY: live relay strength 0..255 (VU)         */
    u8   powered;          /* 1 = hot (carries); 0 = dark (silent, sweep-safe) */
    u8   burned;           /* 1 = found by a sweep, dead for the op            */
    char name[WIRE_NAME_MAX + 1];
} WireChannel;

/* Body-wire relay geometry (Director's Cut doc 05, M04): a body wire rides an
 * informant and only carries while the rookie relay stays close.  Full signal
 * within RELAY_NEAR tiles; dead air at RELAY_FAR; a weak signal in between
 * records degraded (a Bench beat). */
#define RELAY_NEAR    4
#define RELAY_FAR     10
#define SIGNAL_CLEAR  128   /* below this the capture comes in damaged         */

typedef struct {
    u16  t_start, t_end;    /* mission seconds this line is on the air         */
    u8   chan;              /* channel index                                   */
    u8   quality;           /* 0..255 signal quality (drives redaction)        */
    u8   elem;              /* evidence id this line proves, or ID_NONE        */
    u8   flags;             /* WLF_*                                           */
    /* volatile per-mission state */
    u8   captured;          /* enough of it went to tape                       */
    u8   expired;           /* line has ended (miss bookkeeping latched)       */
    u8   noted;             /* off-channel traffic hint already logged         */
    u8   pad;
    u16  rec_ticks;         /* ticks recorded while active + monitored         */
    char text[WIRE_TEXT_MAX + 1];
    /* Bench material: authored decoy candidates for the ~redacted~ span. */
    u8   n_alts;
    char alt[WIRE_MAX_ALTS][WIRE_ALT_MAX + 1];
} WireLine;

/* Quality below this renders ~redacted~ words as blocks (Bench recovers them
 * in a later milestone; today they stay redacted = weaker material). */
#define WIRE_Q_CLEAR 160

/* --- Lifecycle ------------------------------------------------------------- */

/*
 * wire_reset - forget all channels/lines/tape (a mission with no WIRE payload
 * has no console).  Called before each BWAD parse.
 */
void wire_reset(void);

/*
 * wire_load - parse a 'WIRE' payload (big-endian, see docs/FILE_FORMATS.md)
 * into the channel/line tables.  Returns TRUE on success.
 */
int wire_load(const u8 *p, u32 len);

/*
 * wire_start - mission start: rewind the tape, REC off, monitor CH-1, clear
 * per-line volatile state.
 */
void wire_start(void);

/*
 * wire_scale_tape - scale the reel by a percent (difficulty tape allowance).
 * Called by mission_start after wire_start; unit tests leave it at 100%.
 */
void wire_scale_tape(u16 pct);

/* --- Simulation ------------------------------------------------------------ */

/*
 * wire_step - one 25 Hz tick: burn tape while recording, advance the active
 * line on the monitored channel, capture elements that got enough tape, and
 * latch misses when an evidence line ends unrecorded (a missed REQUIRED
 * element fails its objective - the meet only happens once).
 */
void wire_step(void);

/*
 * wire_channel_arm_room - a bug went live in 'room': arm the matching DEAD
 * channel (chain = planted-clean flag; captures inherit it).  Returns TRUE if
 * a channel was armed - FALSE tells commands.c to use the legacy capture path.
 */
int wire_channel_arm_room(u8 room, u8 chain);
int wire_can_plant(u8 room);

/* --- Player controls (van console) ----------------------------------------- */

void wire_select_channel(u8 idx);   /* keys 1..4                               */
void wire_toggle_rec(void);         /* SPACE                                   */
void wire_mark(void);               /* M: flag the current line for the case   */
void wire_toggle_power(u8 idx);     /* D: take a channel dark / hot (sweep-safe)*/

/* --- Bug sweep (Director's Cut doc 05, the RF-sweep beat) ------------------- *
 * A sweep team checks a room for bugs.  Any channel carrying in that room when
 * the sweep completes is found and BURNED (dead for the op, heat + a trace); a
 * channel taken dark (wire_toggle_power) in time survives.  Started from a
 * mission SWEEP event; the player's counter is to go dark and lose coverage. */
void wire_sweep_begin(u8 room, u16 secs);
int  wire_sweep_active(void);
u16  wire_sweep_secs(void);          /* seconds left in the active sweep, 0 none */

/* --- UI queries ------------------------------------------------------------- */

u8  wire_channel_count(void);
const WireChannel *wire_channel(u8 idx);
u8  wire_monitored(void);           /* monitored channel index                 */
int wire_recording(void);
u8 wire_traffic(void);   /* live channels carrying speech, bit 0 = CH1 */
u8 wire_swept(void);     /* channel at risk, ID_NONE if no match */
u16 wire_goal(const WireLine *ln);  /* ticks for an admissible fragment */

/*
 * wire_body_signal - the live relay strength (0..255) of a body-wire channel,
 * recomputed each tick from the informant's distance to the rookie relay; 0 for
 * a room bug / tap, or a body wire out of range.  Drives the van's RELAY bar.
 */
u8  wire_body_signal(u8 idx);
u16 wire_tape_left(void);           /* seconds remaining on the reel           */
u16 wire_tape_total(void);          /* seconds the mission started with        */

/*
 * wire_active_line - the line currently on the air on the monitored channel
 * (channel must be LIVE), or NULL for dead air.
 */
const WireLine *wire_active_line(void);

/*
 * wire_line / wire_line_count - direct access to the mission's transcript
 * lines.  The Bench (bench.c) reads captured lines and patches certified
 * words back into them; nothing else should mutate these.
 */
WireLine *wire_line(u8 idx);
u8 wire_line_count(void);
/* Earliest unfinished mandatory intercept, including an unpowered channel. */
const WireLine *wire_next_required(void);

/*
 * wire_line_display - build the display text for a line: typewriter reveal by
 * air-time, '~'-markers stripped, redacted spans rendered as block glyphs when
 * quality < WIRE_Q_CLEAR.  Writes at most 'cap' chars + NUL.  Returns length.
 */
int wire_line_display(const WireLine *ln, char *out, int cap);

#endif /* BW_WIRE_H */
