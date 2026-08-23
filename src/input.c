/*
 * input.c - Input subsystem implementation (PLATFORM FILE), milestone M3.
 *
 * Amiga: the standard port layout - MOUSE in port 1, JOYSTICK in port 2,
 * KEYBOARD for everything else.  The port-1 counter (JOY0DAT) drives the
 * pointer sprite and (after one click) the map cursor; the port-2 direction
 * switches speak the keyboard-arrow language (stability-filtered, so a mouse
 * left in the wrong port cannot ghost-press them); either fire button is
 * FIRE.  The keyboard adds arrow steps, return/esc/tab/F1, the wire keys and
 * the command hotkeys via a polled CIA-A serial reader (PORTS masked so
 * keyboard.device cannot race us; restored on exit).  Raw state is sampled
 * once per frame and folded into one InputIntent per 25 Hz tick, with edge
 * detection / single-step pulses so a held or resent control never repeats.
 *
 * Real-hardware doctrine (the A500+ "possessed input" audit):
 *  - EVERY keyboard event is a one-shot pulse latched on key-DOWN and consumed
 *    by input_resolve.  Key-ups only matter to the keyboard protocol; a lost
 *    up-code (resync, junk burst) can therefore never wedge a control "held".
 *  - The keyboard handshake is timed off the raster beam (VHPOSR), not a
 *    counted CPU loop: the keyboard demands KDAT low for >= 85 us, and a pulse
 *    it cannot see puts it in a permanent resync stream - phantom bytes
 *    forever.  Two full scanlines (127 us) are guaranteed on any CPU/compiler.
 *  - Control codes ($68-$7F after decode: lost-sync, buffer overflow, the
 *    power-up stream) re-arm a short quarantine window - bytes surrounding
 *    them are suspect and are drained, acknowledged and dropped.
 *  - The mouse accumulator decays toward zero on idle axes, so electrical
 *    noise / dirty encoders (a +-1 random walk) can never integrate up to a
 *    cursor step; deliberate motion (many counts per frame) is untouched.
 *  - No counter is trusted until a real button click names the mouse port
 *    (port 1 or 2): a floating port pin free-runs the counter on some
 *    machines, and buttons are the only lines that cannot float-fire.
 *
 * Host: there is no physical device, so input is neutral by default and the
 * test harness / screenshot mode feed a scripted InputIntent via input_inject()
 * - which is exactly how the direct-control (GS_ACTION) logic is verified
 * without an emulator.
 */
#include "input.h"

/* Raw latched state, written by input_sample(), drained by input_resolve(). */
static struct {
    s8 dx, dy;
    u8 fire, fire_prev;
    u8 esc, esc_prev;
    u8 tab, tab_prev;
    u8 pause, pause_prev;
    u8 rec, rec_prev;            /* space: tape REC toggle                    */
    u8 mark, mark_prev;          /* M: priority-mark the current wire line    */
    u8 power, power_prev;        /* D: take the monitored channel dark / hot  */
    u8 chan;                     /* 0 = none, 1..4 = monitor channel keys     */
    u8 hotcmd;
    u8 point_valid, point_tx, point_ty;
} s_raw;

#ifdef TARGET_HOST
/* One queued injected intent for host tests/screenshots (valid flag + value). */
static InputIntent s_inject;
static u8 s_inject_valid;
#endif

#ifdef TARGET_AMIGA
#include <exec/types.h>
#include <hardware/custom.h>
#include <hardware/cia.h>

/* Memory-mapped hardware (vbcc has no SAS/C 'far' keyword). */
#define JOY0DAT  (*(volatile UWORD *)0xDFF00A)    /* port-1 mouse counter      */
#define JOY1DAT  (*(volatile UWORD *)0xDFF00C)    /* port-2 mouse counter      */
#define VHPOSR   (*(volatile UWORD *)0xDFF006)    /* beam: V7-V0 in bits 15-8  */
#define CIAA_PRA (*(volatile UBYTE *)0xBFE001)    /* fire buttons (active low) */
#define CIAA_SDR (*(volatile UBYTE *)0xBFEC01)    /* keyboard serial data      */
#define CIAA_ICR (*(volatile UBYTE *)0xBFED01)    /* CIA-A int flags (read=clr)*/
#define CIAA_CRA (*(volatile UBYTE *)0xBFEE01)    /* control A (SPMODE = ack)  */
#define INTENA   (*(volatile UWORD *)0xDFF09A)
#define INTENAR  (*(volatile UWORD *)0xDFF01C)
#define INTREQ   (*(volatile UWORD *)0xDFF09C)
#define INTF_PORTS 0x0008

