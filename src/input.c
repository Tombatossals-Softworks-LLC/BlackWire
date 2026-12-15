/*
 * input.c - Input subsystem implementation (PLATFORM FILE), milestone M3.
 *
 * Amiga: the standard port layout - MOUSE in port 1, JOYSTICK in port 2,
 * KEYBOARD for everything else.  The port-1 counter (JOY0DAT) drives the
 * pointer sprite and (after one click) the map cursor; the port-2 direction
 * switches speak the keyboard-arrow language (stability-filtered, so a mouse
 * left in the wrong port cannot ghost-press them); either fire button is
 * FIRE.  The keyboard adds arrow steps, return/esc/tab/F1, the wire keys and
 * the command hotkeys through the system input device. A key-down is
 * latched until a tick consumes it, even during a long redraw. The device
 * owns the serial handshake and lets floppy I/O run normally.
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
    u8 fire, fire_prev, mouse;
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
#include <exec/interrupts.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <proto/exec.h>

/* Memory-mapped hardware (vbcc has no SAS/C 'far' keyword). */
#define JOY0DAT  (*(volatile UWORD *)0xDFF00A)    /* port-1 mouse counter      */
#define JOY1DAT  (*(volatile UWORD *)0xDFF00C)    /* port-2 mouse counter      */
#define CIAA_PRA (*(volatile UBYTE *)0xBFE001)    /* fire buttons (active low) */
/* The SECOND button on each port lives on the pot lines, not on CIA-A: POTGO
 * pulls them up (0xFF00 sets the four pot pins to output-high, which is how
 * every Amiga game arms them) and POTINP reads them back, active LOW.
 * Port 1 bit 10 = the mouse's RIGHT button; port 2 bit 14 = a joystick's
 * second button.  Without these, no single device could play the whole game:
 * a mouse had no CANCEL (so the VAN MADE choice had one reachable answer) and
 * a joystick had no way to reach the order menu (one order of eleven). */
#define POTGO    (*(volatile UWORD *)0xDFF034)
#define POTINP   (*(volatile UWORD *)0xDFF016)
/* The handler only latches game actions. It never draws or calls the OS. */
static struct Interrupt s_keyboard;
static struct IOStdReq *s_input_req;
static struct MsgPort *s_input_port;
static volatile u8 s_input_ready;
static volatile u8 s_key_cmd;    /* a Command from a hotkey, or CMD_NONE      */
static volatile s8 s_key_dx, s_key_dy;
static volatile u8 s_key_confirm, s_key_cancel, s_key_tab, s_key_pause, s_key_rush;
static volatile u8 s_key_rec, s_key_mark, s_key_chan, s_key_power;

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
static u8    s_btn1_latch, s_btn2_latch;   /* VERTB-latched presses, sticky
                                            * until a resolve consumes them */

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

/* Each recognized key-down latches a single pulse for the logic tick. */
static void kb_apply(u8 raw)
{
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
        case 0x51: s_key_rush = 1; break;                   /* F2: stakeout */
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

/* input.device supplies the head of its event chain in A0. Let mouse,
 * timers and system events flow through. The game owns the display while
 * the handler is installed. Ignore repeats and presses during disk loads. */
static struct InputEvent *game_keys(__reg("a0") struct InputEvent *head)
{
    struct InputEvent *e;
    for (e = head; e != NULL; e = e->ie_NextEvent) {
        if (e->ie_Class != IECLASS_RAWKEY) continue;
        if (s_input_ready && e->ie_Code < 0x68 &&
            !(e->ie_Qualifier & IEQUALIFIER_REPEAT)) kb_apply((u8)e->ie_Code);
        e->ie_Class = IECLASS_NULL;
    }
    return head;
}

static int keyboard_command(UWORD op)
{
    s_input_req->io_Command = op;
    s_input_req->io_Data = &s_keyboard;
    return DoIO((struct IORequest *)s_input_req);
}

static void keyboard_open(void)
{
    s_input_port = CreateMsgPort();
    if (s_input_port == NULL) return;
    s_input_req = (struct IOStdReq *)CreateIORequest(s_input_port, sizeof(struct IOStdReq));
    if (s_input_req != NULL) {
        if (!OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)s_input_req, 0)) {
            s_keyboard.is_Node.ln_Type = NT_INTERRUPT;
            s_keyboard.is_Node.ln_Pri = 60;
            s_keyboard.is_Node.ln_Name = (char *)"blackwire.keys";
            s_keyboard.is_Code = (void (*)(void))game_keys;
            if (!keyboard_command(IND_ADDHANDLER)) {
                s_input_ready = 1;
                return;
            }
            CloseDevice((struct IORequest *)s_input_req);
        }
        DeleteIORequest(s_input_req);
        s_input_req = NULL;
    }
    DeleteMsgPort(s_input_port);
    s_input_port = NULL;
}
#endif /* TARGET_AMIGA */

void input_init(void)
{
    s_raw.dx = s_raw.dy = 0;
    s_raw.fire = s_raw.fire_prev = s_raw.mouse = 0;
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
    s_key_confirm = s_key_cancel = s_key_tab = s_key_pause = s_key_rush = 0;
    s_key_rec = s_key_mark = s_key_chan = s_key_power = 0;
    s_mouse_named = 0;                    /* effects wait for a port-1 click */
    s_mouse_seen = 0;
    s_mouse_ax = s_mouse_ay = 0;
    s_joy_stable[0] = s_joy_stable[1] = s_joy_stable[2] = s_joy_stable[3] = 0;
    s_joy_held[0] = s_joy_held[1] = s_joy_held[2] = s_joy_held[3] = 0;
    s_joy_rep = 0;
    s_joy_named = 0;                      /* directions wait for a fire press */
    s_joy_clear = 0;
    s_btn1_latch = s_btn2_latch = 0;
    POTGO = 0xFF00;
    keyboard_open();
#endif
}

