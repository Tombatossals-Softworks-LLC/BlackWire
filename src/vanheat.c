/*
 * vanheat.c - Van heat and the relocation blackout (PORTABLE).
 *
 * The van as a piece on the board (Director's Cut doc 02 s3).  Deterministic
 * and clock-driven: heat is a plain accumulator, so the headless sim and the
 * tests see exactly what a player would.  Nothing here touches hardware; the
 * renderer draws the meter, the banner, and the dark monitors from these
 * queries.
 */
#include "vanheat.h"
#include "wire.h"
#include "audio.h"
#include "ai_guard.h"     /* alarm_raise() - being made bumps the building */

static u8  s_heat;
static u8  s_made;         /* a HOLD/RELOCATE choice is pending             */
static u8  s_rearm;        /* heat must reach this before the next "made"   */
static u16 s_blackout;     /* ticks of blackout remaining (0 = console up)  */
static u16 s_hold_ticks;     /* a hold at the heat ceiling buys time */
static u16 s_ambient;      /* sub-second accumulator for the parked baseline */

void vanheat_reset(void)
{
    s_heat = 0;
    s_made = 0;
    s_rearm = VANHEAT_MADE_AT;
    s_blackout = 0;
    s_hold_ticks = 0;
    s_ambient = 0;
}

void vanheat_start(void)
{
    vanheat_reset();
}

void vanheat_add(u8 amount)
{
    int h;
    if (s_blackout > 0) {
        return;                     /* the van is dark and moving: no heat */
    }
    h = (int)s_heat + (int)amount;
    s_heat = (u8)BW_MIN(h, METER_MAX);
}

/* A lookout makes the van: the building's suspicion jumps and the handler
 * owes a decision. */
static void vanheat_make(void)
{
    s_made = 1;
    alarm_raise(30);                /* they are looking harder now */
    audio_sfx(SFX_SUSPICION_RISE);
    bw_radio("VAN MADE. HOLD OR RELOCATE.");
}

void vanheat_step(void)
{
    /* Blackout: the console is down; count it out, then come back up. */
    if (s_blackout > 0) {
        s_blackout--;
        if (s_blackout == 0) {
            bw_radio("RELOCATED. EYES BACK ON HIM.");
            audio_sfx(SFX_RADIO_CLICK);
        }
        return;                     /* no heat accrues while dark */
    }
    if (s_made) {
        return;                     /* frozen on the handler's decision */
    }

    /* Ambient: the wire radiates while it records, and a parked van is a
     * parked van.  ~+2/sec recording, ~+1 every 3 s just sitting there. */
    s_ambient++;
    if (wire_recording()) {
        if ((s_ambient % (TICKS_PER_SEC / 2)) == 0) {
            vanheat_add(1);
        }
    }
    if (s_ambient >= 3 * TICKS_PER_SEC) {
        s_ambient = 0;
        vanheat_add(1);
    }

    if (s_hold_ticks) { s_hold_ticks--; return; }
    if (s_heat >= s_rearm && s_heat >= VANHEAT_MADE_AT) {
        vanheat_make();
    }
}

void vanheat_hold(void)
{
    if (!s_made) {
        return;
    }
    s_made = 0;
    /* Coverage kept, but they keep watching and the heat keeps its climb.
     * Re-arm a little higher so the choice does not machine-gun. */
    if (s_heat > METER_MAX - VANHEAT_REARM) s_hold_ticks = 15 * TICKS_PER_SEC;
    s_rearm = (u8)BW_MIN(METER_MAX, (int)s_heat + VANHEAT_REARM);
    bw_log("Holding position. Keep it tight.");
}

void vanheat_relocate(void)
{
    if (!s_made) {
        return;
    }
    s_made = 0;
    s_blackout = (u16)(BLACKOUT_SECONDS * TICKS_PER_SEC);
    s_heat = (u8)(s_heat / 3);       /* a new spot cools the van right down */
    s_rearm = VANHEAT_MADE_AT;
    s_ambient = 0;
    /* Pull the plug on the wire: the receiver is moving.  Anything the meet
     * says while we are dark is gone. */
    if (wire_recording()) {
        wire_toggle_rec();
    }
    audio_sfx(SFX_TAPE_REWIND);
    bw_radio("GOING DARK. RELOCATING THE VAN.");
}

u8  vanheat_level(void)     { return s_heat; }
int vanheat_made(void)      { return s_made; }
int vanheat_blackout(void)  { return s_blackout > 0; }

u16 vanheat_blackout_left(void)
{
    return (u16)((s_blackout + TICKS_PER_SEC - 1) / TICKS_PER_SEC);
}

int vanheat_locked(void)
{
    return s_made || s_blackout > 0;
}