/* Raw-key -> command/cursor latch, filled by the polled keyboard reader.
 * rawkey codes are the Amiga keyboard matrix values. */
static volatile u8 s_key_cmd;    /* a Command from a hotkey, or CMD_NONE      */
static volatile s8 s_key_dx, s_key_dy;
static volatile u8 s_key_confirm, s_key_cancel, s_key_tab, s_key_pause;
static volatile u8 s_key_rec, s_key_mark, s_key_chan, s_key_power;
static u8 s_oldports;            /* PORTS int was enabled at takeover         */
static u8 s_kb_owned;            /* we have masked PORTS and own the keyboard */

/* Frames to drain (and ignore) the keyboard after takeover.  On power-up the
 * keyboard streams a self-test / resync sequence plus codes for any keys held
 * at reset; applying those would latch phantom keys that read as "someone is
 * holding a control" - beeps, menus cycling, the screen never settling.  We
 * still read and acknowledge them (to keep the handshake alive) but do not act
 * on them until the stream is done.  KB_RESYNC re-arms a shorter quarantine
 * whenever a control code ($F9 lost-sync etc.) shows up mid-session: the
 * bytes around it are exactly the ones that decode into phantom keys. */
#define KB_SETTLE 100
#define KB_RESYNC 12
static u16 s_kb_settle;


/* DEVICE DOCTRINE (settled after three rounds of real-A500+ field reports):
 * the Amiga standard port layout, fixed and predictable -
 *
 *   PORT 1 (the mouse port)  = MOUSE.   Counters drive the pointer sprite
 *   PORT 2 (the joy port)    = JOYSTICK. Directions = the keyboard arrows
 *
 * The old "first click names the mouse port" gate met a real-world setup it
 * could not survive: a joystick in one port and a mouse in the other.  The
 * player naturally pressed the JOYSTICK's fire at the title - the gate then
 * declared that port "the mouse", read the stick's direction switches as
 * quadrature counts (garbage one-count jerks: "moves things like a joystick")
 * and ignored the actual mouse forever (a frozen pointer).
 *
 * What survives from the old doctrine:
 *  - The pointer sprite tracks port 1 freely from boot (purely visual, so a
 *    noisy counter can at worst drift an arrow - it navigates nothing).
 *  - GAME EFFECTS from the mouse (map-cursor steps, mdx/mdy) stay gated
 *    behind one real port-1 CLICK: buttons cannot float-fire, so the noisy-
 *    counter machines from the earlier field report still cannot steer play.
 *  - The joystick's direction lines pass a 3-frame stability filter: a MOUSE
 *    mistakenly left in port 2 toggles those same bits at quadrature speed
 *    (unstable), so it cannot ghost-press directions; a held stick is rock
 *    stable and passes immediately. */
#define MOUSE_STEP 4             /* counter units per one cursor step          */
#define JOY_STABLE 3             /* frames a direction must hold to be real    */
#define JOY_REP    3             /* ticks between repeat pulses while held     */
static u8    s_mouse_named;      /* port-1 click seen: mouse effects enabled   */
static u8    s_mouse_seen;       /* a previous counter sample exists           */
static UBYTE s_mouse_hx, s_mouse_vy;   /* last raw horizontal / vertical bytes */
static int   s_mouse_ax, s_mouse_ay;   /* accumulated sub-step counter deltas  */
static int   s_ptr_px = 160, s_ptr_py = 128;   /* screen-space pointer (px)    */
static u8    s_joy_stable[4];    /* consecutive frames each direction held     */
static u8    s_joy_held[4];      /* filtered held state (U D L R)              */
static u8    s_joy_rep;          /* repeat countdown while the stick is held   */
static u8    s_joy_named;        /* port-2 fire seen once: a real stick lives  */
static u8    s_joy_clear;        /* an all-released read seen since naming     */