#ifdef TARGET_AMIGA
void input_disk_busy(int busy)
{
    s_input_ready = (u8)(!busy && s_input_req != NULL);
}
#endif

void input_shutdown(void)
{
#ifdef TARGET_AMIGA
    if (s_input_req == NULL) return;
    s_input_ready = 0;
    keyboard_command(IND_REMHANDLER);
    CloseDevice((struct IORequest *)s_input_req);
    DeleteIORequest(s_input_req);
    DeleteMsgPort(s_input_port);
    s_input_req = NULL;
    s_input_port = NULL;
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
    /* Buttons (CIA-A PRA, active low): bit 6 = port 1 (the mouse's click),
     * bit 7 = port 2 (the joystick's fire).  Either one is FIRE; only the
     * port-1 click arms the mouse's game effects. */
    pra = CIAA_PRA;
    b1 = (UBYTE)((pra & 0x40) == 0);
    b2 = (UBYTE)((pra & 0x80) == 0);
    /* Fold in any press edges the VERTB server latched while the main loop
     * was busy (long repaint / compose / floppy load): a click released
     * before this sample still registers as one fire pulse.  The latch is
     * sticky - held across samples until a 25 Hz resolve has consumed it -
     * because sampling runs at 50 Hz and a single-sample pulse could land
     * on a tick-less frame and be overwritten before anyone looked.  See
     * the g_vbl_btn_edges note in renderer.c. */
    {
        extern volatile UBYTE g_vbl_btn_edges;
        UBYTE latched = g_vbl_btn_edges;
        g_vbl_btn_edges = 0;
        s_btn1_latch = (u8)(s_btn1_latch | (latched & 1));
        s_btn2_latch = (u8)(s_btn2_latch | ((latched >> 1) & 1));
        b1 = (UBYTE)(b1 || s_btn1_latch);
        b2 = (UBYTE)(b2 || s_btn2_latch);
    }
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
        if (s_mouse_named && g_game.state == GS_ACTION) {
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
    if (g_game.state != GS_ACTION) s_mouse_ax = s_mouse_ay = 0;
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
    /* THE POINTER NOW POINTS.  point_valid was written 0 at init and never
     * set by anything, so the hardware arrow the player sees had no
     * connection to the tile cursor orders actually target - you aimed with
     * one thing and selected with another.  When the arrow is over the map
     * viewport AND has moved this frame, it names the tile under it.  Only
     * on real motion, so a parked mouse never fights the arrow keys (and the
     * host build's fixed pointer never selects anything, keeping the tests
     * deterministic). */
    {
        static int s_pp_x = -9999, s_pp_y = -9999;
        int px = s_ptr_px, py = s_ptr_py;
        if ((b1 || px != s_pp_x || py != s_pp_y) &&
            px >= VIEW_X && px < VIEW_X + VIEW_W &&
            py >= VIEW_Y && py < VIEW_Y + VIEW_H) {
            int tx = (int)g_game.cam_tx + (px - VIEW_X) / TILE_SIZE;
            int ty = (int)g_game.cam_ty + (py - VIEW_Y) / TILE_SIZE;
            if (tx >= 0 && ty >= 0 &&
                tx < (int)g_game.map_w && ty < (int)g_game.map_h) {
                s_raw.point_valid = 1;
                s_raw.point_tx = (u8)tx;
                s_raw.point_ty = (u8)ty;
            }
        }
        s_pp_x = px; s_pp_y = py;
    }
    s_raw.mouse = b1;
    s_raw.fire = (u8)(b1 || b2);
    /* Second buttons (active low on the pot lines).  The mouse's right button
     * is CANCEL - the standard Amiga idiom, and the thing that lets a mouse
     * player answer HOLD on the VAN MADE modal or back out of a screen.  A
     * joystick's second button opens the ORDER MENU, so a stick can reach all
     * eleven orders instead of just MOVE. */
    {
        UWORD pot = POTINP;
        s_raw.esc = (u8)((pot & 0x0400) == 0);      /* port 1 RMB  -> cancel */
        s_raw.tab = (u8)((pot & 0x4000) == 0);      /* port 2 btn2 -> orders */
    }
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
     * only direct control reads it. The van uses absolute coordinates, so a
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
    out->click       = (u8)(out->confirm && s_raw.mouse);
    out->click_x     = (u16)input_pointer_x();
    out->click_y     = (u8)input_pointer_y();
    out->rush_key    = 0;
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
    if (s_key_rush)    { out->rush_key = 1; s_key_rush = 0; }
    if (s_key_pause)   { out->pause_key   = 1; s_key_pause   = 0; }
    if (s_key_rec)     { out->rec_toggle  = 1; s_key_rec     = 0; }
    if (s_key_mark)    { out->mark_key    = 1; s_key_mark    = 0; }
    if (s_key_power)   { out->power_key   = 1; s_key_power   = 0; }
    if (s_key_chan)    { out->chan_sel    = s_key_chan; s_key_chan = 0; }
    if (s_key_cmd != CMD_NONE) { out->hotcmd = s_key_cmd; s_key_cmd = CMD_NONE; }
#endif
    out->point_valid = s_raw.point_valid;
    s_raw.point_valid = 0;              /* one-shot: consumed by this tick */
    out->point_tx    = s_raw.point_tx;
    out->point_ty    = s_raw.point_ty;

#ifdef TARGET_AMIGA
    /* This resolve saw the (possibly latch-held) fire level: the sticky
     * button latches are consumed - a real held button keeps fire up via
     * the level itself. */
    s_btn1_latch = s_btn2_latch = 0;
#endif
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