/* Map an Amiga rawkey to a Command hotkey (0 = none).  Letters use their
 * unshifted rawkey codes.  (M is the wire MARK key, so MOVE lives on O -
 * the two-hands doctrine, Director's Cut doc 02.) */
static u8 rawkey_to_cmd(u8 raw)
{
    switch (raw) {
        case 0x18: return CMD_MOVE;        /* O (order to a tile) */
        case 0x11: return CMD_WAIT;        /* W */
        case 0x25: return CMD_HIDE;        /* H */
        case 0x21: return CMD_SEARCH;      /* S (0x1F is keypad-3!) */
        case 0x35: return CMD_PLANT_BUG;   /* B */
        case 0x14: return CMD_SHADOW;      /* T (tail) */
        case 0x19: return CMD_PHOTO;       /* P */
        case 0x17: return CMD_INTERROGATE; /* I */
        case 0x20: return CMD_ARREST;      /* A */
        case 0x13: return CMD_RETREAT;     /* R */
        case 0x16: return CMD_USE_ITEM;    /* U */
        default:   return CMD_NONE;
    }
}

/* Apply one decoded keyboard event.  Only keys the game actually uses are
 * honoured; every other code is dropped, so a garbage decode cannot latch a
 * phantom control.  EVERY control is a one-shot pulse latched on key-DOWN and
 * consumed once by input_resolve: the Amiga keyboard has no hardware
 * auto-repeat, so one press is one pulse - and a key-up lost to a resync
 * burst can never wedge a control "held down" (the failure mode behind the
 * possessed-machine reports from real A500+ hardware). */
static void kb_apply(u8 raw, int down)
{
    if (!down) return;                 /* ups only matter to the protocol */
    switch (raw) {
        case 0x4C: s_key_dy = -1; break;                    /* cursor up    */
        case 0x4D: s_key_dy =  1; break;                    /* cursor down  */
        case 0x4F: s_key_dx = -1; break;                    /* cursor left  */
        case 0x4E: s_key_dx =  1; break;                    /* cursor right */
        case 0x44: s_key_confirm = 1; break;                /* return       */
        case 0x40: s_key_rec = 1; break;                    /* space: REC   */
        case 0x37: s_key_mark = 1; break;                   /* M: MARK      */
        case 0x22: s_key_power = 1; break;                  /* D: go dark   */
        case 0x45: s_key_cancel = 1; break;                 /* esc          */
        case 0x42: s_key_tab = 1; break;                    /* tab          */
        case 0x50: s_key_pause = 1; break;                  /* F1: pause    */
        case 0x01: case 0x02: case 0x03: case 0x04:         /* 1..4: channel */
            s_key_chan = raw;                               /* rawkey == n   */
            break;
        default: {
            u8 c = rawkey_to_cmd(raw);
            if (c != CMD_NONE) s_key_cmd = c;
            break;                                          /* unknown: drop */
        }
    }
}

/* Handshake one keyboard byte: drive KDAT low (SPMODE out) for at least two
 * FULL raster lines - 127 us on PAL, comfortably past the keyboard's 85 us
 * minimum.  The beam is the only clock here that no compiler optimization or
 * CPU speed can shrink: the old counted CIA-read loop left the pulse width to
 * -O2's mercy, and a pulse the keyboard cannot see sends it into a permanent
 * resync stream - an endless drip of phantom bytes on real hardware that no
 * emulator reproduces (they accept any SPMODE toggle as a handshake).
 * Counting three CHANGES of the line number guarantees >= 2 whole lines even
 * when the pulse starts a cycle before a line boundary. */
static void kb_handshake(void)
{
    u8 line = (u8)(VHPOSR >> 8);
    u8 seen = 0;
    CIAA_CRA |= 0x40;                       /* SPMODE out: KDAT low = ack    */
    while (seen < 3) {
        u8 now = (u8)(VHPOSR >> 8);
        if (now != line) { line = now; seen++; }
    }
    CIAA_CRA &= (u8)~0x40;                  /* back to listening             */
}

/* Poll the CIA-A keyboard serial port.  The PORTS interrupt is masked for the
 * whole session (so keyboard.device cannot race us for the data register); a
 * key event sets the SP flag in the ICR, we read the code and acknowledge with
 * the raster-timed handshake above - the keyboard will not send the next code
 * until it sees that ack.  Codes arrive inverted and rotated left one bit;
 * bit 7 after decoding is the key-up flag.  Decoded control codes ($68-$7F:
 * $78 reset warning, $F9 lost-sync, $FA overflow, $FD/$FE power-up stream)
 * mean the surrounding bytes are suspect, so they re-arm a short quarantine
 * window besides being dropped.  A few events per frame is plenty (the
 * keyboard queues while we do not handshake). */
static void kb_poll(void)
{
    int guard = 4;
    while (guard-- > 0) {
        u8 k, raw, code;
        if (!(CIAA_ICR & 0x08)) break;      /* no serial event (read clears) */
        k = CIAA_SDR;
        kb_handshake();
        k = (u8)~k;
        raw = (u8)((k >> 1) | (k << 7));    /* rotate right 1: code | up<<7  */
        code = (u8)(raw & 0x7F);
        if (code >= 0x68) {                 /* control / resync / junk range */
            s_kb_settle = KB_RESYNC;        /* quarantine the neighbourhood  */
            continue;
        }
        if (s_kb_settle == 0)               /* skip the power-up / resync burst */
            kb_apply(code, !(raw & 0x80));
    }
}
#endif /* TARGET_AMIGA */

void input_init(void)
{
    s_raw.dx = s_raw.dy = 0;
    s_raw.fire = s_raw.fire_prev = 0;
    s_raw.esc = s_raw.esc_prev = 0;
    s_raw.tab = s_raw.tab_prev = 0;
    s_raw.pause = s_raw.pause_prev = 0;
    s_raw.rec = s_raw.rec_prev = 0;
    s_raw.mark = s_raw.mark_prev = 0;
    s_raw.power = s_raw.power_prev = 0;
    s_raw.chan = 0;
    s_raw.hotcmd = CMD_NONE;
    s_raw.point_valid = 0;
#ifdef TARGET_HOST
    s_inject_valid = 0;
#endif
#ifdef TARGET_AMIGA
    s_key_cmd = CMD_NONE;
    s_key_dx = s_key_dy = 0;
    s_key_confirm = s_key_cancel = s_key_tab = s_key_pause = 0;
    s_key_rec = s_key_mark = s_key_chan = s_key_power = 0;
    s_mouse_named = 0;                    /* effects wait for a port-1 click */
    s_mouse_seen = 0;
    s_mouse_ax = s_mouse_ay = 0;
    s_joy_stable[0] = s_joy_stable[1] = s_joy_stable[2] = s_joy_stable[3] = 0;
    s_joy_held[0] = s_joy_held[1] = s_joy_held[2] = s_joy_held[3] = 0;
    s_joy_rep = 0;
    s_joy_named = 0;                      /* directions wait for a fire press */
    s_joy_clear = 0;
    s_kb_settle = KB_SETTLE;              /* ignore the power-up keyboard burst */
    /* Take the keyboard over: mask the PORTS interrupt so keyboard.device
     * stops consuming CIA-A serial events, drain any stale flag, and put SP
     * in input (listen) mode.  Then handshake once to release a byte the
     * keyboard may have left un-acknowledged mid-exchange.
     *
     * CRITICAL (root cause of the frozen "READING FROM DISK" card): the
     * level-2 PORTS interrupt is ALSO on the path the OS uses to complete a
     * FLOPPY read - masking it for the whole session deadlocks Open() the
     * moment the drive needs its motor spun up.  So the takeover is not
     * permanent: input_os_reclaim()/input_os_release() around every disk
     * access hand the interrupt back to the OS for the load and take it
     * again after (the keyboard is not polled during a load anyway). */
    s_oldports = (u8)((INTENAR & INTF_PORTS) != 0);
    s_kb_owned = 1;
    input_os_release();                   /* mask PORTS, own the keyboard */
#endif
}

#ifdef TARGET_AMIGA
/* Hand the CIA-A/PORTS interrupt back to the OS: needed around every disk
 * access (see the deadlock note in input_init).  keyboard.device resumes
 * eating SDR bytes, which is fine - we do not poll the keyboard mid-load.
 * Inert until input_init has actually taken the keyboard, so the boot-time
 * loads (which run with the OS still in charge) are untouched. */
void input_os_reclaim(void)
{
    if (!s_kb_owned) return;
    INTENA = (UWORD)(0x8000 | INTF_PORTS);   /* set = enable PORTS */
}

/* Re-take the keyboard after a disk access: mask PORTS, drain the stale SP
 * flag, SP to input, and handshake a byte that may have arrived during the
 * load so the keyboard does not open a resync stream. */
void input_os_release(void)
{
    if (!s_kb_owned) return;
    INTENA = INTF_PORTS;                  /* clear = disable PORTS */
    (void)CIAA_ICR;                       /* drain pending CIA-A flags */
    CIAA_CRA &= (u8)~0x40;                /* SP input mode */
    kb_handshake();                       /* release an orphaned byte */
    s_kb_settle = KB_RESYNC;              /* ignore the load's keystrokes */
}
#endif

void input_shutdown(void)
{
#ifdef TARGET_AMIGA
    /* Give the OS its keyboard back exactly as found. */
    INTREQ = INTF_PORTS;                  /* drop any stale request     */
    if (s_oldports) INTENA = (UWORD)(0x8000 | INTF_PORTS);
#endif
}

void input_sample(void)
{
#ifdef TARGET_AMIGA
    s8 mdx = 0, mdy = 0;
    UWORD mc, jc;
    UBYTE hx, vy, pra, b1, b2, dir[4];
    BYTE ddx, ddy;
    int i;
    if (s_kb_settle) s_kb_settle--;       /* run the power-up drain window down */
    kb_poll();                            /* decode pending keyboard events */
    /* Buttons (CIA-A PRA, active low): bit 6 = port 1 (the mouse's click),
     * bit 7 = port 2 (the joystick's fire).  Either one is FIRE; only the
     * port-1 click arms the mouse's game effects. */
    pra = CIAA_PRA;
    b1 = (UBYTE)((pra & 0x40) == 0);
    b2 = (UBYTE)((pra & 0x80) == 0);
    if (b1 && !s_mouse_named) {
        s_mouse_named = 1;
        s_mouse_ax = s_mouse_ay = 0;      /* fresh start: no stored-up jump */
    }
    /* MOUSE - port 1, always.  The pointer sprite tracks the counter freely
     * (visual only); accumulated map-cursor steps stay behind the click gate. */
    mc = JOY0DAT;
    hx = (UBYTE)(mc & 0xFF);
    vy = (UBYTE)(mc >> 8);
    ddx = ddy = 0;
    if (s_mouse_seen) {
        ddx = (BYTE)(hx - s_mouse_hx);            /* signed, wraps at 8 bits */
        ddy = (BYTE)(vy - s_mouse_vy);
        s_ptr_px += ddx;
        s_ptr_py += ddy;
        if (s_ptr_px < 0) s_ptr_px = 0;
        if (s_ptr_px > 319) s_ptr_px = 319;
        if (s_ptr_py < 0) s_ptr_py = 0;
        if (s_ptr_py > 255) s_ptr_py = 255;
        if (s_mouse_named) {
            s_mouse_ax += ddx;
            s_mouse_ay += ddy;
            /* Idle decay: an axis that produced NO counts this frame bleeds
             * its accumulator one unit toward zero, so worn-encoder jitter
             * can never random-walk up to a cursor step; a hand on the mouse
             * delivers hundreds of counts a second and loses nothing. */
            if (ddx == 0 && s_mouse_ax != 0) s_mouse_ax += (s_mouse_ax > 0) ? -1 : 1;
            if (ddy == 0 && s_mouse_ay != 0) s_mouse_ay += (s_mouse_ay > 0) ? -1 : 1;
        }
    }
    s_mouse_hx = hx; s_mouse_vy = vy; s_mouse_seen = 1;
    if (s_mouse_ax >= MOUSE_STEP)       { mdx =  1; s_mouse_ax -= MOUSE_STEP; }
    else if (s_mouse_ax <= -MOUSE_STEP) { mdx = -1; s_mouse_ax += MOUSE_STEP; }
    if (s_mouse_ay >= MOUSE_STEP)       { mdy =  1; s_mouse_ay -= MOUSE_STEP; }
    else if (s_mouse_ay <= -MOUSE_STEP) { mdy = -1; s_mouse_ay += MOUSE_STEP; }
    s_raw.dx = mdx;                       /* mouse deltas; resolve -> mdx/mdy */
    s_raw.dy = mdy;
    /* JOYSTICK - port 2, always.  Standard JOYxDAT direction decode (left =
     * bit 9, right = bit 1, up/down = XOR of the adjacent counter bits).
     * Three lines of defence, because these same bits are a mouse counter on
     * a mis-plugged port and float free on an empty one (an empty port
     * parked at an odd count reads as a direction HELD - the emulator's
     * phantom "down" that opened the controls screen by itself):
     *  1. NO direction counts until the port-2 FIRE button has been pressed
     *     once (buttons cannot float-fire) - the same doctrine as the mouse.
     *  2. After that, an all-released read must be seen before holds count
     *     (a real stick rests; a parked counter never reads all-clear).
     *  3. Each direction must then hold JOY_STABLE consecutive frames (a
     *     moving mouse toggles these bits far too fast to pass). */
    if (b2) s_joy_named = 1;
    jc = JOY1DAT;
    dir[0] = (UBYTE)((((jc >> 1) ^ jc) & 0x0100) != 0);   /* up    */
    dir[1] = (UBYTE)((((jc >> 1) ^ jc) & 0x0001) != 0);   /* down  */
    dir[2] = (UBYTE)((jc & 0x0200) != 0);                 /* left  */
    dir[3] = (UBYTE)((jc & 0x0002) != 0);                 /* right */
    if (s_joy_named && !dir[0] && !dir[1] && !dir[2] && !dir[3])
        s_joy_clear = 1;
    for (i = 0; i < 4; ++i) {
        if (dir[i]) { if (s_joy_stable[i] < 255) s_joy_stable[i]++; }
        else        s_joy_stable[i] = 0;
        s_joy_held[i] = (u8)(s_joy_clear && s_joy_stable[i] >= JOY_STABLE);
    }
    /* FIRE is either button (level; edge-detected in input_resolve); RETURN
     * arrives as a one-shot keyboard pulse folded in by input_resolve.  All
     * other keyboard controls are pulses consumed there too - sampling runs
     * at 50 Hz but resolution at 25 Hz, so anything consumed HERE would be
     * lost half the time. */
    s_raw.fire = (u8)(b1 || b2);
    s_raw.esc = 0;
    s_raw.tab = 0;
    s_raw.pause = 0;
    s_raw.rec = 0;
    s_raw.mark = 0;
    s_raw.power = 0;
    s_raw.chan = 0;
    s_raw.hotcmd = CMD_NONE;
#else
    /* Host: neutral unless a test/screenshot injected an intent. */
    s_raw.dx = 0;
    s_raw.dy = 0;
    s_raw.fire = 0;
    s_raw.rec = 0;
    s_raw.mark = 0;
    s_raw.power = 0;
    s_raw.chan = 0;
    s_raw.hotcmd = CMD_NONE;
#endif
}

void input_resolve(InputIntent *out)
{
    if (out == NULL) {
        return;
    }
#ifdef TARGET_HOST
    if (s_inject_valid) {
        *out = s_inject;
        s_inject_valid = 0;
        return;
    }
#endif
    /* dx/dy is the KEYBOARD's one-shot arrow step (consumed here, one tick,
     * so a held key steps once).  The mouse travels SEPARATELY in mdx/mdy:
     * only the van's map cursor reads it - menus are keyboard-driven, so a
     * nudged mouse can't skip options or flip screens (real-hardware
     * feedback: brushing the mouse changed menu selections). */
    out->mdx = s_raw.dx;
    out->mdy = s_raw.dy;
    out->dx = 0;
    out->dy = 0;
#ifdef TARGET_AMIGA
    if (s_key_dx) out->dx = s_key_dx;
    if (s_key_dy) out->dy = s_key_dy;
    s_key_dx = s_key_dy = 0;              /* consume the keyboard step pulse */
    /* The joystick speaks the keyboard's language: a held stick pulses dx/dy
     * once immediately, then every JOY_REP ticks - menus step at a readable
     * pace and the map cursor / direct control walk while held. */
    {
        s8 jdx = (s8)((s_joy_held[3] ? 1 : 0) - (s_joy_held[2] ? 1 : 0));
        s8 jdy = (s8)((s_joy_held[1] ? 1 : 0) - (s_joy_held[0] ? 1 : 0));
        if (jdx || jdy) {
            if (s_joy_rep == 0) {
                if (jdx) out->dx = jdx;
                if (jdy) out->dy = jdy;
                s_joy_rep = JOY_REP;
            } else {
                s_joy_rep--;
            }
        } else {
            s_joy_rep = 0;                /* released: next push is instant */
        }
    }
#endif

    /* Confirm/cancel/focus are rising edges (the mouse button is the only
     * live level); the keyboard's controls arrive as one-shot down pulses and
     * are consumed here, once per logic tick - a lost key-up can't wedge
     * anything and a keypress can't fall between the 50 Hz sample and the
     * 25 Hz resolve. */
    out->confirm     = (u8)(s_raw.fire && !s_raw.fire_prev);
    out->cancel      = (u8)(s_raw.esc  && !s_raw.esc_prev);
    out->focus_cycle = (u8)(s_raw.tab  && !s_raw.tab_prev);
    out->pause_key   = (u8)(s_raw.pause && !s_raw.pause_prev);
    out->rec_toggle  = (u8)(s_raw.rec  && !s_raw.rec_prev);
    out->mark_key    = (u8)(s_raw.mark && !s_raw.mark_prev);
    out->power_key   = (u8)(s_raw.power && !s_raw.power_prev);
    out->chan_sel    = s_raw.chan;

    out->hotcmd      = s_raw.hotcmd;
#ifdef TARGET_AMIGA
    if (s_key_confirm) { out->confirm     = 1; s_key_confirm = 0; }
    if (s_key_cancel)  { out->cancel      = 1; s_key_cancel  = 0; }
    if (s_key_tab)     { out->focus_cycle = 1; s_key_tab     = 0; }
    if (s_key_pause)   { out->pause_key   = 1; s_key_pause   = 0; }
    if (s_key_rec)     { out->rec_toggle  = 1; s_key_rec     = 0; }
    if (s_key_mark)    { out->mark_key    = 1; s_key_mark    = 0; }
    if (s_key_power)   { out->power_key   = 1; s_key_power   = 0; }
    if (s_key_chan)    { out->chan_sel    = s_key_chan; s_key_chan = 0; }
    if (s_key_cmd != CMD_NONE) { out->hotcmd = s_key_cmd; s_key_cmd = CMD_NONE; }
#endif
    out->point_valid = s_raw.point_valid;
    out->point_tx    = s_raw.point_tx;
    out->point_ty    = s_raw.point_ty;

    s_raw.fire_prev  = s_raw.fire;
    s_raw.esc_prev   = s_raw.esc;
    s_raw.tab_prev   = s_raw.tab;
    s_raw.pause_prev = s_raw.pause;
    s_raw.rec_prev   = s_raw.rec;
    s_raw.mark_prev  = s_raw.mark;
    s_raw.power_prev = s_raw.power;
    s_raw.chan       = 0;
    s_raw.hotcmd     = CMD_NONE;
}

void input_inject(const InputIntent *in)
{
#ifdef TARGET_HOST
    if (in != NULL) {
        s_inject = *in;
        s_inject_valid = 1;
    }
#else
    (void)in;   /* real devices drive the Amiga build */
#endif
}


/* Screen-space pointer position (pixels) for the hardware-sprite mouse
 * pointer.  Amiga: accumulated 1:1 from the raw counters at sample time.
 * Host: parked centre-screen (no live mouse in the headless build). */
int input_pointer_x(void)
{
#ifdef TARGET_AMIGA
    return s_ptr_px;
#else
    return 160;
#endif
}

int input_pointer_y(void)
{
#ifdef TARGET_AMIGA
    return s_ptr_py;
#else
    return 128;
#endif
}
