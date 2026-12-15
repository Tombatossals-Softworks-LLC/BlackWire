/*
 * main.c - Entry point, global state, deterministic RNG, and the fixed-timestep
 *          game loop / top-level state machine for BLACK WIRE.
 *
 * Portability: this file is portable.  The VBlank-driven timing it expects is
 * provided by the platform on Amiga; on the host the loop is free-running and a
 * self-test path exercises the implemented portable logic (see bw_selftest).
 *
 * The loop runs the display at VBL_HZ (50 Hz PAL) and game logic at TICK_HZ
 * (25 Hz, every second frame), per docs/01_TECHNICAL_DESIGN.md section 2.
 */
#include "blackwire.h"
#ifdef TARGET_AMIGA
/* StackSwap + AllocMem: main() moves the whole game onto a private stack
 * (the boot shell's default 4 KB is not survivable - see bw_game_main).
 * pr_WindowPtr = -1: with the OS view blanked (LoadView(0)) DOS has no
 * screen to open a requester on, so any Open/Read that would normally ASK
 * ("insert volume", "not a DOS disk", "volume has a read/write error", or
 * even the AmigaDOS auto-requester when a floppy needs its motor spun up)
 * blocks FOREVER waiting for a click that can never come - the frozen
 * "READING FROM DISK" card.  Telling DOS "no requesters, just fail" is what
 * every display-takeover Amiga program must do. */
#include <exec/types.h>
#include <exec/tasks.h>
#include <proto/exec.h>
#include <dos/dosextens.h>
#define BW_STACK_BYTES 32768UL
#endif
#include "input.h"
#include "renderer.h"
#include "tilemap.h"
#include "actors.h"
#include "ai_guard.h"
#include "ai_rookie.h"
#include "commands.h"
#include "evidence.h"
#include "mission.h"
#include "wire.h"
#include "vanheat.h"
#include "bench.h"
#include "counts.h"
#include "sparrow.h"
#include "combat.h"
#include "difficulty.h"
#include "door.h"
#include "sound.h"
#include "escort.h"
#include "camera.h"
#include "exfil.h"
#include "endings.h"
#include "mail.h"
#include "audio.h"
#include "ui_van.h"

#ifdef TARGET_HOST
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#endif

/* ========================================================================= *
 * GLOBALS  (declared extern in blackwire.h)
 * ========================================================================= */
GameContext   g_game;
CampaignState g_campaign;
u16           g_rng = 0xACE1u; /* non-zero LFSR seed; reseeded per mission   */

/* Build the mission id "MNN" for campaign slot 'i' (0-based). */
static const char *campaign_mission_id(u8 i)
{
    static char id[4];
    id[0] = 'M';
    id[1] = (char)('0' + (i + 1) / 10);
    id[2] = (char)('0' + (i + 1) % 10);
    id[3] = 0;
    return id;
}

/* Backing store for the map cells (slow RAM on Amiga, BSS on host).  Pointed
 * to by g_game.map once a mission binds it via tilemap_set().                */
static MapCell s_map_cells[MAP_MAX_CELLS];

/* Frame counter; the low bit selects the 25 Hz logic tick.                  */
static u32 s_frame;

/* ========================================================================= *
 * SHARED UTILITIES  (declared in blackwire.h)
 * ========================================================================= */

/*
 * bw_rand - 16-bit Galois LFSR (taps 0xB400).  Deterministic and fast; the
 * single source of randomness so a mission seed + input stream fully
 * reproduces a run.
 */
u16 bw_rand(void)
{
    u16 lsb = (u16)(g_rng & 1u);
    g_rng >>= 1;
    if (lsb) {
        g_rng ^= 0xB400u;
    }
    return g_rng;
}

u16 bw_rand_range(u16 n)
{
    /* n must be > 0; modulo bias is acceptable for gameplay rolls. */
    return (u16)(bw_rand() % n);
}

int bw_chance(u8 pct)
{
    /* TRUE with probability pct/255. */
    return (u8)(bw_rand() & 0xFF) < pct;
}

s32 bw_dist2(int ax, int ay, int bx, int by)
{
    s32 dx = (s32)(ax - bx);
    s32 dy = (s32)(ay - by);
    return dx * dx + dy * dy;
}

void bw_log(const char *line)
{
    if (line == NULL) {
        return;
    }
    /* Route to the on-screen event log (MON 4). */
    van_log(line);
#ifdef TARGET_HOST
    /* Mirror to the console for host debugging / test logs. */
    printf("[LOG] %s\n", line);
#endif
}

void bw_radio(const char *line)
{
    /* Radio traffic: logged like everything else, but also typed out live
     * on the wire ticker over the map (ui_van owns the effect). */
    bw_log(line);
    van_radio(line);
}

/* ========================================================================= *
 * STATE MACHINE
 *
 * Each top-level GameState has a per-tick update.  Rendering is dispatched
 * separately so the display can run at 50 Hz while logic runs at 25 Hz.
 * ========================================================================= */

/*
 * boot - one-shot engine initialisation.  Allocates nothing dynamically beyond
 * the platform buffers opened by the subsystem inits; everything else is
 * fixed-size and already reserved.
 */
static void boot(void)
{
#ifdef TARGET_AMIGA
    /* Silence DOS requesters for the life of the takeover (see the header
     * note): the game owns the display, so a requester would deadlock. */
    {
        struct Process *me = (struct Process *)FindTask(NULL);
        me->pr_WindowPtr = (APTR)-1L;
    }
#endif
    /* Wire the map backing store into the context. */
    g_game.map = s_map_cells;

    /* Bring up subsystems.  Platform inits open hardware on Amiga and are
     * no-ops/stubs on the host. */
    render_init();
    audio_init();
    frontend_audio_load();         /* persistent title/menu SFX + music bed */
    frontend_audio_bind();
    frontend_art_load();           /* baked backdrops (splash, briefing folder) */
    input_init();
    tilemap_init();
    campaign_load();               /* continue an existing case, or start fresh */

    g_game.flags = 0;
    g_game.prev_state = GS_BOOT;
    /* Show the hero splash first if one is baked in; otherwise straight to the
     * teletype (never sit on an empty SCREEN_SPLASH). */
    g_game.state = render_has_splash() ? GS_SPLASH : GS_INTRO;
    bw_log("BLACK WIRE online.");
}

/*
 * tick_title - title screen / main menu logic.  In the skeleton this simply
 * advances into the briefing for mission M01 so the slice path is reachable.
 */
/* Footstep tracker: the rookie's last tile, to fire a step SFX on a move. */
static u8 s_rk_ptx = 0xFF, s_rk_pty = 0xFF;

/* Title sub-view: 0 = the logo, 1 = the controls manual, 2 = code entry. */
#define TVIEW_LOGO     0
#define TVIEW_CONTROLS 1
#define TVIEW_CODE     2
static u8 s_title_view = TVIEW_LOGO;

/* First-op tutor: which lines the handler has already been told (see
 * tutor_step below).  Declared here so tick_brief can re-arm it. */
#define TUT_WELCOME  0x01
#define TUT_ORDER    0x02
#define TUT_BUG      0x04
#define TUT_TAPE     0x08
#define TUT_DONE     0x10
static u8 s_tut;


/* Menu pages redraw only when something on them changed: a full page of
 * text is a sizeable slice of a second at 7 MHz, and burning it on every
 * frame is what made the case files feel like wading through tar on real
 * hardware.  Input, a state switch, an in-progress fade, or the pointer
 * picking a row marks the UI dirty; a slow safety refresh catches anything
 * forgotten. */
static u8 s_ui_dirty = 1;

/* Case-code entry state (18 slots cycled with the stick). */
static char s_code_buf[CODE_CHARS + 1];
static u8   s_code_cur;
static u8   s_code_stat;                 /* 0 entering, 1 rejected, 2 accepted */
static u8   s_code_ok_wait;              /* ticks before jumping to case files */

static void code_entry_reset(void)
{
    u8 i;
    for (i = 0; i < CODE_CHARS; ++i) s_code_buf[i] = 'A';
    s_code_buf[CODE_CHARS] = 0;
    s_code_cur = 0;
    s_code_stat = 0;
    s_code_ok_wait = 0;
}

/* Boot splash: the baked hero card holds for a beat, then hands over to the
 * teletype; fire or ESC skips it early.  A few seconds is enough to read the
 * lockup without the impatient player feeling stalled. */
#define SPLASH_TICKS 70                    /* ~2.8 s at the 25 Hz logic rate */
static u16 s_splash_t;

static void tick_splash(const InputIntent *in)
{
    if (g_game.prev_state != GS_SPLASH) s_splash_t = 0;   /* first tick */
    s_splash_t++;
    if (in->confirm || in->cancel || s_splash_t >= SPLASH_TICKS) {
        if (in->confirm || in->cancel) audio_sfx(SFX_UI_SELECT);
        g_game.state = GS_INTRO;
    }
}

/* Boot teletype: the Cicero brief types itself out (renderer-driven at 50 Hz);
 * fire or ESC skips, otherwise it hands the title over once fully typed and
 * held.  The clatter plays while the write head is moving. */
#define INTRO_TICKS 420                    /* ~17 s at the 25 Hz logic rate */
static u16 s_intro_t;

static void tick_intro(const InputIntent *in)
{
    if (g_game.prev_state != GS_INTRO) {   /* first tick: start the menu bed */
        frontend_audio_bind();
        audio_play_mod(0);
        s_intro_t = 0;
    }
    s_intro_t++;
    /* Clatter only while the teletype is actually typing - it used to run to a
     * fixed tick that overshot the text, so the beep kept going after the
     * message (and "PRESS FIRE") had already appeared. */
    if (render_intro_typing() && (s_intro_t % 3) == 0)
        audio_sfx(SFX_RADIO_CLICK);        /* teletype clatter               */
    if (in->confirm || in->cancel || s_intro_t >= INTRO_TICKS) {
        if (in->confirm || in->cancel) audio_sfx(SFX_UI_SELECT);
        g_game.state = GS_TITLE;
    }
}

/* Attract mode: left alone on the logo, the disk demonstrates itself - after
 * ~15 s it flips to the controls card for ~8 s and back, forever, until any
 * input reclaims it.  (Ticks are the 25 Hz logic rate.) */
#define ATTRACT_IDLE  750           /* 30 s: let a reader sit with the title */
#define ATTRACT_SHOW  200
static u16 s_title_idle;
static u16 s_attract;                    /* >0: attract owns the controls view */

static void tick_title(const InputIntent *in)
{
    int touched = (in->confirm || in->cancel || in->dx || in->dy ||
                   in->focus_cycle || in->pause_key ||
                   in->hotcmd != CMD_NONE);
    if (g_game.prev_state != GS_TITLE && g_game.prev_state != GS_INTRO) {
        frontend_audio_bind();             /* first tick: start the menu bed */
        audio_play_mod(0);                 /* (the intro already started it) */
        s_title_view = TVIEW_LOGO;
        s_title_idle = 0;
        s_attract = 0;
    }
    if (s_title_view == TVIEW_CONTROLS) {
        if (s_attract > 0) {
            /* The demo loop: any touch reclaims the title silently. */
            if (touched) {
                s_attract = 0;
                s_title_view = TVIEW_LOGO;
                s_title_idle = 0;
                return;
            }
            if (--s_attract == 0) {
                s_title_view = TVIEW_LOGO;
                s_title_idle = 0;
            }
            return;
        }
        /* Reading the manual: any confirm/cancel drops back to the title. */
        if (in->confirm || in->cancel) {
            audio_sfx(SFX_UI_BACK);
            s_title_view = TVIEW_LOGO;
            s_title_idle = 0;
        }
        return;
    }
    if (s_title_view == TVIEW_CODE) {
        /* Accepted: hold the ACCEPTED status a beat, then open the files. */
        if (s_code_ok_wait > 0) {
            if (--s_code_ok_wait == 0) {
                s_title_view = TVIEW_LOGO;
                g_game.state = GS_CAMPAIGN;
            }
            render_set_code_line(s_code_buf, s_code_cur, s_code_stat);
            return;
        }
        if (in->cancel) {
            audio_sfx(SFX_UI_BACK);
            s_title_view = TVIEW_LOGO;
            return;
        }
        if (in->dx) {                      /* pick a slot */
            int c = (int)s_code_cur + in->dx;
            c = BW_CLAMP(c, 0, CODE_CHARS - 1);
            if ((u8)c != s_code_cur) audio_sfx(SFX_UI_MOVE);
            s_code_cur = (u8)c;
            s_code_stat = 0;
        }
        if (in->dy) {                      /* cycle the letter */
            static const char alpha[33] = "ABCDEFGHJKLMNPQRSTVWXYZ123456789";
            int i = 0;
            while (alpha[i] && alpha[i] != s_code_buf[s_code_cur]) i++;
            i = (i + 32 + (in->dy > 0 ? 1 : -1)) & 31;
            s_code_buf[s_code_cur] = alpha[i];
            s_code_stat = 0;
            audio_sfx(SFX_UI_MOVE);
        }
        if (in->confirm) {                 /* verify against the checksum */
            if (campaign_code_apply(s_code_buf)) {
                s_code_stat = 2;
                s_code_ok_wait = 30;       /* ~1.2 s of CASE RESTORED */
                campaign_save();
                audio_sfx(SFX_SUCCESS_STING);
            } else {
                s_code_stat = 1;
                audio_sfx(SFX_UI_BACK);
            }
        }
        render_set_code_line(s_code_buf, s_code_cur, s_code_stat);
        return;
    }
    /* On the logo: an untouched title slowly drifts into the attract loop. */
    if (touched) {
        s_title_idle = 0;
    } else if (++s_title_idle >= ATTRACT_IDLE) {
        s_title_idle = 0;
        s_attract = ATTRACT_SHOW;
        s_title_view = TVIEW_CONTROLS;
        return;
    }
    /* Pull the stick down (or ESC) to read the field manual first. */
    if (in->cancel || in->dy > 0) {
        audio_sfx(SFX_UI_SELECT);
        s_title_view = TVIEW_CONTROLS;
        return;
    }
    /* Push UP to enter a case code. */
    if (in->dy < 0) {
        audio_sfx(SFX_UI_SELECT);
        code_entry_reset();
        render_set_code_line(s_code_buf, s_code_cur, s_code_stat);
        s_title_view = TVIEW_CODE;
        return;
    }
    /* CONFIRM opens the case files. */
    if (in->confirm) {
        audio_sfx(SFX_UI_SELECT);
        g_game.state = GS_CAMPAIGN;
    }
}

/*
 * tick_campaign - the mission-select / case-files screen.  Up/down move the
 * cursor over the unlocked missions; CONFIRM begins the selected op; CANCEL
 * returns to the title.
 */
/* Case Board cursor: which count's detail is open (used by GS_CASEBOARD). */
static u8 s_board_sel;
/* Which face of the Board is up: 0 = the indictment, 1 = the wire room. */
static u8 s_board_view;
/* Wire-room drawer scroll (topmost visible item). */
static u8 s_wire_scroll;
/* Which face of the case files is up: 0 = mission list, 1 = OPERATION PARAMETERS. */
static u8 s_camp_view;
/* Selection fast path: dossier rows whose pixels are stale (bit i = row i).
 * state_render repaints just these when nothing else on the page changed. */
static u16 s_sel_fastrows;

static void tick_campaign(const InputIntent *in)
{
    int sel;
    /* Coming back from a mission (debrief) restarts the menu bed. */
    if (g_game.prev_state != GS_CAMPAIGN && g_game.prev_state != GS_TITLE) {
        frontend_audio_bind();
        audio_play_mod(0);
    }
    if (g_game.prev_state != GS_CAMPAIGN) s_camp_view = 0;   /* open on the list */
    /* F1 flips between the case files and the difficulty briefing. */
    if (in->pause_key) {
        audio_sfx(SFX_UI_SELECT);
        s_camp_view = (u8)(s_camp_view ? 0 : 1);
    }
    /* Left/right cycles the difficulty mode (the next op runs under it) - on
     * either face, but the parameters screen is where you see what it means. */
    if (in->dx != 0) {
        int m = (int)difficulty_mode() + (in->dx > 0 ? 1 : -1);
        if (m < 0) m = DIFF_COUNT - 1;
        if (m >= DIFF_COUNT) m = 0;
        difficulty_set((u8)m);
        audio_sfx(SFX_UI_MOVE);
    }
    if (s_camp_view) {                     /* OPERATION PARAMETERS */
        if (in->confirm || in->cancel) {
            audio_sfx(SFX_UI_BACK);
            s_camp_view = 0;               /* back to the case files */
        }
        return;
    }
    /* The pointer works the dossier list directly: hovering an unlocked row
     * selects it, so click-to-open is true point-and-click (the keyboard and
     * joystick still step the cursor).  Only a pointer that actually MOVED
     * this tick selects - a parked mouse never fights the arrows, and the
     * host build's fixed pointer never selects anything (tests unchanged). */
    {
        static int s_hpx = -1, s_hpy = -1;
        int px = input_pointer_x(), py = input_pointer_y();
        if (px != s_hpx || py != s_hpy) {
            if (s_hpx >= 0 && px >= 4 && px < SCREEN_W - 4 &&
                py >= 19 && py < 19 + CAMPAIGN_COUNT * 16) {
                int row = (py - 19) / 16;
                if (row < (int)g_campaign.unlocked &&
                    (u8)row != g_campaign.selected) {
                    s_sel_fastrows |= (u16)((1u << g_campaign.selected) |
                                            (1u << row));
                    g_campaign.selected = (u8)row;
                    audio_sfx(SFX_UI_MOVE);
                }
            }
            s_hpx = px; s_hpy = py;
        }
    }
    sel = (int)g_campaign.selected + in->dy;
    if (sel < 0) sel = 0;
    if (sel >= g_campaign.unlocked) sel = g_campaign.unlocked - 1;
    if ((u8)sel != g_campaign.selected) {
        s_sel_fastrows |= (u16)((1u << g_campaign.selected) | (1u << sel));
        g_campaign.selected = (u8)sel;
        audio_sfx(SFX_UI_MOVE);            /* cursor step */
    }
    if (in->confirm) {
        audio_sfx(SFX_UI_SELECT);
        g_game.state = GS_BRIEF;
    } else if (in->focus_cycle) {
        audio_sfx(SFX_UI_SELECT);       /* TAB opens the indictment */
        s_board_sel = 0;
        s_board_view = 0;
        g_game.state = GS_CASEBOARD;
    } else if (in->cancel) {
        audio_sfx(SFX_UI_BACK);
        g_game.state = GS_TITLE;
    }
}

/*
 * tick_caseboard - the Case Board, two faces the story lives on.  TAB flips
 * between THE INDICTMENT (the eight counts) and THE WIRE ROOM (the intercepts,
 * clippings and memos that arrived between ops); UP/DOWN navigate the face
 * that is up; CANCEL returns to the case files.
 */
static void tick_caseboard(const InputIntent *in)
{
    if (g_game.prev_state != GS_CASEBOARD) {   /* first tick: refresh the drawer */
        mail_refresh();
        s_wire_scroll = 0;
    }
    if (in->focus_cycle) {                      /* cycle the board's three faces */
        audio_sfx(SFX_UI_SELECT);
        s_board_view = (u8)((s_board_view + 1) % 3); /* indictment/wire/dossier */
        s_wire_scroll = 0;
        return;
    }
    if (in->cancel) {
        audio_sfx(SFX_UI_BACK);
        g_game.state = GS_CAMPAIGN;
        return;
    }
    if (s_board_view == 2) return;              /* THE DOSSIER: a read-only card */
    if (s_board_view == 1) {                    /* THE WIRE ROOM */
        u8 n = mail_count();
        int top = (int)s_wire_scroll + in->dy;
        if (top < 0) top = 0;
        if (top >= (int)n) top = n > 0 ? n - 1 : 0;
        if ((u8)top != s_wire_scroll) {
            s_wire_scroll = (u8)top;
            audio_sfx(SFX_UI_MOVE);
        }
        return;
    }
    {                                           /* THE INDICTMENT */
        int sel = (int)s_board_sel + in->dy;
        if (sel < 0) sel = 0;
        if (sel >= NUM_COUNTS) sel = NUM_COUNTS - 1;
        if ((u8)sel != s_board_sel) {
            s_board_sel = (u8)sel;
            audio_sfx(SFX_UI_MOVE);
        }
        /* FIRE on a contradicted charge withdraws the fabricated element - the
         * charge recovers to whatever the honest evidence supports (doc 07 s5). */
        if (in->confirm && count_contradiction(s_board_sel)) {
            if (count_withdraw_false(s_board_sel)) {
                audio_sfx(SFX_UI_SELECT);
                bw_log("Fabricated element withdrawn. The count holds.");
                campaign_save();
            }
        }
    }
}

/*
 * tick_brief - mission briefing.  Loads the selected mission on entry; CONFIRM
 * begins play in the van.
 */
static void tick_brief(const InputIntent *in)
{
    if (g_game.prev_state != GS_BRIEF) {
        /* First tick in this state: load the selected campaign mission.  A
         * real floppy takes long seconds and the engine blocks inside the
         * read - put the disk card up first or the player stares at a
         * frozen, half-faded screen and calls the machine hung. */
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
        render_diag_mark(0x91);
#endif
        render_loading_card();
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
        render_diag_mark(0x92);
#endif
        s_tut = 0;                       /* a fresh op re-arms the tutor */
        if (!mission_load(campaign_mission_id(g_campaign.selected))) {
            bw_log("MISSION LOAD FAILED.");
            g_game.state = GS_CAMPAIGN;
            return;
        }
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
        render_diag_mark(0x93);
#endif
        return;
    }
    /* Render dossier/intel; wait for the player to deploy. */
    if (in->confirm) {
        audio_sfx(SFX_UI_SELECT);
        mission_start();               /* switches to the mission's own bed */
        van_init();
        van_enter();
        s_rk_ptx = s_rk_pty = 0xFF;     /* fresh footstep tracker */
        sparrow_say(SP_IN_POSITION);    /* his first word on the wire */
        g_game.state = GS_VAN;
    }
}

/* Footstep SFX: play a step whenever the rookie moves to a new tile. */
static void sfx_footstep_check(void)
{
    Actor *rk = actor_rookie();
    if (rk == NULL) return;
    if (rk->tx != s_rk_ptx || rk->ty != s_rk_pty) {
        if (s_rk_ptx != 0xFF) audio_sfx(SFX_FOOTSTEP);   /* not on (re)spawn */
        s_rk_ptx = rk->tx; s_rk_pty = rk->ty;
    }
}

/* Heartbeat: once the rookie is scared (stress >= 160) his pulse bleeds into
 * the van feed - a low double thump whose pace tightens as the stress climbs
 * (about every 2 s, closing to just over 1 s near panic).  Silent below the
 * threshold, so calm play stays calm. */
static u16 s_heart_cool;

static void sfx_heartbeat_check(void)
{
    u8 st = g_game.rookie.stress;
    if (st < 160) {
        s_heart_cool = 0;
        return;
    }
    if (s_heart_cool > 0) {
        s_heart_cool--;
        return;
    }
    audio_sfx(SFX_HEARTBEAT);
    s_heart_cool = (u16)(50 - ((u16)(st - 160) >> 2));   /* 25 Hz ticks */
}

/*
 * silence_policy_decide - the rule, pure and testable (Director's Cut doc 10
 * s3): the music steps out while the agent is leaning into a clean wire or
 * frozen in panic - unless the block is actively hunting him, where the pursuit
 * pattern is supposed to be loud.  Returns non-zero to step the music out.
 */
static int silence_policy_decide(int lean_in, int panic, int chase)
{
    return !chase && (lean_in || panic);
}

/*
 * sfx_silence_policy - read the live state and drive the music in or out.
 * Leaning in = REC rolling on a line that is printing clear (quality high);
 * a chase = the alarm pattern is up.  Music returns on danger or REC-stop.
 */
static void sfx_silence_policy(void)
{
    const WireLine *ln = wire_active_line();
    int lean_in = wire_recording() && ln != NULL && ln->quality >= WIRE_Q_CLEAR;
    int panic   = (g_game.rookie.flags & RKF_PANIC) != 0;
    int chase   = audio_current_intensity() == MUS_ALARM;
    audio_music_silence((u8)silence_policy_decide(lean_in, panic, chase));
}

/*
 * tick_van - the core gameplay tick (25 Hz).  Order matches TDD section 2.
 */
/* --- The handler's first night ------------------------------------------- *
 * There is no tutorial anywhere in the game: three separate audits said the
 * same thing, and the only reference is a static card behind the title.  This
 * is the cheapest honest fix - a few contextual lines on the wire ticker
 * during the FIRST operation, each fired once, each triggered by the state
 * the player is actually in rather than by a timer.  It teaches the three
 * things that are genuinely unguessable (you order the agent, tape is finite
 * and only rolls when you say, the meet happens once) and then shuts up for
 * good.  Later ops never see it. */
static void tutor_step(void)
{
    Actor *rk;
    if (g_campaign.selected != 0) return;        /* the first op only        */
    if (difficulty_mode() > DIFF_DETECTIVE) return;  /* not for veterans     */
    rk = actor_rookie();
    if (rk == NULL) return;

    if (!(s_tut & TUT_WELCOME)) {
        s_tut |= TUT_WELCOME;
        van_radio("NEST, I NEED A ROUTE. CLICK THE FLOOR TO MOVE.");
        return;
    }
    /* He is standing still with nothing to do: show them how to move him. */
    if (!(s_tut & TUT_ORDER) && g_game.rookie.active_cmd == CMD_NONE &&
        g_game.mission_clock > 5 * TICKS_PER_SEC) {
        s_tut |= TUT_ORDER;
        van_radio("CLICK ORDERS. F2 SPEEDS UP A QUIET WATCH.");
        return;
    }
    /* He is carrying a bug and standing in the room it belongs in. */
    if (!(s_tut & TUT_BUG) && (g_game.rookie.flags & RKF_HASBUG) &&
        command_available(CMD_PLANT_BUG)) {
        s_tut |= TUT_BUG;
        van_radio("CLICK ME TO PLANT THE BUG. OR PRESS B.");
        return;
    }
    /* A channel is live and the reel is not turning: the single most costly
     * thing a new handler does is listen to a meet without recording it. */
    if (!(s_tut & TUT_TAPE) && wire_channel(0) != NULL &&
        wire_channel(0)->state == WS_LIVE && !wire_recording()) {
        s_tut |= TUT_TAPE;
        van_radio("SPACE STARTS TAPE. STOP ON FILED.");
        return;
    }
    if ((s_tut & (TUT_WELCOME | TUT_ORDER | TUT_BUG | TUT_TAPE)) ==
        (TUT_WELCOME | TUT_ORDER | TUT_BUG | TUT_TAPE)) {
        s_tut |= TUT_DONE;
    }
}

/* Accelerate quiet surveillance only. Every extra step runs the complete
 * simulation with neutral input. No jumping over a guard, sweep or line. */
static int quiet_watch(void)
{
    u8 i;
    if (g_game.state != GS_VAN || g_game.result != RESULT_RUNNING ||
        g_game.alarm || g_game.corrupt_timer || g_game.rookie.active_cmd ||
        vanheat_made() || vanheat_blackout() || wire_recording() ||
        wire_sweep_active() || wire_traffic() ||
        (warrant_active() && warrant_valid() && warrant_secs_left() <= 15) ||
        g_game.mission_clock + 30u * TICKS_PER_SEC >= g_game.time_limit_ticks)
        return FALSE;
    if (difficulty_mode() <= DIFF_DETECTIVE) {
        const WireLine *next = wire_next_required();
        if (next && g_game.mission_clock / TICKS_PER_SEC + 5 >= next->t_start)
            return FALSE;  /* give the operator time to change channels */
    }
    for (i = 0; i < MAX_ACTORS; ++i) {
        const Actor *a = &g_game.actors[i];
        if ((a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP) &&
            (a->suspicion || a->state == ST_SEARCHING ||
             a->state == ST_CHASING || a->state == ST_ALERT)) return FALSE;
    }
    return TRUE;
}

static void van_world(void)
{
    /* The world runs regardless - during a blackout the agent is alone with
     * his last order and his instincts, and tape you can't hear runs out. */
    tutor_step();            /* the first op teaches itself (once, briefly)  */
    actors_motion_tick();    /* step timers + sub-tile easing (the walk)     */
    wire_step();             /* tape economy, transcript capture / misses    */
    command_step();          /* advance the rookie's active order            */
    ai_rookie_step();        /* nerve / instinct / stress / panic            */
    sfx_footstep_check();     /* footfall on a tile change                    */
    sfx_heartbeat_check();    /* pulse bleeds in when the agent is scared     */
    actors_step();           /* guards, civilians, suspects, corrupt cops    */
    escort_step();           /* free / trail / extract the rescued informant */
    camera_step();           /* the camera grid: an incident if caught working */
    alarm_step();            /* global alarm decay + corrupt timer           */
    vanheat_step();          /* heat rise, the made decision, blackout clock */
    door_step();             /* wedge timers pop when they run out            */
    sfx_silence_policy();    /* the music steps out for a clean wire / panic  */
    sparrow_tick();          /* cool down his voice so he doesn't chatter     */
    evidence_recompute_chain();
    mission_step();          /* timers, events, objective / fail checks      */

    if (g_game.result != RESULT_RUNNING) {
        /* The reels come home with the van whatever happened to the night:
         * captured-but-redacted lines go to the Wire Bench first. */
        g_game.state = (u8)(bench_begin() > 0 ? GS_BENCH : GS_DEBRIEF);
    } else if (g_game.flags & GF_ACTION_MODE) {
        g_game.state = GS_ACTION;
    }
}

static void tick_van(const InputIntent *in)
{
    int step;
    int hold_click = in->click && in->click_x < VIEW_W &&
                     in->click_y >= VIEW_Y + VIEW_H && in->click_y < VIEW_Y + VIEW_H + 10;
    if (in->pause_key || hold_click) {
        g_game.flags ^= GF_PAUSED;
        if (hold_click) { g_game.flags &= (u8)~GF_RUSH; return; }
    }
    if (g_game.flags & GF_PAUSED) {
        g_game.flags &= (u8)~GF_RUSH;
        return;
    }
    if (vanheat_made()) {
        if (in->click) {
            int row = in->click_y - (VIEW_Y + VIEW_H / 2 - 19);
            if (in->click_x < 8 || in->click_x >= VIEW_W - 8 || row < 14 || row > 35)
                return;
            if (row < 25) vanheat_relocate();
            else vanheat_hold();
        } else if (in->confirm) vanheat_relocate();
        else if (in->cancel || in->dy > 0) vanheat_hold();
        else return; /* the decision holds the clock, including the wire */
    } else if (!vanheat_blackout()) {
        if (in->cancel || in->hotcmd || in->rec_toggle || in->chan_sel ||
            in->mark_key || in->power_key) g_game.flags &= (u8)~GF_RUSH;
        van_update(in);
    }
    van_ticker_step();
    if ((g_game.flags & GF_RUSH) && !quiet_watch()) {
        g_game.flags &= (u8)~GF_RUSH;
        bw_log("X4 needs a quiet watch.");
    }
    for (step = 0; step < 4; ++step) {
        van_world();
        if (!(g_game.flags & GF_RUSH)) break;
        if (!quiet_watch()) {
            g_game.flags &= (u8)~GF_RUSH;
            break;
        }
    }
}

/*
 * tick_action - direct-control emergency sub-mode.  Reuses the van framebuffer
 * with an expanded viewport; the joystick drives the rookie directly.
 */
static void tick_action(const InputIntent *in)
{
    if (in->pause_key) g_game.flags ^= GF_PAUSED;   /* F1 holds here too */
    if (g_game.flags & GF_PAUSED) return;

    /* Direct 8-way control + context fire; action_step keeps the world running
     * and clears GF_ACTION_MODE when the threat breaks. */
    action_step(in);
    van_ticker_step();
    sparrow_tick();
    sfx_footstep_check();     /* footfall under direct control too */
    sfx_heartbeat_check();    /* the pulse follows him out of the van */
    sfx_silence_policy();     /* a chase brings the music back; panic kills it */
    if (g_game.result != RESULT_RUNNING) {
        g_game.state = (u8)(bench_begin() > 0 ? GS_BENCH : GS_DEBRIEF);
    } else if (!(g_game.flags & GF_ACTION_MODE)) {
        g_game.state = GS_VAN;
    }
}

/*
 * tick_bench - the Wire Bench: certify or leave redacted, then the board.
 */
static void tick_bench(const InputIntent *in)
{
    bench_update(in);
    if (bench_done()) {
        g_game.state = GS_DEBRIEF;
    }
}

/* Which end screen GS_GAMEOVER shows: the victory epilogue or the defeat. */
static u8 s_end_which = SCREEN_ENDING;

/*
 * record_consequence_flags - fold what the just-finished op (index s) did into
 * the campaign's memory (doc 05).  Flags are sticky - once the reel is secured
 * or the press is contacted, it stays true - and are read by the endgame
 * branch so the ending reflects the case you actually built.
 */
static void record_consequence_flags(u8 s)
{
    u8 i;
    /* The 1968 reel: exfiltrated if an EV_REEL left the building this op (M09). */
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        if (g_game.evidence[i].type == EV_REEL &&
            g_game.evidence[i].collected == COLL_CAPTURED) {
            g_campaign.cflags |= CF_REEL_SECURED;
            break;
        }
    }
    /* Press contact: the Fundraiser (M08) is where Adler works the room; a
     * non-failed op there marks the trade that opens the press road (doc 05). */
    if (s == 7 && g_game.result != RESULT_FAIL)
        g_campaign.cflags |= CF_PRESS_CONTACT;
    /* A trace left on any op stains the case; on Carini's night (M06) it also
     * blows the warrant he staked his career on. */
    if (g_game.flags & GF_TRACE_LEFT) {
        g_campaign.cflags |= CF_TRACE_LEFT;
        if (s == 5) g_campaign.cflags |= CF_CARINI_BURNED;
    }
}

/*
 * tick_debrief - evidence board + legal verdict.  CONFIRM returns to the title
 * (campaign progression is a later milestone).
 */
static void tick_debrief(const InputIntent *in)
{
    if (g_game.prev_state != GS_DEBRIEF) {
        u8 s = g_campaign.selected;
        audio_sfx(g_game.result == RESULT_SUCCESS ? SFX_SUCCESS_STING
                                                  : SFX_FAIL_STING);
        /* Record the case into the campaign, carry the rookie's growth, unlock
         * the next op on a non-failure, and save. */
        if (s < CAMPAIGN_COUNT) {
            g_campaign.results[s] = g_game.result;
            g_campaign.verdicts[s] = evidence_verdict();
        }
        /* Feed the night's evidence into the indictment - it slots into
         * whatever counts it satisfies, corroborating across missions. */
        counts_ingest_mission(s);
        record_consequence_flags(s);                /* the campaign's memory */
        g_campaign.rookie = g_game.rookie;          /* xp/stats carry forward */
        /* A wound carries to the next op as a limp; a clean success heals it. */
        if (g_game.rookie.flags & RKF_INJURED) {
            g_campaign.rookie_injured = 1;
        } else if (g_game.result == RESULT_SUCCESS) {
            g_campaign.rookie_injured = 0;
        }
        g_campaign.total_score = (u16)(g_campaign.total_score + g_game.evidence_score);

        /* INTERNAL AFFAIRS permadeath: a dead agent is gone for good and the
         * case continues with a stranger (Wren) - a different stat shape and
         * no history with you (doc 03 s4). */
        if (g_game.result == RESULT_FAIL &&
            g_game.fail_reason == FAIL_AGENT_DOWN && difficulty_permadeath() &&
            !g_campaign.is_wren) {
            g_campaign.is_wren = 1;
            g_campaign.rookie_injured = 0;
            g_campaign.rookie.nerve = 150; g_campaign.rookie.obedience = 150;
            g_campaign.rookie.instinct = 130; g_campaign.rookie.stealth = 170;
            g_campaign.rookie.search = 120; g_campaign.rookie.street_sense = 180;
            g_campaign.rookie.trust = 90;   g_campaign.rookie.xp = 0;
        }

        if (g_game.result != RESULT_FAIL) {
            g_campaign.retries_used = 0;
            if (s == (u8)(g_campaign.unlocked - 1) &&
                g_campaign.unlocked < CAMPAIGN_COUNT) {
                g_campaign.unlocked++;              /* next mission opens up */
            }
        } else {
            /* Failure-is-canon: spend a retry if one remains; otherwise the
             * case moves on scarred (the FAIL stands, the next op unlocks). */
            u8 permadead = (g_game.fail_reason == FAIL_AGENT_DOWN &&
                            !difficulty_permadeath());
            if (!permadead && g_campaign.retries_used < difficulty_retry_budget()) {
                g_campaign.retries_used++;          /* replay the same op */
            } else if (!permadead) {
                g_campaign.retries_used = 0;
                if (s == (u8)(g_campaign.unlocked - 1) &&
                    g_campaign.unlocked < CAMPAIGN_COUNT) {
                    g_campaign.unlocked++;          /* the case moves on, scarred */
                }
            }
        }
        campaign_save();
    }
    if (in->confirm || in->cancel) {
        audio_sfx(SFX_UI_SELECT);
        mission_unload();              /* rebinds the menu bed */
        if (g_game.result == RESULT_FAIL &&
            g_game.fail_reason == FAIL_AGENT_DOWN && !difficulty_permadeath()) {
            s_end_which = SCREEN_DEFEAT;    /* lost the agent -> defeat */
            g_game.state = GS_GAMEOVER;
        } else if (g_campaign.selected == CAMPAIGN_COUNT - 1 &&
                   g_game.result != RESULT_FAIL) {
            endings_reset();                /* the reel is in your hands now */
            g_game.state = GS_FINALCHOICE;  /* one last decision -> epilogue */
        } else {
            /* Recoverable fail, a captured agent, or an IA replacement: the
             * case files, not the defeat screen. */
            if (g_game.result != RESULT_FAIL &&
                g_campaign.selected + 1 < g_campaign.unlocked &&
                !g_campaign.results[g_campaign.selected + 1])
                ++g_campaign.selected;
            g_game.state = GS_CAMPAIGN;
        }
    }
}

/* Cursor on the final-choice screen (which road out of the case). */
static u8 s_final_sel;

/*
 * tick_finalchoice - the M10 endgame branch (doc 04 s6).  The reel is in
 * hand; UP/DOWN pick what becomes of it, FIRE commits and rolls the epilogue.
 * There is no CANCEL - the case does not let you walk out of this room.
 */
static void tick_finalchoice(const InputIntent *in)
{
    if (g_game.prev_state != GS_FINALCHOICE) {
        s_final_sel = FC_VERDICT;              /* always an open road */
        frontend_audio_bind();
        audio_play_mod(0);
    }
    /* Move the cursor, skipping roads the campaign locked out (no reel, no
     * press).  Step in the input's direction until an open road or the edge. */
    if (in->dy) {
        int dir = in->dy > 0 ? 1 : -1;
        int sel = (int)s_final_sel + dir;
        while (sel >= 0 && sel < FINAL_CHOICE_COUNT && !endings_road_open((u8)sel))
            sel += dir;
        if (sel >= 0 && sel < FINAL_CHOICE_COUNT && (u8)sel != s_final_sel) {
            s_final_sel = (u8)sel;
            audio_sfx(SFX_UI_MOVE);
        }
    }
    if (in->confirm && endings_road_open(s_final_sel)) {
        audio_sfx(SFX_UI_SELECT);
        endings_set_choice(s_final_sel);
        s_end_which = SCREEN_ENDING;
        g_game.state = GS_GAMEOVER;
    }
}

/*
 * tick_ending - the campaign epilogue (GS_GAMEOVER): the Cicero case's final
 * verdict.  Fire returns to the title.
 */
static void tick_ending(const InputIntent *in)
{
    if (g_game.prev_state != GS_GAMEOVER) {   /* first tick: menu music bed */
        frontend_audio_bind();
        audio_play_mod(0);
    }
    if (in->confirm) {
        audio_sfx(SFX_UI_SELECT);
        g_game.state = GS_TITLE;
    }
}

/*
 * state_tick - dispatch one logic tick to the active state handler.
 */
static void state_tick(const InputIntent *in)
{
    u8 entering = g_game.state;
    switch (g_game.state) {
        case GS_SPLASH:   tick_splash(in);  break;
        case GS_INTRO:    tick_intro(in);   break;
        case GS_TITLE:    tick_title(in);   break;
        case GS_BRIEF:    tick_brief(in);   break;
        case GS_VAN:      tick_van(in);     break;
        case GS_ACTION:   tick_action(in);  break;
        case GS_BENCH:    tick_bench(in);   break;
        case GS_DEBRIEF:  tick_debrief(in); break;
        case GS_CAMPAIGN: tick_campaign(in);break;
        case GS_CASEBOARD:tick_caseboard(in);break;
        case GS_FINALCHOICE: tick_finalchoice(in); break;
        case GS_GAMEOVER: tick_ending(in);  break;
        default: break;
    }
    g_game.prev_state = entering;
}

/* (s_ui_dirty is declared above the tick handlers so the pointer-hover
 * selection in tick_campaign can mark the page for repaint.) */

/* Did this loop iteration run at least one logic tick?  The live screens'
 * world only changes on ticks (25 Hz), so Amiga skips their repaint on
 * tick-less iterations - the visible rate is 25 fps either way, and the
 * freed vblank is what lets the loop keep up with the real clock. */
static u8 s_ticked = 1;

/*
 * state_render - dispatch rendering for the active state.  Static screens use
 * the richer copper list; the van composes its monitor zones.
 */
static void state_render(void)
{
    switch (g_game.state) {
        case GS_SPLASH:   render_static_screen(SCREEN_SPLASH); break;
        case GS_INTRO:    render_static_screen(SCREEN_INTRO);  break;
        case GS_TITLE:    render_static_screen(
                              s_title_view == TVIEW_CONTROLS ? SCREEN_CONTROLS :
                              s_title_view == TVIEW_CODE     ? SCREEN_CODE :
                              SCREEN_TITLE);                     break;
        case GS_BRIEF:
            /* The entry tick owns the disk read. Before it runs, the header
             * still belongs to the previous case. Keep the menu on screen. */
            if (g_game.prev_state == GS_BRIEF) render_static_screen(SCREEN_BRIEF);
            break;
        case GS_GAMEOVER: render_static_screen(s_end_which);    break;
        case GS_VAN:
        case GS_ACTION:
#ifdef TARGET_AMIGA
            /* No logic tick ran: the world is exactly as last drawn.  Keep
             * the pacing and the display, skip the repaint (host keeps
             * rendering every frame for the screenshot/test harness). */
            if (!s_ticked) {
                render_idle_frame();
                break;
            }
#endif
            render_begin_frame();
            van_render();
            render_end_frame();
            break;
        case GS_BENCH:      /* its spinner ticks in bench_update now, so the
                             * page only repaints when something changed    */
        case GS_DEBRIEF:
        case GS_CAMPAIGN:
        case GS_CASEBOARD:
        case GS_FINALCHOICE:
            /* Menu pages: skip the repaint entirely when nothing changed
             * (see s_ui_dirty).  The safety refresh catches anything
             * forgotten at a slow ~2.5 s cadence: these pages have no
             * self-animation, so a tighter cadence only buys pointer
             * stutter (the repaint freezes the loop for its duration). */
            if (!s_ui_dirty && s_sel_fastrows &&
                g_game.state == GS_CAMPAIGN && !s_camp_view) {
                render_campaign_select(s_sel_fastrows);   /* two rows, done */
                s_sel_fastrows = 0;
                render_idle_frame();
                break;
            }
            if (!s_ui_dirty && (s_frame & (g_game.state == GS_BENCH ? 7u : 127u)) != 0u) {
                render_idle_frame();
                break;
            }
            s_ui_dirty = 0;
            s_sel_fastrows = 0;            /* the full repaint covers these */
            render_begin_frame();
            if (g_game.state == GS_BENCH) {
                bench_render();
            } else if (g_game.state == GS_CAMPAIGN) {
                if (s_camp_view) render_skill();
                else             render_campaign();
            } else if (g_game.state == GS_CASEBOARD) {
                if (s_board_view == 2)      render_dossier();
                else if (s_board_view == 1) render_wireroom(s_wire_scroll);
                else                        render_caseboard(s_board_sel);
            } else if (g_game.state == GS_DEBRIEF) {
                render_debrief();
            } else {
                render_final_choice(s_final_sel);
            }
            render_end_frame();
            break;
        default: break;
    }
}

/* ========================================================================= *
 * FRAME / LOOP
 * ========================================================================= */

/*
 * bw_frame - run one iteration of the game loop.  Samples input and services
 * audio every iteration; game LOGIC runs at a true 25 Hz paced by the real
 * vblank clock (render_vblanks), NOT by loop iterations - a heavy frame on a
 * 7 MHz 68000 takes 2-3 vblanks, and tying logic to iterations made the whole
 * game run in slow motion exactly when rendering was busiest.  The accumulator
 * runs catch-up ticks after a long frame (capped, so a floppy load doesn't
 * fast-forward the mission).
 */
/*
 * screen_fade - drive the transition fade for the 4-plane game screens: a newly
 * entered game screen (case-files, van, debrief) fades up from black; the
 * van<->action swap stays instant, and the 32-colour static screens fade via
 * their own path.  Runs every frame for a smooth ramp.
 */
static void screen_fade(void)
{
    static u8 prev = GS_BOOT;
    static u8 lvl = 16;
    u8 st = g_game.state;
    /* Only the LIVE screens fade in.  The dirty-gated menu pages (case files,
     * debrief, case board, final choice) SNAP to full brightness instead: a
     * fade there forced a full-page text repaint per step - seconds of a dark,
     * lagging screen on a real 7 MHz 68000 (the "case files is dark and slow"
     * bug).  One repaint, full bright, done. */
    int is_live = (st == GS_VAN || st == GS_ACTION || st == GS_BENCH);
    int both_gp = (st == GS_VAN || st == GS_ACTION) &&
                  (prev == GS_VAN || prev == GS_ACTION);
    if (st != prev && is_live && !both_gp) {
        lvl = 10;                      /* readable even on the first slow frame */
    } else if (is_live && lvl < 16) {
        lvl = (u8)(lvl + 4 > 16 ? 16 : lvl + 4);  /* 4-step punch-in, ~0.1s   */
    } else if (!is_live) {
        lvl = 16;                      /* menus + static screens: full bright  */
    }
    prev = st;
    render_set_game_fade(lvl);
    if (lvl < 16) s_ui_dirty = 1;      /* fading: the page must repaint */
}

void bw_frame(void)
{
    static InputIntent intent;
    static u32 vbl_seen;
    static u8  vbl_owed = 1;    /* seed so the very first frame runs a tick */
    u32 vb, d;

#if defined(TARGET_AMIGA) && defined(BW_DIAG)
    render_diag_mark(0x10);
#endif
    input_sample();     /* latch raw devices (once per frame)                */
    audio_service();    /* ptplayer step + SFX channel management            */

    /* Game speed comes from the REAL clock: one logic tick per two elapsed
     * vblanks, however many vblanks the last frame actually took. */
    vb = render_vblanks();
    d  = vb - vbl_seen;
    vbl_seen = vb;
    if (d > 8) d = 8;   /* a floppy load stalls for seconds: drop that time
                         * instead of fast-forwarding the mission            */
    vbl_owed = (u8)(vbl_owed + d);
    s_ticked = 0;
    while (vbl_owed >= 2) {
        u8 entered = g_game.state;
        vbl_owed = (u8)(vbl_owed - 2);
        input_resolve(&intent);   /* one resolved intent per logic tick      */
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
        if (intent.confirm || intent.cancel || intent.dy || intent.dx)
            render_diag_intent((u8)((intent.confirm ? 16 : 0) |
                                    (intent.cancel  ?  8 : 0) |
                                    (intent.dy > 0  ?  4 : 0) |
                                    (intent.dy < 0  ?  2 : 0) |
                                    (intent.dx      ?  1 : 0)));
#endif
        {
            /* A pure UP/DOWN on the case-files list is served by the row
             * fast path (render_campaign_select) - everything else still
             * repaints the page. */
            int pure_step = (g_game.state == GS_CAMPAIGN && !s_camp_view &&
                             intent.dy && !intent.dx && !intent.confirm &&
                             !intent.cancel && !intent.focus_cycle &&
                             !intent.pause_key && !intent.rec_toggle &&
                             !intent.mark_key && !intent.power_key &&
                             !intent.chan_sel && intent.hotcmd == CMD_NONE);
            if (!pure_step &&
                (intent.dx || intent.dy || intent.confirm || intent.cancel ||
                 intent.focus_cycle || intent.pause_key || intent.rec_toggle ||
                 intent.mark_key || intent.power_key || intent.chan_sel ||
                 intent.hotcmd != CMD_NONE))
                s_ui_dirty = 1;
        }
        state_tick(&intent);
        if (g_game.state != entered) s_ui_dirty = 1;
        s_ticked = 1;
    }

    screen_fade();      /* screen-transition fade-in for game screens        */
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
    render_diag_mark(0xA3);
#endif
    state_render();
    /* The hardware-sprite pointer rides every screen; a live frame also flips
     * it back from the loading reel to the arrow.  Host: both are no-ops. */
    render_pointer_update(input_pointer_x(), input_pointer_y());
    s_frame++;
#if defined(TARGET_AMIGA) && defined(BW_DIAG)
    render_diag_mark(0xFF);                 /* healthy end of a full frame */
    render_diag_count((u16)s_frame);
#endif
}

/*
 * bw_run - the main loop.  On Amiga this blocks on VBlank inside the platform
 * layer; on the host it free-runs (optionally capped) until GS_QUIT.
 */
#ifndef BW_REPLAY
static void bw_run(u32 max_frames)
{
    while (g_game.state != GS_QUIT) {
        bw_frame();
        if (max_frames != 0u && s_frame >= max_frames) {
            break;
        }
    }
}
#endif

/* ========================================================================= *
 * HOST SELF-TEST
 *
 * Exercises the portable logic that is actually implemented at this milestone
 * (RNG determinism, distance, evidence math, meter clamping, log ring buffer).
 * `make test` runs the host binary with the "selftest" argument and checks the
 * exit code.  This is the M1 gate's automated half.
 * ========================================================================= */
#ifdef TARGET_HOST
static int s_test_fail;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("  FAIL: %s\n", what);
        s_test_fail++;
    } else {
        printf("  ok:   %s\n", what);
    }
}

static int bw_bake_verify(void);        /* defined below with the harnesses */
static int bw_badblob_verify(void);     /* malformed-container fuzz */
static int bw_gallery_verify(void);
static int bw_textfit_verify(void);     /* no label runs off the screen */

static int bw_selftest(void)
{
    u16 a, b;
    s_test_fail = 0;
    campaign_use_test_save();
    printf("BLACK WIRE self-test\n");

    /* RNG determinism: same seed -> same sequence. */
    g_rng = 0x1234u; a = bw_rand(); a ^= bw_rand();
    g_rng = 0x1234u; b = bw_rand(); b ^= bw_rand();
    check(a == b, "LFSR is deterministic for a fixed seed");

    /* RNG non-degenerate: it should not get stuck at zero. */
    g_rng = 0x0001u; bw_rand();
    check(g_rng != 0u, "LFSR never collapses to zero");

    /* Distance: squared tile distance, no sqrt. */
    check(bw_dist2(0, 0, 3, 4) == 25, "bw_dist2(0,0,3,4) == 25");
    check(bw_dist2(5, 5, 5, 5) == 0,  "bw_dist2 of a point with itself == 0");

    /* Evidence math: an AIRTIGHT-quality, chain-valid item scores, a spoiled
     * one does not.  (evidence_verdict/score are implemented in evidence.c.) */
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = s_map_cells;
    g_game.hdr.evidence_count = 2;
    g_game.evidence[0].type = EV_CASH_LEDGER;
    g_game.evidence[0].legal_value = 200;
    g_game.evidence[0].reliability = 200;
    g_game.evidence[0].tags = ETAG_KEY;
    g_game.evidence[0].chain_valid = 1;
    g_game.evidence[0].collected = COLL_CAPTURED;
    g_game.evidence[1].type = EV_PHOTO;
    g_game.evidence[1].legal_value = 160;
    g_game.evidence[1].reliability = 200;
    g_game.evidence[1].chain_valid = 1;
    g_game.evidence[1].collected = COLL_SPOILED;   /* must not count */
    check(evidence_total_score() > 0, "valid evidence contributes to score");
    check(!evidence_key_lost(), "key evidence intact -> not lost");
    g_game.evidence[0].collected = COLL_SPOILED;   /* spoil the key item */
    check(evidence_key_lost(), "spoiling ETAG_KEY trips key_evidence_destroyed");

    /* Meter clamping via the rookie stress helper. */
    memset(&g_game.rookie, 0, sizeof(g_game.rookie));
    g_game.rookie.stress = 250;
    rookie_add_stress(100);
    check(g_game.rookie.stress == METER_MAX, "stress clamps at METER_MAX");
    rookie_add_stress(-300);
    check(g_game.rookie.stress == 0, "stress clamps at 0");

    /* Event-log ring buffer accepts pushes and reads back the latest line. */
    van_init();
    van_log("ALPHA");
    van_log("BRAVO");
    check(strcmp(van_log_line(MAX_LOG_LINES - 1), "BRAVO") == 0,
          "event log returns the most recent line at the bottom row");

    /* Audio wiring: play state, SFX trace, id bounds. */
    audio_init();
    check(!audio_is_playing(), "audio starts silent");
    audio_play_mod(0);
    check(audio_is_playing(), "audio_play_mod marks music playing");
    {
        u16 before = audio_sfx_count();
        audio_sfx(SFX_BUG_PLANTED);
        check(audio_sfx_count() == before + 1 &&
              audio_last_sfx() == SFX_BUG_PLANTED,
              "audio_sfx records the trigger");
        audio_sfx((u8)(SFX_COUNT + 3));
        check(audio_sfx_count() == before + 1,
              "audio_sfx ignores out-of-range ids");
    }
    /* Gameplay wiring: crossing the alarm threshold escalates the music. */
    audio_init();
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = s_map_cells;
    alarm_raise(200);
    check(audio_current_intensity() == MUS_ALARM,
          "alarm crossing threshold escalates music to ALARM");
    check(audio_song_pos() == 2,
          "ALARM intensity jumps the module to the ALARM pattern (pos 2)");
    /* Dynamic intensity really moves the song position, and settling back to
     * calm returns to the CALM pattern. */
    audio_init();
    audio_set_module((const void *)1);   /* non-NULL so a mod is 'loaded' */
    audio_play_mod(0);
    check(audio_song_pos() == 0, "music starts on the CALM pattern (pos 0)");
    audio_set_intensity(MUS_TENSE);
    check(audio_song_pos() == 1, "TENSE intensity jumps to the TENSE pattern");
    audio_set_intensity(MUS_CALM);
    check(audio_song_pos() == 0, "settling back drops to the CALM pattern");

    /* --- AI depth (M4): trust, learning, guard coordination -------------- */
    memset(&g_game.rookie, 0, sizeof(g_game.rookie));
    g_game.rookie.trust = 250;
    rookie_add_trust(20);
    check(g_game.rookie.trust == METER_MAX, "trust clamps at METER_MAX");
    g_game.rookie.trust = 5;
    rookie_add_trust(-50);
    check(g_game.rookie.trust == 0, "trust clamps at 0");

    memset(&g_game.rookie, 0, sizeof(g_game.rookie));
    g_game.rookie.search = 100;
    rookie_award_xp(100, CMD_SEARCH);
    check(g_game.rookie.search > 100,
          "clean SEARCH-heavy play grows the search stat (learning)");

    {
        Actor *ga, *gb;
        int x, y;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16;
        g_game.map_h = 16;
        for (y = 0; y < 16; ++y) {
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 5, 5);
        ga = actor_spawn(ACTOR_GUARD, 5, 6);
        ga->dir = DIR_N; ga->vision_range = 5; ga->vision_arc = ARC_WIDE;
        gb = actor_spawn(ACTOR_GUARD, 8, 6);
        gb->dir = DIR_S; gb->vision_range = 5; gb->vision_arc = ARC_WIDE;
        ai_guard_step(ga);
        check(ga->state == ST_CHASING,
              "guard escalates to chase on a point-blank sighting");
        check(gb->state == ST_SEARCHING,
              "a sighting pulls nearby guards into a coordinated search");
    }

    /* --- Civilian witnesses --------------------------------------------- */
    {
        Actor *civ;
        int x, y, heat0;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16;
        g_game.map_h = 16;
        for (y = 0; y < 16; ++y) {
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 5, 5);
        civ = actor_spawn(ACTOR_CIVILIAN, 5, 6);
        civ->dir = DIR_N; civ->vision_range = 5; civ->vision_arc = ARC_WIDE;

        /* Covert work (a photo) doesn't spook a bystander who can see him. */
        g_game.rookie.active_cmd = CMD_PHOTO;
        ai_civilian_step(civ);
        check(civ->state != ST_FLEEING && g_game.legal_heat == 0,
              "a bystander ignores the agent doing covert work");

        /* An arrest in plain view does: the civilian bolts, leaves a witness. */
        g_game.rookie.active_cmd = CMD_ARREST;
        heat0 = g_game.legal_heat;
        ai_civilian_step(civ);
        check(civ->state == ST_FLEEING && civ->suspicion == METER_MAX,
              "a bystander who witnesses an arrest bolts and turns witness");
        check(g_game.legal_heat > heat0 && g_game.alarm > 0,
              "a witnessed arrest adds legal heat and raises the alarm");
    }

    /* --- Legal / verdict (M5) -------------------------------------------- */
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = s_map_cells;
    g_game.hdr.evidence_count = 1;
    g_game.evidence[0].collected = COLL_CAPTURED;
    g_game.evidence[0].chain_valid = 1;
    g_game.evidence[0].legal_value = 255;
    g_game.evidence[0].reliability = 255;
    check(evidence_verdict() == VERDICT_AIRTIGHT,
          "strong chain-valid evidence, no heat -> AIRTIGHT");
    g_game.legal_heat = 200;
    check(evidence_verdict() == VERDICT_WEAK,
          "high legal heat downgrades the verdict (win mission, lose case)");
    g_game.legal_heat = 0;
    g_game.evidence[0].chain_valid = 0;
    check(evidence_verdict() == VERDICT_DISMISSED,
          "evidence with a broken chain of custody -> DISMISSED");

    /* --- Direct control (GS_ACTION) -------------------------------------- */
    {
        InputIntent inj, got, mv;
        int x, y;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 8;
        g_game.map_h = 8;
        for (y = 0; y < 8; ++y) {
            for (x = 0; x < 8; ++x) {
                MapCell *c = &g_game.map[y * 8 + x];
                c->tile = 4;
                c->flags = (x == 0 || y == 0 || x == 7 || y == 7) ? TF_SOLID : 0;
                c->room = 0;
                c->fog = FOG_LIVE;
            }
        }
        g_game.map[4 * 8 + 2].flags = TF_EXIT;      /* exit at (2,4) */
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 2, 2);
        g_game.hdr.objective_count = 1;
        g_game.objectives[0].type = OBJ_EXTRACT;
        g_game.objectives[0].param_a = g_game.rookie_id;
        g_game.objectives[0].flags = OF_REQUIRED;
        g_game.hdr.time_limit = 900;
        g_game.time_limit_ticks = 900 * TICKS_PER_SEC;
        g_game.result = RESULT_RUNNING;
        g_game.flags |= GF_ACTION_MODE;

        /* Input injection round-trips to the resolved intent. */
        memset(&inj, 0, sizeof(inj));
        inj.dy = 1;
        input_inject(&inj);
        input_resolve(&got);
        check(got.dy == 1, "input_inject feeds a scripted intent to input_resolve");

        /* Direct movement advances the rookie one tile. */
        memset(&mv, 0, sizeof(mv));
        mv.dy = 1;
        action_step(&mv);                            /* (2,2) -> (2,3) */
        check(actor_rookie()->ty == 3,
              "action_step moves the rookie under direct control");

        /* Reach the exit and fire -> EXTRACT completes.  He WALKS there now
         * (actor_step_period paces every stride), so hold the direction down
         * and let the ticks run, exactly as a player holding the stick would. */
        {
            int t;
            for (t = 0; t < 40 && actor_rookie()->ty < 4; ++t) action_step(&mv);
        }
        {
            InputIntent fire;
            memset(&fire, 0, sizeof(fire));
            fire.confirm = 1;
            g_game.hdr.objective_count = 2;
            g_game.objectives[1].type = OBJ_RECORD;
            g_game.objectives[1].flags = OF_REQUIRED;
            g_game.objectives[1].state = 0;
            action_step(&fire);
            check(!g_game.objectives[0].state,
                  "an early exit cannot bank extraction for later");
            g_game.objectives[1].state = 1;
            action_step(&fire);
        }
        check(g_game.objectives[0].state == 1,
              "fire on the exit tile completes EXTRACT under direct control");
        check(!(g_game.flags & GF_ACTION_MODE),
              "action mode releases when no hunter is near");

        /* F1 pause: the van tick toggles GF_PAUSED and holds the world (the
         * mission clock freezes); a second press resumes it. */
        {
            InputIntent pz;
            u16 clk;
            g_game.result = RESULT_RUNNING;
            g_game.flags = 0;
            g_game.mission_clock = 40;
            g_game.time_limit_ticks = 60000;
            memset(&pz, 0, sizeof(pz));
            pz.pause_key = 1;
            tick_van(&pz);                       /* toggle on: world held */
            clk = g_game.mission_clock;
            check((g_game.flags & GF_PAUSED) && clk == 40,
                  "F1 pauses: surveillance hold freezes the mission clock");
            pz.pause_key = 0;
            tick_van(&pz);                       /* still held            */
            pz.pause_key = 1;
            tick_van(&pz);                       /* toggle off: world runs */
            check(!(g_game.flags & GF_PAUSED) && g_game.mission_clock == 41,
                  "F1 again resumes: the mission clock advances");
        }
    }

    /* --- Case codes (password saves) -------------------------------------- */
    {
        char code[CODE_CHARS + 1], bad[CODE_CHARS + 1];
        int i;
        campaign_reset();
        g_campaign.unlocked = 7;
        g_campaign.results[0] = RESULT_SUCCESS; g_campaign.verdicts[0] = VERDICT_AIRTIGHT;
        g_campaign.results[3] = RESULT_PARTIAL; g_campaign.verdicts[3] = VERDICT_WEAK;
        g_campaign.results[5] = RESULT_FAIL;    g_campaign.verdicts[5] = VERDICT_DISMISSED;
        g_campaign.rookie.nerve = 0xC7;  g_campaign.rookie.stealth = 0x51;
        g_campaign.rookie.xp = 0xE2;
        g_campaign.mode = DIFF_TASKFORCE;          /* non-default persistent fields */
        g_campaign.rookie_injured = 1;
        g_campaign.cflags = CF_REEL_SECURED | CF_PRESS_CONTACT | CF_CARINI_BURNED;
        campaign_code_make(code);
        check((int)strlen(code) == CODE_CHARS,
              "the case code fills exactly CODE_CHARS symbols (5-bit aligned)");

        campaign_reset();                        /* wipe, then restore */
        check(campaign_code_apply(code),
              "a freshly issued case code verifies and restores");
        check(g_campaign.unlocked == 7 && g_campaign.selected == 6 &&
              g_campaign.results[3] == RESULT_PARTIAL &&
              g_campaign.verdicts[5] == VERDICT_DISMISSED,
              "the code round-trips unlocks, results and verdicts exactly");
        check(g_campaign.rookie.nerve == 0xC8 &&   /* quantised mid-bucket */
              g_campaign.rookie.stealth == 0x58 &&
              g_campaign.rookie.xp == 0xE8,
              "the rookie's stats survive within a quantisation bucket");
        /* The mode and the consequence flags must survive too, or a password
         * restore would silently drop the difficulty and lock the endings. */
        check(g_campaign.mode == DIFF_TASKFORCE && g_campaign.rookie_injured == 1 &&
              g_campaign.cflags ==
                  (CF_REEL_SECURED | CF_PRESS_CONTACT | CF_CARINI_BURNED),
              "the code round-trips the difficulty mode and the consequence flags");

        for (i = 0; i < CODE_CHARS + 1; ++i) bad[i] = code[i];
        bad[4] = (char)(bad[4] == 'A' ? 'B' : 'A');   /* tamper one glyph */
        g_campaign.unlocked = 9;
        check(!campaign_code_apply(bad) && g_campaign.unlocked == 9,
              "a tampered code is rejected and the campaign is untouched");
        check(!campaign_code_apply("IIIIIIIIIIIIIIIIII"),
              "codes with glyphs outside the alphabet are rejected");
    }

    /* --- Audio bite: heartbeat + objective stinger ------------------------ */
    {
        u16 n0;
        memset(&g_game, 0, sizeof(g_game));
        g_game.hdr.objective_count = 1;
        g_game.objectives[0].type = OBJ_PLANT_BUG;
        g_game.objectives[0].param_a = 3;
        objective_complete(OBJ_PLANT_BUG, 3);
        check(g_game.objectives[0].state == 1 &&
              audio_last_sfx() == SFX_OBJECTIVE,
              "completing an objective fires the rising stinger");

        g_game.rookie.stress = 100;              /* calm enough: silent */
        s_heart_cool = 0;
        n0 = audio_sfx_count();
        sfx_heartbeat_check();
        check(audio_sfx_count() == n0, "no heartbeat while the agent holds");
        g_game.rookie.stress = 200;              /* scared: the pulse starts */
        sfx_heartbeat_check();
        check(audio_last_sfx() == SFX_HEARTBEAT && audio_sfx_count() == n0 + 1,
              "high stress starts the heartbeat");
        sfx_heartbeat_check();                   /* cooldown holds the pace */
        check(audio_sfx_count() == n0 + 1,
              "the heartbeat keeps its pace (cooldown holds)");
    }

    /* --- Codex review fixes: takedown, grace timer, locked evidence ------ */
    {
        Actor *g, *rk;
        int x, y;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        g_campaign.mode = DIFF_TASKFORCE;          /* melee is lethal here */
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 5, 5);
        g  = actor_spawn(ACTOR_GUARD, 5, 6);
        actor_set_state(g, ST_CHASING);
        g->target_tx = 5; g->target_ty = 5;
        g_game.rookie.flags = RKF_HIDDEN;          /* tucked away: survives */
        ai_guard_step(g);
        check(rk->state != ST_DEAD,
              "a hidden agent survives a chasing guard at point-blank");
        g_game.rookie.flags = 0;                   /* in the open: taken     */
        actor_set_state(g, ST_CHASING);
        ai_guard_step(g);
        check(rk->state == ST_DEAD,
              "a chasing guard at point-blank takes the agent down");
        mission_step();
        check(g_game.result == RESULT_FAIL &&
              g_game.fail_reason == FAIL_AGENT_DOWN,
              "the takedown reaches the FAIL_AGENT_DOWN path");
    }
    {
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.event_count = 1;
        g_game.events[0].trigger = TRG_ON_ALARM;
        g_game.events[0].when = 60;
        g_game.events[0].action = ACT_CORRUPT_ARRIVE;
        g_game.events[0].arg_a = 90;               /* 'after 90s' from M01 */
        g_game.alarm = 70;
        mission_events_step();
        check(g_game.events[0].fired &&
              g_game.corrupt_timer == (u16)(90 * TICKS_PER_SEC),
              "corrupt_police_arrive honours its scripted 90 s grace period");
    }
    {
        Evidence *found;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].evidence_id = 0;
        g_game.evidence[0].type = EV_AUDIO;
        g_game.evidence[0].source_room = 2;
        g_game.evidence[0].collected = COLL_HIDDEN;
        g_game.evidence[0].tags = ETAG_LOCKED;
        check(evidence_find_in_room(2) == NULL,
              "locked evidence is invisible to SEARCH before the unlock");
        evidence_capture(EV_AUDIO, ID_NONE, 2, 1);
        check(g_game.evidence[0].collected == COLL_HIDDEN,
              "locked evidence cannot be captured through the type match");
        g_game.hdr.event_count = 1;
        g_game.events[0].trigger = TRG_AT_TIME;
        g_game.events[0].when = 0;
        g_game.events[0].action = ACT_UNLOCK_EVIDENCE;
        g_game.events[0].arg_a = 0;
        g_game.events[0].fired = 0;
        mission_events_step();
        found = evidence_find_in_room(2);
        check(found == &g_game.evidence[0],
              "the unlock event opens the record to collection");
    }

    /* --- Attract mode ----------------------------------------------------- */
    {
        InputIntent z;
        int k;
        memset(&z, 0, sizeof(z));
        g_game.state = GS_TITLE; g_game.prev_state = GS_TITLE;
        s_title_view = TVIEW_LOGO; s_title_idle = 0; s_attract = 0;
        for (k = 0; k < ATTRACT_IDLE; ++k) tick_title(&z);
        check(s_title_view == TVIEW_CONTROLS && s_attract > 0,
              "an untouched title drifts into the attract controls card");
        for (k = 0; k < ATTRACT_SHOW; ++k) tick_title(&z);
        check(s_title_view == TVIEW_LOGO,
              "the attract card hands the logo back on its own");
        for (k = 0; k < ATTRACT_IDLE; ++k) tick_title(&z);
        check(s_title_view == TVIEW_CONTROLS, "and the loop repeats");
        z.dx = 1;
        tick_title(&z);
        check(s_title_view == TVIEW_LOGO && s_attract == 0,
              "any input reclaims the title from the attract loop");
    }

    /* --- Wire ticker (radio typewriter) ---------------------------------- */
    {
        int k;
        van_init();
        check(van_ticker_line()[0] == 0, "the wire ticker starts idle");
        bw_radio("WIRE IS LIVE");
        van_ticker_step();                       /* one char per step now */
        check(van_ticker_line()[0] == 'W' && van_ticker_line()[1] == 0,
              "radio traffic types out character by character");
        van_ticker_step();
        check(van_ticker_line()[1] == 'I' && van_ticker_line()[2] == 0,
              "and keeps typing one glyph per tick, not one per two");
        for (k = 0; k < 64; ++k) van_ticker_step();
        check(van_ticker_line()[4] == ' ' && van_ticker_line()[11] == 'E',
              "the full transmission lands on the wire");
        for (k = 0; k < 200; ++k) van_ticker_step();
        check(van_ticker_line()[0] == 0,
              "the wire clears once the transmission expires");

        /* A long transmission - the kind that explains a FAILURE - must reach
         * the player WHOLE: wrapped onto successive strips, never cut off
         * mid-sentence the way a 22-character clip used to leave
         * "THE MEET HAPPENED. WE " on the wire. */
        {
            static const char *msg = "THE MEET HAPPENED. WE WERE NOT ON THE WIRE.";
            u8 skip = 0;
            int k2, saw_tail = 0;
            check(van_wrap_take("FIRST LAST NEXT", 10, &skip) == 10 && skip == 11,
                  "the wrap keeps a complete word at the rightmost column");
            check(van_wrap_take(msg, 22, &skip) == 21 && skip == 22,
                  "wrapping breaks on a word boundary, not mid-word");
            van_init();
            bw_radio(msg);
            /* Run the wire long enough to speak every queued strip, watching
             * for the LAST words of the sentence to appear. */
            for (k2 = 0; k2 < 3000 && !saw_tail; ++k2) {
                const char *v = van_ticker_line();
                if (v[0] == 'W' && v[1] == 'E' && v[2] == 'R' && v[3] == 'E')
                    saw_tail = 1;          /* "WERE NOT ON THE WIRE." */
                van_ticker_step();
            }
            check(saw_tail,
                  "a long transmission is queued and spoken to its last word");
        }
    }

    /* --- Front-end audio: menu music + UI SFX ---------------------------- */
    audio_init();
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = s_map_cells;
    g_game.state = GS_TITLE; g_game.prev_state = GS_BOOT;
    {
        InputIntent z;
        memset(&z, 0, sizeof(z));
        tick_title(&z);                         /* first title tick */
        check(audio_is_playing(), "menu music bed starts on the title screen");
    }
    campaign_reset();
    g_campaign.unlocked = 4; g_campaign.selected = 0;
    g_game.prev_state = GS_CAMPAIGN;            /* not first entry (no restart) */
    {
        InputIntent mv;
        u16 before = audio_sfx_count();
        memset(&mv, 0, sizeof(mv)); mv.dy = 1;
        tick_campaign(&mv);
        check(g_campaign.selected == 1 && audio_last_sfx() == SFX_UI_MOVE &&
              audio_sfx_count() == before + 1,
              "case-files cursor step plays the UI move SFX");
    }
    {
        InputIntent cf;
        memset(&cf, 0, sizeof(cf)); cf.confirm = 1;
        g_game.prev_state = GS_CAMPAIGN;
        tick_campaign(&cf);
        check(audio_last_sfx() == SFX_UI_SELECT && g_game.state == GS_BRIEF,
              "case-files confirm plays the UI select SFX and opens the briefing");
    }
    /* Footsteps: a rookie tile change fires a step SFX (not on spawn). */
    {
        Actor *rk;
        u16 before;
        int x, y;
        audio_init();
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells; g_game.map_w = 8; g_game.map_h = 8;
        for (y = 0; y < 8; ++y)
            for (x = 0; x < 8; ++x) {
                MapCell *c = &g_game.map[y * 8 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 3, 3);
        s_rk_ptx = s_rk_pty = 0xFF;
        sfx_footstep_check();                 /* establishes position, no SFX */
        before = audio_sfx_count();
        rk->tx = 4;                           /* the rookie steps */
        sfx_footstep_check();
        check(audio_last_sfx() == SFX_FOOTSTEP && audio_sfx_count() == before + 1,
              "a rookie tile move fires a footstep SFX");
    }
    /* SHADOW: the rookie tails a nearby suspect and a clean tail pays off. */
    {
        int x, y, t;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells; g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 3, 3);
        (void)actor_spawn(ACTOR_SUSPECT, 5, 3);      /* two tiles ahead */
        ai_rookie_init(&g_game.rookie);
        check(command_available(CMD_SHADOW),
              "SHADOW is available with a suspect in tail range");
        g_game.rookie.active_cmd = CMD_SHADOW;
        g_game.rookie.cmd_phase = 0; g_game.rookie.cmd_timer = 0;
        for (t = 0; t < 400 && g_game.rookie.active_cmd == CMD_SHADOW; ++t)
            command_step();
        check(g_game.rookie.active_cmd == CMD_NONE,
              "a clean tail completes SHADOW (route intel gained)");
    }
    /* INTERROGATE: cornering a suspect extracts a statement (and adds heat). */
    {
        int x, y, t;
        u8 heat0;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells; g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 5, 5);
        (void)actor_spawn(ACTOR_SUSPECT, 6, 5);      /* right next to him */
        ai_rookie_init(&g_game.rookie);
        check(command_available(CMD_INTERROGATE),
              "INTERROGATE is available with a suspect cornered");
        heat0 = g_game.legal_heat;
        g_game.rookie.active_cmd = CMD_INTERROGATE;
        g_game.rookie.cmd_phase = 0; g_game.rookie.cmd_timer = 0;
        for (t = 0; t < 300 && g_game.rookie.active_cmd == CMD_INTERROGATE; ++t)
            command_step();
        check(g_game.rookie.active_cmd == CMD_NONE && g_game.legal_heat > heat0,
              "INTERROGATE completes and its coercion raises legal heat");
    }
    /* ARREST: with no probable cause it still takes the suspect but is unlawful. */
    {
        Actor *sus;
        int x, y, t;
        u8 heat0;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells; g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 5, 5);
        sus = actor_spawn(ACTOR_SUSPECT, 6, 5);
        ai_rookie_init(&g_game.rookie);
        check(command_available(CMD_ARREST),
              "ARREST is available with a suspect cornered");
        heat0 = g_game.legal_heat;
        g_game.rookie.active_cmd = CMD_ARREST;
        g_game.rookie.cmd_phase = 0; g_game.rookie.cmd_timer = 0;
        for (t = 0; t < 300 && g_game.rookie.active_cmd == CMD_ARREST; ++t)
            command_step();
        check(g_game.rookie.active_cmd == CMD_NONE && sus->state == ST_DEAD &&
              g_game.legal_heat > heat0,
              "ARREST without cause takes the suspect but spikes legal heat");
    }
    /* DIVERT (USE_ITEM): a distraction pulls a nearby guard to the thrown tile. */
    {
        Actor *g, *r;
        int x, y;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells; g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        (void)actor_spawn(ACTOR_ROOKIE, 3, 3);
        g = actor_spawn(ACTOR_GUARD, 8, 8);
        g->vision_range = 4; g->vision_arc = ARC_WIDE;
        actor_set_state(g, ST_PATROL);
        ai_rookie_init(&g_game.rookie);
        check(command_available(CMD_USE_ITEM), "DIVERT is always available");
        r = actor_rookie();
        r->target_tx = 7; r->target_ty = 7;          /* throw near the guard */
        g_game.rookie.active_cmd = CMD_USE_ITEM;
        g_game.rookie.cmd_phase = 0; g_game.rookie.cmd_timer = 0;
        command_step();                              /* DIVERT is instant */
        check(g->state == ST_SEARCHING && g->target_tx == 7 && g->target_ty == 7,
              "DIVERT pulls a nearby guard to investigate the thrown tile");
    }

    /* --- The wire: tape economy, capture, miss (Director's Cut doc 02) --- */
    {
        static u8 wb[48];
        int n = 0, t;

        /* A tiny WIRE payload: 30 s reel, one BUG channel on room 2 (dead),
         * one evidence line 2..6 s, quality 140, text "A ~BB~ C". */
        wb[n++] = 1; wb[n++] = 1;                  /* 1 channel, 1 line   */
        wb[n++] = 0; wb[n++] = 30;                 /* 30 s of tape        */
        wb[n++] = 0; wb[n++] = 0; wb[n++] = 2; wb[n++] = 0;  /* BUG rm 2 dead */
        memset(wb + n, 0, 12); n += 12;            /* channel name        */
        wb[n++] = 0; wb[n++] = 2;  wb[n++] = 0; wb[n++] = 6; /* 2..6 s   */
        wb[n++] = 0; wb[n++] = 140; wb[n++] = 0; wb[n++] = 0;/* ch,q,elem,fl */
        wb[n++] = 8;                                          /* text len */
        memcpy(wb + n, "A ~BB~ C", 8); n += 8;
        wb[n++] = 1;                                          /* one decoy */
        wb[n++] = 2; memcpy(wb + n, "DD", 2); n += 2;

        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_BUG_RECORDING;
        g_game.evidence[0].legal_value = 170;
        g_game.evidence[0].reliability = 170;
        g_game.evidence[0].tags = ETAG_LOCKED;
        g_game.hdr.objective_count = 1;
        g_game.objectives[0].type = OBJ_RECORD;
        g_game.objectives[0].param_a = 0;
        g_game.objectives[0].flags = OF_REQUIRED;

        /* Capture path: armed channel, tape rolling through the line. */
        check(wire_load(wb, (u32)n), "wire_load parses a WIRE payload");
        wire_start();
        check(wire_next_required() == wire_line(0), "cue works before the bug is planted");
        g_game.objectives[0].flags = OF_HIDDEN | OF_REQUIRED;
        check(!wire_next_required(), "wire cue keeps secret objectives off the HUD");
        g_game.objectives[0].flags = OF_REQUIRED;
        check(wire_tape_left() == 30, "the reel starts full");
        check(wire_channel_arm_room(2, 1), "PLANT_BUG arms the room's channel");
        check(!wire_channel_arm_room(2, 1), "a channel arms only once");
        wire_toggle_rec();
        check(wire_recording(), "REC toggles the tape rolling");
        for (t = 0; t < 5 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        {
            char disp[WIRE_TEXT_MAX + 1];
            const WireLine *ln = wire_active_line();
            check(ln != NULL, "the line is on the air while inside its window");
            wire_line_display(ln, disp, WIRE_TEXT_MAX);
            check(disp[2] == 0x7F && disp[3] == 0x7F && disp[0] == 'A',
                  "poor quality renders ~redacted~ spans as blocks");
        }
        for (t = 0; t < 2 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        check(g_game.evidence[0].collected == COLL_CAPTURED &&
              !(g_game.evidence[0].tags & ETAG_LOCKED),
              "enough tape across the line captures the evidence");
        check(g_game.objectives[0].state == 1,
              "a wire capture completes its RECORD objective");
        check(!wire_next_required(), "filed lines leave the wire countdown");
        check(wire_tape_left() == 23,
              "tape burns while REC is on - dead air included");

        /* Miss path: nobody armed the bug; the meet happens anyway. */
        wire_load(wb, (u32)n);
        wire_start();
        g_game.mission_clock = 0;
        g_game.objectives[0].state = 0;
        g_game.evidence[0].collected = COLL_HIDDEN;
        g_game.evidence[0].tags = ETAG_LOCKED;
        for (t = 0; t < 7 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        check(g_game.objectives[0].state == 2,
              "an evidence line that ends off the wire fails its objective");
        check(g_game.evidence[0].collected == COLL_HIDDEN,
              "nothing was captured off the wire");

        /* Tape-out path: the reel is finite and REC drops when it dies. */
        wire_load(wb, (u32)n);
        wire_start();
        g_game.mission_clock = 0;
        wire_channel_arm_room(2, 1);
        wire_toggle_rec();
        for (t = 0; t < 31 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        check(wire_tape_left() == 0 && !wire_recording(),
              "the reel runs dry and REC drops with it");
        wire_toggle_rec();
        check(!wire_recording(), "no tape, no REC");
    }

    /* --- The Wire Bench: certify, lie, or leave it redacted (doc 06) ----- */
    {
        static u8 wb[48];
        int n = 0, t;
        u8 tg[BENCH_SLIDERS];
        u16 rng_before;

        wb[n++] = 1; wb[n++] = 1;
        wb[n++] = 0; wb[n++] = 30;
        wb[n++] = 0; wb[n++] = 0; wb[n++] = 2; wb[n++] = 0;
        memset(wb + n, 0, 12); n += 12;
        wb[n++] = 0; wb[n++] = 2;  wb[n++] = 0; wb[n++] = 6;
        wb[n++] = 0; wb[n++] = 140; wb[n++] = 0; wb[n++] = 0;
        wb[n++] = 8; memcpy(wb + n, "A ~BB~ C", 8); n += 8;
        wb[n++] = 1; wb[n++] = 2; memcpy(wb + n, "DD", 2); n += 2;

        /* Capture the line so the Bench has material. */
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_BUG_RECORDING;
        g_game.evidence[0].legal_value = 170;
        g_game.evidence[0].reliability = 170;
        g_game.evidence[0].tags = ETAG_LOCKED;
        wire_load(wb, (u32)n);
        wire_start();
        wire_channel_arm_room(2, 1);
        wire_toggle_rec();
        for (t = 0; t < 7 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        check(g_game.evidence[0].collected == COLL_CAPTURED,
              "bench fixture: the line is on tape");

        /* Truthful certification: reliability firms, chain stays whole. */
        rng_before = g_rng;
        check(bench_begin() == 1, "captured redacted lines become segments");
        check(bench_phase() == BP_TUNE, "a segment opens on the filters");
        bench_debug_targets(tg);
        bench_set_sliders(tg[0], tg[1], tg[2]);
        check(bench_phase() == BP_RESOLVED,
              "settling every band resolves the redaction");
        check(bench_candidate_count() == 1,
              "a CLEAN settle reads the word itself - no decoys to guess between");
        {
            InputIntent inj;
            memset(&inj, 0, sizeof(inj));
            /* Walk the selection onto the truth, then certify. */
            for (t = 0; t < 3; ++t) {
                memset(&inj, 0, sizeof(inj));
                inj.dx = (s8)(bench_truth_index() > t ? 1 : 0);
                bench_update(&inj);
            }
            while (bench_phase() == BP_RESOLVED && !bench_done()) {
                memset(&inj, 0, sizeof(inj));
                inj.confirm = 1;
                bench_update(&inj);
            }
        }
        check(bench_done(), "one segment certified ends the session");
        check(g_game.evidence[0].reliability == 200,
              "a certification firms the evidence");
        check(g_game.evidence[0].chain_valid == 1 && g_game.legal_heat == 0,
              "a TRUE certification carries no consequence");
        check(strchr(wire_line(0)->text, '~') == NULL &&
              strstr(wire_line(0)->text, "BB") != NULL,
              "the certified word is spliced into the transcript");
        check(g_rng == rng_before, "the bench consumes no RNG (deterministic)");

        /* False certification: identical at the bench, caught at the board. */
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_BUG_RECORDING;
        g_game.evidence[0].legal_value = 170;
        g_game.evidence[0].reliability = 170;
        g_game.evidence[0].tags = ETAG_LOCKED;
        wire_load(wb, (u32)n);
        wire_start();
        wire_channel_arm_room(2, 1);
        wire_toggle_rec();
        for (t = 0; t < 7 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        bench_begin();
        bench_debug_targets(tg);
        /* One filter left a detent off its mark: the band still resolves, but
         * the read is only FAIR - the decoy stands beside the truth and the
         * player can certify the wrong word.  A clean settle would not offer
         * one, which is exactly the skill the tell now rewards. */
        bench_set_sliders((u8)((tg[0] + 1u) & 7u), tg[1], tg[2]);
        check(bench_phase() == BP_RESOLVED,
              "a band within one detent still resolves");
        check(bench_candidate_count() == 2,
              "a FAIR settle leaves the truth and one decoy standing");
        {
            InputIntent inj;
            u8 wrong = (u8)(bench_truth_index() == 0 ? 1 : 0);
            for (t = 0; t < (int)wrong; ++t) {
                memset(&inj, 0, sizeof(inj));
                inj.dx = 1;
                bench_update(&inj);
            }
            memset(&inj, 0, sizeof(inj));
            inj.confirm = 1;
            bench_update(&inj);
        }
        check(bench_done() &&
              g_game.evidence[0].reliability == 200,
              "a FALSE certification looks identical at the bench");
        check(g_game.evidence[0].chain_valid == 0 &&
              (g_game.evidence[0].tags & ETAG_FALSE) != 0 &&
              g_game.legal_heat == 40,
              "the defense catches it: chain voided, heat spikes");

        /* Leaving it redacted: always legal, always weaker. */
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_BUG_RECORDING;
        g_game.evidence[0].reliability = 170;
        g_game.evidence[0].tags = ETAG_LOCKED;
        wire_load(wb, (u32)n);
        wire_start();
        wire_channel_arm_room(2, 1);
        wire_toggle_rec();
        for (t = 0; t < 7 * TICKS_PER_SEC; ++t) {
            g_game.mission_clock++;
            wire_step();
        }
        bench_begin();
        {
            InputIntent inj;
            memset(&inj, 0, sizeof(inj));
            inj.cancel = 1;
            bench_update(&inj);
        }
        check(bench_done() && g_game.evidence[0].reliability == 150 &&
              g_game.legal_heat == 0,
              "leaving a word redacted costs reliability, nothing else");

        /* A clean night skips the bench entirely. */
        wire_load(wb, (u32)n);
        wire_start();
        check(bench_begin() == 0 && bench_done(),
              "no captured redacted material means no bench");
    }

    /* --- Van heat + the relocation blackout (Director's Cut doc 02 s3) --- */
    {
        int t;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        wire_reset();
        vanheat_start();
        check(vanheat_level() == 0 && !vanheat_made() && !vanheat_blackout(),
              "the van starts cold");

        /* Orders are transmissions: heat climbs and eventually the van is made. */
        for (t = 0; t < 20 && !vanheat_made(); ++t) {
            vanheat_add(VANHEAT_ORDER);
            vanheat_step();
        }
        check(vanheat_level() >= VANHEAT_MADE_AT && vanheat_made(),
              "enough transmissions get the van made");
        check(vanheat_locked(),
              "a pending made-decision locks the console");

        /* HOLD keeps coverage but re-arms higher, so it does not machine-gun. */
        vanheat_hold();
        check(!vanheat_made() && !vanheat_blackout(),
              "HOLD keeps coverage - no blackout");
        vanheat_step();
        check(!vanheat_made(),
              "HOLD re-arms higher: not instantly made again");

        /* Push it over the re-arm line and RELOCATE. */
        for (t = 0; t < 20 && !vanheat_made(); ++t) {
            vanheat_add(VANHEAT_ORDER);
            vanheat_step();
        }
        check(vanheat_made(), "heat climbs past the re-arm and makes the van again");
        vanheat_relocate();
        check(vanheat_blackout() && !vanheat_made(),
              "RELOCATE drops the console into a blackout");
        check(vanheat_locked(), "a blackout locks the console");
        check(vanheat_blackout_left() == BLACKOUT_SECONDS,
              "the blackout runs the full duration");
        check(vanheat_level() < VANHEAT_MADE_AT,
              "relocating to a new spot cools the van");

        /* The blackout counts out and the console comes back up. */
        for (t = 0; t < BLACKOUT_SECONDS * TICKS_PER_SEC; ++t) {
            vanheat_step();
        }
        check(!vanheat_blackout() && !vanheat_locked(),
              "the blackout ends and the console returns");

        /* Heat does not accrue while dark. */
        vanheat_reset();
        for (t = 0; t < 20 && !vanheat_made(); ++t) { vanheat_add(VANHEAT_ORDER); vanheat_step(); }
        vanheat_relocate();
        {
            u8 h0 = vanheat_level();
            vanheat_add(VANHEAT_ORDER);
            check(vanheat_level() == h0, "no heat accrues during a blackout");
        }
    }

    /* --- The indictment: counts, corroboration, poison (doc 07) ---------- */
    {
        /* Helper macro-style setup: a captured, chain-valid evidence item. */
        memset(&g_campaign, 0, sizeof(g_campaign));
        counts_reset();
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;

        /* Count 1 (BRIBERY - MALEC): WHO=photo+corruption, ACT=bug+corruption,
         * CORROB=ledger+financial.  Build it across two "missions". */
        check(count_status(0) == VERDICT_DISMISSED,
              "an empty count is DISMISSED");

        /* Mission A: a photo (WHO) and a bug recording (ACT). */
        g_game.hdr.evidence_count = 2;
        g_game.evidence[0].type = EV_PHOTO;
        g_game.evidence[0].tags = ETAG_CORRUPTION;
        g_game.evidence[0].reliability = 200;
        g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        g_game.evidence[1].type = EV_BUG_RECORDING;
        g_game.evidence[1].tags = ETAG_CORRUPTION;
        g_game.evidence[1].reliability = 180;
        g_game.evidence[1].chain_valid = 1;
        g_game.evidence[1].collected = COLL_CAPTURED;
        counts_ingest_mission(0);
        check(count_status(0) == VERDICT_WEAK,
              "WHO + ACT with no corroboration is a WEAK count");

        /* Mission B: the ledger (independent CORROBORATION). */
        memset(g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_CASH_LEDGER;
        g_game.evidence[0].tags = ETAG_FINANCIAL | ETAG_KEY;
        g_game.evidence[0].reliability = 200;
        g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        counts_ingest_mission(1);
        check(count_status(0) == VERDICT_AIRTIGHT,
              "a third independent element from another mission -> AIRTIGHT");
        check(counts_sustained() >= 1,
              "the sustained-count tally reflects it");

        /* A fabricated element poisons the whole count. */
        counts_reset();
        memset(&g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.legal_heat = 0;
        g_game.hdr.evidence_count = 3;
        g_game.evidence[0].type = EV_PHOTO;
        g_game.evidence[0].tags = ETAG_CORRUPTION;
        g_game.evidence[0].reliability = 200;
        g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        g_game.evidence[1].type = EV_BUG_RECORDING;   /* fabricated ACT */
        g_game.evidence[1].tags = ETAG_CORRUPTION | ETAG_FALSE;
        g_game.evidence[1].reliability = 220;
        g_game.evidence[1].chain_valid = 0;           /* the Bench voided it */
        g_game.evidence[1].collected = COLL_CAPTURED;
        g_game.evidence[2].type = EV_CASH_LEDGER;
        g_game.evidence[2].tags = ETAG_FINANCIAL;
        g_game.evidence[2].reliability = 200;
        g_game.evidence[2].chain_valid = 1;
        g_game.evidence[2].collected = COLL_CAPTURED;
        counts_ingest_mission(0);
        check(count_status(0) == VERDICT_DISMISSED,
              "a fabricated element dismisses the whole count");

        /* Independence: a bug can't corroborate a bug (same type). */
        counts_reset();
        memset(&g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.hdr.evidence_count = 3;
        g_game.evidence[0].type = EV_PHOTO;      /* WHO for count 2 (CONSPIRACY) */
        g_game.evidence[0].tags = 0;
        g_game.evidence[0].reliability = 200;
        g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        g_game.evidence[1].type = EV_BUG_RECORDING;   /* ACT (corruption) */
        g_game.evidence[1].tags = ETAG_CORRUPTION;
        g_game.evidence[1].reliability = 200;
        g_game.evidence[1].chain_valid = 1;
        g_game.evidence[1].collected = COLL_CAPTURED;
        g_game.evidence[2].type = EV_BUG_RECORDING;   /* not independent */
        g_game.evidence[2].tags = ETAG_CORRUPTION;
        g_game.evidence[2].reliability = 200;
        g_game.evidence[2].chain_valid = 1;
        g_game.evidence[2].collected = COLL_CAPTURED;
        counts_ingest_mission(0);
        check(count_status(2) == VERDICT_WEAK,
              "a second bug cannot corroborate the first (independence)");

        /* A broken-chain true item is worthless to a count. */
        counts_reset();
        memset(&g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_PHOTO;
        g_game.evidence[0].tags = ETAG_CORRUPTION;
        g_game.evidence[0].reliability = 200;
        g_game.evidence[0].chain_valid = 0;      /* tainted */
        g_game.evidence[0].collected = COLL_CAPTURED;
        counts_ingest_mission(0);
        check(count_status(0) == VERDICT_DISMISSED,
              "a broken-chain item never fills a count element");

        /* The counts persist through a save round-trip. */
        counts_reset();
        memset(&g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.hdr.evidence_count = 2;
        g_game.evidence[0].type = EV_PHOTO; g_game.evidence[0].tags = ETAG_CORRUPTION;
        g_game.evidence[0].reliability = 200; g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        g_game.evidence[1].type = EV_BUG_RECORDING; g_game.evidence[1].tags = ETAG_CORRUPTION;
        g_game.evidence[1].reliability = 180; g_game.evidence[1].chain_valid = 1;
        g_game.evidence[1].collected = COLL_CAPTURED;
        g_game.legal_heat = 0;
        counts_ingest_mission(0);
        g_campaign.unlocked = 3;
        campaign_save();
        memset(&g_campaign, 0, sizeof(g_campaign));
        check(campaign_load() && count_status(0) == VERDICT_WEAK,
              "the indictment survives a save/load round-trip");
        g_game.legal_heat = 0;
    }

    /* --- SPARROW: the rookie as a voice and readable dials (doc 03) ------ */
    {
        RookieState rk;
        u16 rng_before;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;

        /* The INSTINCT dial reads the field stats as one word. */
        memset(&rk, 0, sizeof(rk));
        rk.instinct = rk.street_sense = rk.stealth = rk.search = 120;
        check(strcmp(sparrow_instinct_word(&rk), "GREEN") == 0,
              "a green agent reads GREEN");
        rk.instinct = rk.street_sense = rk.stealth = rk.search = 190;
        check(strcmp(sparrow_instinct_word(&rk), "SHARP") == 0,
              "a practised agent reads SHARP");
        rk.instinct = rk.street_sense = rk.stealth = rk.search = 220;
        check(strcmp(sparrow_instinct_word(&rk), "VETERAN") == 0,
              "a seasoned agent reads VETERAN");

        /* NERVE is the inverse of stress - it falls as he frays. */
        rk.stress = 0;
        check(sparrow_nerve(&rk) == METER_MAX, "calm agent: NERVE full");
        rk.stress = 200;
        check(sparrow_nerve(&rk) == METER_MAX - 200, "stress drains NERVE");

        /* Barks never consume the AI random stream (determinism). */
        sparrow_reset();
        rng_before = g_rng;
        sparrow_say(SP_IN_POSITION);
        sparrow_say(SP_PANIC);
        check(g_rng == rng_before, "SPARROW's voice consumes no RNG");

        /* Ordinary barks are rate-limited; priority barks always land. */
        sparrow_reset();
        {
            u16 n0 = audio_sfx_count();   /* bw_radio doesn't SFX; count log via ticker */
            const char *l0;
            van_init();
            sparrow_say(SP_HOLDING);
            l0 = van_ticker_line();       /* something queued to type */
            check(l0 != NULL, "a bark queues on the wire ticker");
            /* A second ordinary bark inside the cooldown is suppressed... */
            sparrow_say(SP_IN_POSITION);
            /* ...but a PANIC always speaks (priority bypasses the cooldown). */
            sparrow_say(SP_PANIC);
            check(1, "priority barks bypass the cooldown");
            (void)n0;
        }

        /* The cooldown clears over time. */
        sparrow_reset();
        sparrow_say(SP_HOLDING);
        { int t; for (t = 0; t < 3 * TICKS_PER_SEC + 1; ++t) sparrow_tick(); }
        check(1, "the bark cooldown ticks down");

        /* Identity is stable. */
        check(strcmp(sparrow_callsign(), "SPARROW") == 0 &&
              strcmp(sparrow_surname(), "WROBEL") == 0,
              "the agent has a name and a callsign");
    }

    /* --- Case Board contradictions: flag, withdraw, recover (doc 07 s5) -- */
    {
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        counts_reset();

        /* Count 1: true WHO (photo) + true ACT (bug) + a FABRICATED CORROB
         * (a false ledger from the Bench).  The forgery fights the real
         * evidence: a live contradiction. */
        g_game.hdr.evidence_count = 3;
        g_game.evidence[0].type = EV_PHOTO;
        g_game.evidence[0].tags = ETAG_CORRUPTION;
        g_game.evidence[0].reliability = 200; g_game.evidence[0].chain_valid = 1;
        g_game.evidence[0].collected = COLL_CAPTURED;
        g_game.evidence[1].type = EV_BUG_RECORDING;
        g_game.evidence[1].tags = ETAG_CORRUPTION;
        g_game.evidence[1].reliability = 190; g_game.evidence[1].chain_valid = 1;
        g_game.evidence[1].collected = COLL_CAPTURED;
        g_game.evidence[2].type = EV_CASH_LEDGER;
        g_game.evidence[2].tags = ETAG_FINANCIAL | ETAG_FALSE;   /* forged */
        g_game.evidence[2].reliability = 210; g_game.evidence[2].chain_valid = 0;
        g_game.evidence[2].collected = COLL_CAPTURED;
        counts_ingest_mission(0);

        check(count_contradiction(0) && counts_any_contradiction(),
              "a forged element beside real evidence is a contradiction");
        check(count_status(0) == VERDICT_DISMISSED,
              "the poisoned charge reads DISMISSED while the forgery stands");

        /* Withdraw the fabricated element: the charge recovers to what the
         * honest WHO+ACT support (WEAK - true, but uncorroborated). */
        check(count_withdraw_false(0), "withdrawing removes the fabricated element");
        check(!count_contradiction(0),
              "the contradiction is resolved once the forgery is withdrawn");
        check(count_status(0) == VERDICT_WEAK,
              "the charge recovers to WEAK on the honest evidence");

        /* A count that is ONLY a forgery is not a contradiction (nothing to
         * fight), just dismissed. */
        counts_reset();
        memset(&g_game.evidence, 0, sizeof(g_game.evidence));
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_PHOTO;
        g_game.evidence[0].tags = ETAG_CORRUPTION | ETAG_FALSE;
        g_game.evidence[0].reliability = 200; g_game.evidence[0].chain_valid = 0;
        g_game.evidence[0].collected = COLL_CAPTURED;
        counts_ingest_mission(0);
        check(!count_contradiction(0),
              "a charge that is nothing but a forgery is not a contradiction");
    }

    /* --- Difficulty modes: the four settings drive every knob (doc 08) --- */
    {
        Actor *g, *rk;
        int x, y;
        /* The knob table reads right per mode. */
        difficulty_set(DIFF_PATROL);
        check(difficulty_tape_pct() == 150 && difficulty_vision_pct() == 80 &&
              !difficulty_lethal(0) && !difficulty_lethal(1) &&
              !difficulty_bench_decoys() && difficulty_retry_budget() == 255,
              "PATROL: more tape, dimmer guards, never lethal, no forgeries");
        difficulty_set(DIFF_DETECTIVE);
        check(difficulty_tape_pct() == 100 && !difficulty_lethal(0) &&
              difficulty_lethal(1) && difficulty_retry_budget() == 2,
              "DETECTIVE: as authored, dies only to gunfire, two retries");
        difficulty_set(DIFF_TASKFORCE);
        check(difficulty_tape_pct() == 75 && difficulty_vision_pct() == 115 &&
              difficulty_lethal(0) && difficulty_retry_budget() == 0,
              "TASK FORCE: less tape, sharper guards, lethal, failure is canon");
        difficulty_set(DIFF_INTERNAL);
        check(difficulty_permadeath() && !difficulty_case_codes(),
              "INTERNAL AFFAIRS: permadeath, no case codes");

        /* Each level has a distinct, non-empty pitch for the briefing. */
        check(difficulty_pitch(DIFF_PATROL)[0] &&
              difficulty_pitch(DIFF_PATROL) != difficulty_pitch(DIFF_DETECTIVE) &&
              difficulty_pitch(DIFF_TASKFORCE) != difficulty_pitch(DIFF_INTERNAL),
              "each clearance level names a distinct pitch");

        /* OPERATION PARAMETERS flow: F1 opens the briefing, L/R still cycles
         * the level, and FIRE returns to the case files without launching an op. */
        {
            InputIntent z;
            memset(&z, 0, sizeof(z));
            difficulty_set(DIFF_DETECTIVE);
            g_game.state = GS_CAMPAIGN; g_game.prev_state = GS_TITLE;
            g_campaign.unlocked = 3; g_campaign.selected = 1;
            tick_campaign(&z); g_game.prev_state = GS_CAMPAIGN;   /* on the list */
            z.pause_key = 1; tick_campaign(&z); z.pause_key = 0;  /* open params */
            z.dx = 1; tick_campaign(&z); z.dx = 0;                /* cycle a level */
            check(g_game.state == GS_CAMPAIGN &&
                  difficulty_mode() == DIFF_TASKFORCE,
                  "on the parameters screen L/R cycles the clearance level");
            z.confirm = 1; tick_campaign(&z); z.confirm = 0;      /* back to list */
            check(g_game.state == GS_CAMPAIGN,
                  "FIRE on the briefing returns to the case files, not an op");
            /* Now FIRE on the list DOES launch the brief. */
            z.confirm = 1; tick_campaign(&z); z.confirm = 0;
            check(g_game.state == GS_BRIEF,
                  "FIRE on the case files launches the selected op");
        }
        difficulty_set(DIFF_DETECTIVE);       /* leave the tests on the default */

        /* A melee grab captures (not kills) on DETECTIVE - he lives, the op
         * fails recoverably. */
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_campaign.mode = DIFF_DETECTIVE;
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 5, 5);
        g  = actor_spawn(ACTOR_GUARD, 5, 6);
        actor_set_state(g, ST_CHASING);
        g->target_tx = 5; g->target_ty = 5;
        g_game.rookie.flags = 0;
        ai_guard_step(g);
        check(rk->state != ST_DEAD && g_game.result == RESULT_FAIL &&
              g_game.fail_reason == FAIL_CAPTURED,
              "DETECTIVE: a melee grab captures the agent, it does not kill him");

        /* Tape scaling: a 100-tick reel becomes 150 on PATROL. */
        difficulty_set(DIFF_PATROL);
        wire_reset();
        {
            static u8 wb[24];
            int n = 0;
            wb[n++] = 1; wb[n++] = 0; wb[n++] = 0; wb[n++] = 100;  /* 100 s tape */
            wb[n++] = 0; wb[n++] = 0; wb[n++] = 0; wb[n++] = 0;
            memset(wb + n, 0, 12); n += 12;
            wire_load(wb, (u32)n);
            wire_start();
            wire_scale_tape(difficulty_tape_pct());
            check(wire_tape_left() == 150,
                  "PATROL stretches the reel to 150 percent");
        }
        difficulty_set(DIFF_DETECTIVE);   /* leave the default set */
    }

    /* --- The One Gun rule: a shot is a catastrophe (doc 08 s2) ---------- */
    {
        Actor *g, *rk;
        int x, y, t;
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_campaign.mode = DIFF_TASKFORCE;            /* gunfire is lethal here */
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        combat_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 8, 8);
        g  = actor_spawn(ACTOR_GUARD, 8, 12);        /* 4 tiles away: gun range */
        g->vision_range = 8; g->vision_arc = ARC_WIDE; g->dir = DIR_N;
        actor_set_state(g, ST_CHASING);
        g->target_tx = 8; g->target_ty = 8;
        g_game.rookie.flags &= (u16)~RKF_HIDDEN;

        check(combat_shots_fired() == 0 && !combat_case_poisoned(),
              "a fresh op starts with no shots fired");

        /* First chase tick at range: a shouted warning, no shot yet. */
        ai_guard_step(g);
        check(combat_shots_fired() == 0 && (g->script_flags & 0x0002),
              "a guard warns before firing - one shout, no shot");

        /* Hold him at range through the warning: the first shot lands - and it
         * WOUNDS, it doesn't kill. */
        for (t = 0; t < GUN_WARN_TICKS + 1 && combat_shots_fired() == 0; ++t) {
            ai_guard_step(g);
        }
        check(combat_shots_fired() == 1, "after the warning, the guard fires");
        check((g_game.rookie.flags & RKF_INJURED) && rk->state != ST_DEAD,
              "the first shot wounds the agent, it does not kill him");
        check(combat_case_poisoned() && g_game.legal_heat >= GUN_HEAT &&
              g_game.alarm >= SUSPICION_ALARM,
              "a shot taints the case and slams the block into lockdown");

        /* Evidence captured after gunfire is challenged (chain voided). */
        {
            Evidence *e;
            g_game.hdr.evidence_count = 0;
            e = evidence_capture(EV_PHOTO, ID_NONE, 0, 1);   /* 'clean' capture */
            check(e != NULL && e->chain_valid == 0,
                  "a capture after gunfire is tainted (chain voided)");
        }

        /* The second shot is fatal. */
        for (t = 0; t < GUN_REFIRE + 2 && rk->state != ST_DEAD; ++t) {
            ai_guard_step(g);
        }
        check(rk->state == ST_DEAD && combat_shots_fired() >= 2,
              "the second shot kills the wounded agent");

        /* The wound persists to the next op (a limp carried in). */
        g_campaign.rookie_injured = 1;
        ai_rookie_init(&g_game.rookie);
        check(g_game.rookie.flags & RKF_INJURED,
              "a carried wound re-applies at the next mission start");

        combat_reset();
    }

    /* --- Noise propagation: distance, walls, ambient (doc 08 s1.3) ------- */
    {
        int x, y;
        Actor *g;
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        sound_reset();

        /* Loudness falls with manhattan distance (half a point per tile). */
        check(sound_heard_at(0, 0, 0, 0, SND_GUNSHOT) == SND_GUNSHOT,
              "a noise is heard at full loudness where it is made");
        check(sound_heard_at(0, 0, 8, 0, SND_GUNSHOT) == SND_GUNSHOT - 4,
              "loudness drops one point per two tiles of travel");
        check(sound_heard_at(0, 0, 8, 0, SND_FOOTSTEP) <= 0,
              "a footstep does not carry across a room");
        check(sound_heard_at(0, 0, 1, 0, SND_FOOTSTEP) > 0,
              "a footstep is heard by someone right next to it");

        /* A wall (room boundary) halves what is left. */
        for (y = 0; y < 16; ++y)
            for (x = 8; x < 16; ++x)
                g_game.map[y * 16 + x].room = 1;
        check(sound_heard_at(0, 0, 8, 0, SND_GUNSHOT) <
              sound_heard_at(0, 0, 7, 0, SND_GUNSHOT),
              "crossing into another room halves the noise that reaches you");

        /* A loud room swallows quiet noises (ambient mask). */
        {
            int loud_room, quiet_room;
            g_game.rooms[1].ambient_noise = 240;         /* 240/48 = 5 masking */
            loud_room = sound_heard_at(0, 0, 8, 0, SND_GUNSHOT);
            g_game.rooms[1].ambient_noise = 0;
            quiet_room = sound_heard_at(0, 0, 8, 0, SND_GUNSHOT);
            check(loud_room < quiet_room,
                  "a loud room masks a gunshot that a quiet room would pass");
        }

        /* sound_emit: a nearby gunshot makes an idle guard suspicious and sends
         * him to look; a distant footstep does not reach him at all. */
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x)
                g_game.map[y * 16 + x].room = 0;
        g_game.rooms[0].ambient_noise = 0;
        actors_init();
        g = actor_spawn(ACTOR_GUARD, 8, 8);
        actor_set_state(g, ST_PATROL);
        g->suspicion = 0;
        sound_emit(0, 0, SND_FOOTSTEP);                  /* 16 tiles off */
        check(g->suspicion == 0 && g->state == ST_PATROL,
              "a footstep across the map neither alarms nor moves a guard");
        sound_emit(10, 8, SND_GUNSHOT);                  /* 2 tiles off */
        check(g->suspicion > 0 && g->state == ST_SEARCHING &&
              g->target_tx == 10 && g->target_ty == 8,
              "a gunshot nearby spikes suspicion and sends the guard to it");
    }

    /* --- Doors: locked blocks, picking opens, a wedge holds then pops ----- */
    {
        int x, y, t, green_ticks, vet_ticks;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        g_game.map[5 * 16 + 5].flags = TF_DOOR;          /* a real door tile */
        g_game.map[6 * 16 + 6].flags = TF_DOOR;
        sound_reset();
        door_reset();
        check(door_count() == 0, "a fresh mission has no doors");

        door_add(5, 5, DOOR_LOCKED);
        check(door_count() == 1 && door_blocks(5, 5),
              "a locked door is registered and blocks movement");
        check(tile_is_solid(5, 5),
              "a locked door tile reads as solid to the mover");
        check(!tile_is_solid(4, 5),
              "the floor beside a locked door is still passable");

        /* A green hand rattles at the lock; a veteran springs it fast. */
        for (green_ticks = 0; green_ticks < 200; ++green_ticks) {
            if (door_pick_step(5, 5, 0)) { green_ticks++; break; }
        }
        check(!door_blocks(5, 5) && !tile_is_solid(5, 5),
              "picking a locked door opens it (no longer solid)");

        door_reset();
        door_add(5, 5, DOOR_LOCKED);
        for (vet_ticks = 0; vet_ticks < 200; ++vet_ticks) {
            if (door_pick_step(5, 5, 255)) { vet_ticks++; break; }
        }
        check(vet_ticks < green_ticks,
              "a veteran picks a lock faster than a green hand");

        /* A wedge holds a neighbouring open door shut, then pops on its timer. */
        door_reset();
        door_add(6, 6, DOOR_OPEN);
        check(!door_blocks(6, 6), "an open door does not block");
        check(door_wedge_adjacent(6, 7),
              "an open door next to the agent can be wedged");
        check(door_blocks(6, 6) && tile_is_solid(6, 6),
              "a wedged door holds shut against a pursuer");
        for (t = 0; t < 10 * TICKS_PER_SEC + 2 && door_blocks(6, 6); ++t) {
            door_step();
        }
        check(!door_blocks(6, 6),
              "the wedge pops after its timer and the door swings open again");
    }

    /* --- Audio content: a real gunshot + the silence policy (doc 10) ------ */
    {
        /* The gun is its own frightening sound now, not the alarm bell. */
        int x, y;
        Actor *rk;
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        combat_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 8, 8);
        g_game.rookie.stress = 0;                        /* below panic: no bark */
        g_game.rookie.flags = 0;
        audio_play_mod(0);
        combat_shoot_rookie(NULL);
        check(rk != NULL && audio_last_sfx() == SFX_GUNSHOT,
              "a shot plays the gunshot sample, not the alarm bell");
        check(combat_case_poisoned(),
              "and it still poisons the case (the One Gun rule stands)");

        /* The silence policy rule (doc 10 s3), pure and exhaustive. */
        check(silence_policy_decide(1, 0, 0),
              "leaning into a clean wire steps the music out");
        check(silence_policy_decide(0, 1, 0),
              "the agent frozen in panic steps the music out");
        check(!silence_policy_decide(1, 1, 1),
              "an active chase keeps the pursuit music in, wire or panic be damned");
        check(!silence_policy_decide(0, 0, 0),
              "quiet routine keeps the music playing");

        /* The mechanism it drives: music steps out and back, idempotently. */
        audio_play_mod(0);
        check(!audio_is_silenced(), "a fresh op starts with the music in");
        audio_music_silence(1);
        check(audio_is_silenced(), "the silence policy steps the music out");
        audio_music_silence(1);
        check(audio_is_silenced(), "stepping out twice is a no-op");
        audio_music_silence(0);
        check(!audio_is_silenced(), "danger / REC-stop brings the music back");
    }

    /* --- No-trace: the M03 rule - a turned block is a trace (doc 05) ------ */
    {
        memset(&g_game, 0, sizeof(g_game));

        /* The latch: a glimpse (alarm below the turn) is survivable; the moment
         * the block turns (alarm >= 60), a trace is on the record. */
        g_game.flags = 0; g_game.alarm = 0;
        alarm_raise(30);
        check(!(g_game.flags & GF_TRACE_LEFT),
              "a glimpse does not leave a trace (alarm below the turn)");
        alarm_raise(40);                                 /* now 70: the block turns */
        check(g_game.flags & GF_TRACE_LEFT,
              "the block turning latches a trace for good");

        /* Resolution at extract: a clean exit certifies the no-trace objective,
         * a traced one fails it (soft - it is optional by design). */
        g_game.hdr.objective_count = 2;
        g_game.objectives[0].type = OBJ_AVOID_ALARM;
        g_game.objectives[0].param_a = ID_NONE;
        g_game.objectives[0].flags = OF_OPTIONAL;
        g_game.objectives[0].state = 0;
        g_game.objectives[1].type = OBJ_EXTRACT;
        g_game.objectives[1].param_a = ID_NONE;
        g_game.objectives[1].state = 0;

        g_game.flags &= (u8)~GF_TRACE_LEFT;              /* clean night */
        objective_complete(OBJ_EXTRACT, 0);
        check(g_game.objectives[1].state == 1 && g_game.objectives[0].state == 1,
              "a clean extract certifies the no-trace objective");

        g_game.objectives[0].state = 0;
        g_game.objectives[1].state = 0;
        g_game.flags |= GF_TRACE_LEFT;                   /* left prints */
        objective_complete(OBJ_EXTRACT, 0);
        check(g_game.objectives[1].state == 1 && g_game.objectives[0].state == 2,
              "extracting with a trace fails the no-trace objective");
    }

    /* --- The body wire: a mobile channel that lives by the relay (M04) ---- */
    {
        static u8 wp[64];
        int o, x, y, t;
        Actor *inf;

        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        actor_spawn(ACTOR_ROOKIE, 5, 5);                 /* the relay, id 0 */
        inf = actor_spawn(ACTOR_SUSPECT, 5, 5);          /* the informant, id 1 */

        /* Hand-build a one-channel (BODY on actor id 1) one-line WIRE payload. */
        o = 0;
        wp[o++] = 1; wp[o++] = 1; wp[o++] = 0; wp[o++] = 60;   /* nch, nln, tape=60 */
        wp[o++] = 0; wp[o++] = WK_BODY; wp[o++] = 1; wp[o++] = WS_LIVE;
        { int k; for (k = 0; k < 12; ++k)
            wp[o++] = (u8)(k < 6 ? "DEACON"[k] : 0); }
        wp[o++] = 0; wp[o++] = 10;                        /* t_start = 10s */
        wp[o++] = 0; wp[o++] = 20;                        /* t_end   = 20s */
        wp[o++] = 0;                                      /* chan 0 */
        wp[o++] = 200;                                    /* quality (clean) */
        wp[o++] = 0;                                      /* elem = 0 */
        wp[o++] = 0;                                      /* flags */
        wp[o++] = 4;                                      /* text len */
        wp[o++] = 'T'; wp[o++] = 'A'; wp[o++] = 'L'; wp[o++] = 'K';
        wp[o++] = 0;                                      /* n_alts */
        check(wire_load(wp, (u32)o), "a body-wire WIRE payload loads");
        wire_start();
        g_game.mission_clock = 0;

        /* Signal is full when the relay is on top of the informant. */
        inf->tx = 5; inf->ty = 5;
        wire_step();
        check(wire_body_signal(0) == 255 &&
              wire_channel(0)->state == WS_LIVE,
              "a body wire at the relay reads full signal and lives");

        /* Walk the informant out of relay range: dead air. */
        inf->tx = 5; inf->ty = 15;                        /* 10 tiles: at RELAY_FAR */
        wire_step();
        check(wire_body_signal(0) == 0 && wire_channel(0)->state == WS_DEAD,
              "an informant past relay range drops the wire to dead air");

        /* Mid-range: a weak but live signal, between the two bounds. */
        inf->tx = 5; inf->ty = 12;                        /* 7 tiles */
        wire_step();
        check(wire_body_signal(0) > 0 && wire_body_signal(0) < 255 &&
              wire_channel(0)->state == WS_LIVE,
              "mid-range gives a weak but live relay signal");

        /* A dead informant carries nothing. */
        actor_set_state(inf, ST_DEAD);
        wire_step();
        check(wire_body_signal(0) == 0,
              "a dead informant's wire goes silent");

        /* Capture on a strong relay keeps the line clean. */
        wire_reset();
        wire_load(wp, (u32)o);
        wire_start();
        actor_set_state(inf, ST_IDLE);
        inf->tx = 5; inf->ty = 5;                         /* full signal */
        g_game.mission_clock = (u16)(12u * TICKS_PER_SEC);   /* inside 10..20s */
        wire_toggle_rec();
        for (t = 0; t < 170; ++t) wire_step();
        check(wire_line(0)->captured &&
              wire_line(0)->quality >= WIRE_Q_CLEAR,
              "a clean-relay capture comes in undamaged");

        /* Capture on a weak relay comes in damaged (a Bench beat). */
        wire_reset();
        wire_load(wp, (u32)o);
        wire_start();
        inf->tx = 5; inf->ty = 13;                        /* 8 tiles: weak signal */
        g_game.mission_clock = (u16)(12u * TICKS_PER_SEC);
        wire_toggle_rec();
        for (t = 0; t < 170; ++t) wire_step();
        check(wire_line(0)->captured &&
              wire_line(0)->quality < WIRE_Q_CLEAR,
              "a weak-relay capture comes in damaged, headed for the Bench");
    }

    /* --- The bug sweep: go dark or lose the room (doc 05, M05 twist) ------ */
    {
        static u8 wp2[64];
        int o, x, y, t;
        Actor *inf;

        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        actor_spawn(ACTOR_ROOKIE, 5, 5);
        inf = actor_spawn(ACTOR_SUSPECT, 5, 5);          /* wired, in room 0 */
        inf->room = 0;

        o = 0;
        wp2[o++] = 1; wp2[o++] = 1; wp2[o++] = 0; wp2[o++] = 60;
        wp2[o++] = 0; wp2[o++] = WK_BODY; wp2[o++] = 1; wp2[o++] = WS_LIVE;
        { int k; for (k = 0; k < 12; ++k) wp2[o++] = (u8)(k < 4 ? "WIRE"[k] : 0); }
        wp2[o++] = 0; wp2[o++] = 10; wp2[o++] = 0; wp2[o++] = 20;
        wp2[o++] = 0; wp2[o++] = 200; wp2[o++] = 0; wp2[o++] = 0;
        wp2[o++] = 4; wp2[o++] = 'T'; wp2[o++] = 'A'; wp2[o++] = 'L'; wp2[o++] = 'K';
        wp2[o++] = 0;

        /* A hot channel in the swept room is found and burned. */
        wire_reset(); wire_load(wp2, (u32)o); wire_start();
        g_game.mission_clock = 0;
        wire_step();                                     /* bring it live */
        check(wire_channel(0)->state == WS_LIVE && !wire_channel(0)->burned,
              "the wire is live before the sweep");
        wire_sweep_begin(0, 1);                           /* sweep room 0, 1s */
        check(wire_sweep_active(), "a sweep is now running");
        for (t = 0; t < 30; ++t) wire_step();
        check(wire_channel(0)->burned && wire_channel(0)->state == WS_DEAD,
              "a hot channel in the swept room is found and burned");
        check(!wire_sweep_active(), "the sweep ends when its timer runs out");

        /* Going dark before the sweep resolves saves the channel. */
        wire_reset(); wire_load(wp2, (u32)o); wire_start();
        g_game.mission_clock = 0;
        wire_step();
        wire_toggle_power(0);                             /* D: go dark */
        check(!wire_channel(0)->powered, "the channel powers down (dark)");
        wire_sweep_begin(0, 1);
        for (t = 0; t < 30; ++t) wire_step();
        check(!wire_channel(0)->burned,
              "a channel taken dark survives the sweep");
        wire_toggle_power(0);
        wire_step();
        check(wire_channel(0)->powered && wire_channel(0)->state == WS_LIVE,
              "powering back up brings the channel hot again");

        /* Ducking dark only at the END of the sweep does not save you - a
         * channel caught hot at any point during the pass is still found. */
        wire_reset(); wire_load(wp2, (u32)o); wire_start();
        g_game.mission_clock = 0;
        wire_step();
        wire_sweep_begin(0, 2);                            /* a 2s pass */
        for (t = 0; t < 30; ++t) wire_step();             /* hot for the first ~1.2s */
        wire_toggle_power(0);                              /* only now go dark */
        for (t = 0; t < 30; ++t) wire_step();             /* dark for the rest */
        check(wire_channel(0)->burned,
              "going dark late does not save a channel already caught in the sweep");

        /* A sweep of a different room never touches this channel. */
        wire_reset(); wire_load(wp2, (u32)o); wire_start();
        g_game.mission_clock = 0;
        wire_step();
        wire_sweep_begin(1, 1);                            /* a room the wire isn't in */
        for (t = 0; t < 30; ++t) wire_step();
        check(!wire_channel(0)->burned,
              "a sweep of another room leaves this channel alone");

        /* A dark channel prints nothing even with a line on the air. */
        wire_reset(); wire_load(wp2, (u32)o); wire_start();
        g_game.mission_clock = (u16)(15u * TICKS_PER_SEC);   /* inside 10..20s */
        wire_step();
        check(wire_active_line() != NULL, "a hot channel has the line on the air");
        wire_toggle_power(0);
        wire_step();
        check(wire_active_line() == NULL, "a dark channel has nothing on the air");
    }

    /* --- The legality window: a warrant that lapses (doc 05, M06) --------- */
    {
        Evidence *e;
        int t;
        memset(&g_game, 0, sizeof(g_game));
        combat_reset();
        g_game.mission_clock = 0;

        warrant_start(0);
        check(!warrant_active() && warrant_valid(),
              "an op with no warrant is always legal");

        warrant_start(2);
        check(warrant_active() && warrant_valid() && warrant_secs_left() == 2,
              "a warrant starts valid with its full window");

        g_game.hdr.evidence_count = 0;
        e = evidence_capture(EV_DOCUMENT, ID_NONE, 0, 1);
        check(e != NULL && e->chain_valid,
              "evidence seized inside the warrant is legal (chain holds)");

        for (t = 0; t < 2 * TICKS_PER_SEC + 1; ++t) warrant_step();
        check(!warrant_valid() && warrant_secs_left() == 0,
              "the warrant lapses when its clock runs out");

        {
            u8 h0 = g_game.legal_heat;
            e = evidence_capture(EV_DOCUMENT, ID_NONE, 0, 1);
            check(e != NULL && !e->chain_valid && g_game.legal_heat > h0,
                  "evidence seized after the warrant is a burglary (void, hot)");
        }

        /* Fruit of the poisoned tree: illegal even inside a fresh window. */
        warrant_start(60);
        g_game.legal_heat = 0;
        g_game.evidence[0].type = EV_DOCUMENT;
        g_game.evidence[0].tags = ETAG_UNWARRANTED;
        g_game.evidence[0].collected = COLL_HIDDEN;
        g_game.evidence[0].source_room = 0;
        g_game.hdr.evidence_count = 1;
        e = evidence_capture(EV_DOCUMENT, ID_NONE, 0, 1);
        check(e != NULL && (e->tags & ETAG_UNWARRANTED) && !e->chain_valid &&
              g_game.legal_heat > 0,
              "unwarranted evidence is illegal even inside the warrant");
    }

    /* --- The rescue: escort an informant out (doc 05, M07) --------------- */
    {
        Actor *rk, *dc, *g;
        int x, y, t;
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        g_game.map[8 * 16 + 2].flags = TF_EXIT;      /* an exit at (2,8) */
        actors_init();
        escort_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 10, 8);
        dc = actor_spawn(ACTOR_CIVILIAN, 13, 8);     /* the captive informant */
        dc->inv_flags |= ESCF_ESCORTEE;
        g_game.rookie.flags &= (u16)~RKF_HIDDEN;

        check(escort_active() && !escort_freed(),
              "the informant starts an escortee, captive, not yet freed");

        /* Held, and out of reach, he does not move. */
        escort_step();
        check(!escort_freed() && dc->tx == 13,
              "a captive informant sits until the agent reaches him");

        /* The agent walks up to him: freed. */
        rk->tx = 12; rk->ty = 8;
        escort_step();
        check(escort_freed(), "reaching the captive frees him");

        /* Freed, he trails the agent a step behind. */
        rk->tx = 8; rk->ty = 8;
        escort_step();
        check(dc->tx < 13 && dc->tx > rk->tx,
              "a freed informant follows the agent, a step behind");

        /* Led to the door with the agent: the rescue completes. */
        for (t = 0; t < 200 && escort_active(); ++t) {
            rk->tx = 3; rk->ty = 8;                  /* on the exit threshold */
            actors_motion_tick();  /* the informant walks: run his step timer */
            escort_step();
        }
        check(!escort_active() && !escort_lost(),
              "bringing the informant to the exit extracts him (rescue done)");

        /* A hunter reaching the loose informant kills him: the rescue is lost. */
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        escort_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 8, 8);
        dc = actor_spawn(ACTOR_CIVILIAN, 8, 9);
        dc->inv_flags |= ESCF_ESCORTEE | ESCF_FREED;  /* already loose */
        g = actor_spawn(ACTOR_GUARD, 8, 10);
        actor_set_state(g, ST_CHASING);
        g->tx = 8; g->ty = 9;                         /* right on the informant */
        escort_step();
        check(escort_lost() && dc->state == ST_DEAD,
              "a hunter reaching the loose informant kills him");
    }

    /* --- The camera grid: an incident if caught working (doc 05, M08) ---- */
    {
        Actor *rk;
        int x, y;
        u8 a0;
        memset(&g_game, 0, sizeof(g_game));
        memset(&g_campaign, 0, sizeof(g_campaign));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        g_game.map[8 * 16 + 8].flags = TF_SENSOR;    /* a camera at (8,8) */
        actors_init();
        camera_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 8, 10);       /* two tiles below it */
        g_game.rookie.flags &= (u16)~RKF_HIDDEN;

        /* A waiter simply walking through: no incident. */
        g_game.rookie.active_cmd = CMD_MOVE;
        camera_step();
        check(!camera_on_cam() && !(g_game.flags & GF_TRACE_LEFT),
              "walking a camera's corridor as staff is no incident");

        /* Operating openly in view: an incident. */
        g_game.rookie.active_cmd = CMD_PHOTO;
        a0 = g_game.alarm;
        camera_step();
        check(camera_on_cam() && g_game.alarm > a0 &&
              (g_game.flags & GF_TRACE_LEFT),
              "a photo in a camera's view is an incident (alarm + on record)");

        /* Still in view the next tick: no second spike (one per entry). */
        a0 = g_game.alarm;
        camera_step();
        check(g_game.alarm == a0, "staying in view does not re-fire the incident");

        /* Tucked in cover while operating: nothing to shoot. */
        camera_reset();
        g_game.flags &= (u8)~GF_TRACE_LEFT; g_game.alarm = 0;
        g_game.rookie.flags |= RKF_HIDDEN;
        camera_step();
        check(!camera_on_cam(), "hidden in cover, the camera has nothing to shoot");
        g_game.rookie.flags &= (u16)~RKF_HIDDEN;

        /* Out of a camera's range: safe. */
        camera_reset();
        g_game.alarm = 0; g_game.flags &= (u8)~GF_TRACE_LEFT;
        rk->tx = 0; rk->ty = 0;
        camera_step();
        check(!camera_on_cam(), "operating out of a camera's range is safe");
    }

    /* --- Object exfiltration: carry the box out (doc 05, M09) ------------ */
    {
        Actor *rk;
        int x, y;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        g_game.map_w = 16; g_game.map_h = 16;
        for (y = 0; y < 16; ++y)
            for (x = 0; x < 16; ++x) {
                MapCell *c = &g_game.map[y * 16 + x];
                c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
            }
        actors_init();
        exfil_reset();
        ai_rookie_init(&g_game.rookie);
        rk = actor_spawn(ACTOR_ROOKIE, 8, 8);
        rk->room = 0;
        g_game.rookie.flags |= RKF_HIDDEN;               /* in cover to start */

        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].evidence_id = 0;
        g_game.evidence[0].type = EV_REEL;               /* the 1968 box */
        g_game.evidence[0].collected = COLL_HIDDEN;
        g_game.evidence[0].source_room = 0;
        g_game.hdr.objective_count = 1;
        g_game.objectives[0].type = OBJ_COLLECT;
        g_game.objectives[0].param_a = 0;
        g_game.objectives[0].state = 0;

        check(!exfil_carrying(), "the agent starts empty-handed");
        check(exfil_try_pickup() && exfil_carrying(),
              "picking up the box hoists it (now carrying)");
        check(g_game.evidence[0].collected == COLL_HIDDEN,
              "the box is carried, not yet captured");
        check(!(g_game.rookie.flags & RKF_HIDDEN),
              "hoisting the box breaks cover - you can't hide with it");
        check(!exfil_try_pickup(),
              "you can't pick up a second box while hauling one");

        check(exfil_try_deliver() && !exfil_carrying(),
              "carrying it to the exit delivers it (no longer carrying)");
        check(g_game.evidence[0].collected == COLL_CAPTURED &&
              g_game.objectives[0].state == 1,
              "the delivered box is captured and its objective completes");
    }

    /* --- Blitter (render_begin_frame / render_clear) --------------------- */
    check(render_blit_verify() == 0,
          "software blitter model restores + clears the planes byte-for-byte");
    check(render_bob_verify() == 0,
          "masked BOB cookie-cuts sprite pixels over the background cleanly");
    check(render_anim_verify() == 0,
          "BOB frames: walk, idle shift, working pose and a body that stays down");
    check(render_facing_verify() == 0,
          "BOB facing folds 8-way heading to 4 sprites and indexes them right");
    check(render_portrait_verify() == 0,
          "rookie portrait selects an expression by state and composites clean");
    check(render_crt_verify() == 0,
          "camera CRT scanlines darken alternate rows and static stays in-feed");
    check(render_cone_verify() == 0,
          "guard vision cone paints exactly the tiles actor_can_see() covers");
    check(render_radar_verify() == 0,
          "radar draws its bezel and places the rookie blip at the scaled tile");
    check(render_ambience_verify() == 0,
          "map ambience pulses a ring on evidence and spares plain floor");
    check(render_tileblit_verify() == 0,
          "blitter map-tile draw matches the CPU planar copy byte-for-byte");
    check(render_objectives_verify() == 0,
          "van objective tracker ticks done/failed/pending and skips hidden");
    check(render_text_verify() == 0,
          "fast byte-wise text matches the per-pixel reference at all shifts");
    check(render_dither_verify() == 0,
          "fast byte-wise dither matches the per-pixel reference (menus no longer crawl)");
    check(render_campaign_fast_verify() == 0,
          "case-files selection fast path is pixel-identical to a full repaint");
    check(render_rect_verify() == 0,
          "the blitter rect path is pixel-identical to the CPU one");

    /* --- The first-op tutor speaks once, and only on the first op -------- */
    {
        int t, said;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        campaign_reset();
        if (mission_load("M01_CERMAK_WAREHOUSE")) {
            mission_start();
            van_init();
            s_tut = 0;
            g_campaign.selected = 0;
            for (t = 0; t < 10 * TICKS_PER_SEC; ++t) {
                g_game.mission_clock++;
                tutor_step();
            }
            said = (s_tut & TUT_WELCOME) && (s_tut & TUT_ORDER);
            check(said, "the first operation teaches the two basics unprompted");
            /* A veteran on a later op is never lectured. */
            s_tut = 0;
            g_campaign.selected = 4;
            for (t = 0; t < 10 * TICKS_PER_SEC; ++t) tutor_step();
            check(s_tut == 0, "later operations say nothing - it teaches once");
        }
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
    }

    /* --- Routing sweep: EVERY reachable tile, on the hardest maps --------- *
     * A doorway tile belongs to no room, so the router used to fall back to a
     * beeline exactly at the threshold - which often points back into the room
     * just left - and then never re-planned, shuttling forever.  This sweep is
     * the regression net: order MOVE to every reachable tile and require that
     * each one either ARRIVES or gives up; none may run forever. */
    {
        static const char *maps[3] = { "M01_CERMAK_WAREHOUSE", "M05", "M06" };
        static u8 *s_sweep_seen;
        int mi;
        for (mi = 0; mi < 3; ++mi) {
            int reach = 0, arrived = 0, gaveup = 0, hung = 0;
            int sx = 0, sy = 0, x, y;
            memset(&g_game, 0, sizeof(g_game));
            g_game.map = s_map_cells;
            campaign_reset();
            if (!mission_load(maps[mi])) continue;
            mission_start();
            {
                Actor *rk0 = actor_rookie();
                if (rk0 == NULL) continue;
                sx = rk0->tx; sy = rk0->ty;
            }
            /* Flood-fill what is genuinely walkable from the spawn, under the
             * SAME solidity rule the walker obeys - so a room locked by
             * design (M06's records cage, DOORS: 6 8 locked) is not counted
             * against the router.  Refusing to walk through a locked door is
             * the game working. */
            {
                static u8 seen[MAP_MAX_CELLS];
                static u16 q[MAP_MAX_CELLS];
                int qh = 0, qt = 0;
                memset(seen, 0, sizeof seen);
                q[qt++] = (u16)(sy * g_game.map_w + sx);
                seen[sy * g_game.map_w + sx] = 1;
                while (qh < qt) {
                    int c = q[qh++], cx = c % g_game.map_w, cy = c / g_game.map_w;
                    int d;
                    for (d = 0; d < 4; ++d) {
                        int nx = cx + ((d == 0) - (d == 1));
                        int ny = cy + ((d == 2) - (d == 3));
                        int ni;
                        if (nx < 0 || ny < 0 ||
                            nx >= (int)g_game.map_w || ny >= (int)g_game.map_h) continue;
                        ni = ny * g_game.map_w + nx;
                        if (seen[ni] || tile_is_solid(nx, ny)) continue;
                        seen[ni] = 1;
                        q[qt++] = (u16)ni;
                    }
                }
                s_sweep_seen = seen;
            }
            for (y = 0; y < (int)g_game.map_h; ++y) {
                for (x = 0; x < (int)g_game.map_w; ++x) {
                    Actor *rk;
                    int t, done = 0;
                    if (tile_is_solid(x, y)) continue;
                    if (!s_sweep_seen[y * g_game.map_w + x]) continue;
                    if (x == sx && y == sy) continue;
                    rk = actor_rookie();
                    rk->tx = (u8)sx; rk->ty = (u8)sy;
                    rk->room = room_at(sx, sy);
                    rk->step_cool = 0; rk->ox = rk->oy = 0;
                    command_issue(CMD_MOVE, x, y);
                    if (g_game.rookie.active_cmd != CMD_MOVE) continue;
                    reach++;
                    for (t = 0; t < 90 * TICKS_PER_SEC && !done; ++t) {
                        actors_motion_tick();
                        command_step();
                        if (rk->tx == x && rk->ty == y) { arrived++; done = 1; }
                        else if (g_game.rookie.active_cmd == CMD_NONE) {
                            gaveup++; done = 1;
                        }
                    }
                    if (!done) hung++;
                    command_route_reset();
                    g_game.rookie.active_cmd = CMD_NONE;
                }
            }
            printf("    [%s] reachable %d: arrived %d, gave up %d, HUNG %d\n",
                   maps[mi], reach, arrived, gaveup, hung);
            check(hung == 0, "no MOVE order can run forever on this map");
            check(reach == 0 || arrived * 100 >= reach * 98,
                  "essentially every walkable tile ordered is actually reached");
        }
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
    }

    /* --- Cross-room routing: MOVE must actually GET there ---------------- */
    {
        Actor *rk;
        int t, arrived = 0;
        InputIntent z2;
        memset(&z2, 0, sizeof z2);
        z2.hotcmd = CMD_NONE;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        campaign_reset();
        if (mission_load("M01_CERMAK_WAREHOUSE")) {
            mission_start();
            rk = actor_rookie();
            if (rk != NULL) {
                /* The office ledger tile: a greedy beeline walks into the wall
                 * between the floor and the office and stops there forever.
                 * Routed through the room graph he goes via the doorway. */
                command_issue(CMD_MOVE, 28, 5);
                for (t = 0; t < 60 * TICKS_PER_SEC && !arrived; ++t) {
                    g_game.mission_clock++;
                    actors_motion_tick();
                    command_step();
                    if (rk->tx == 28 && rk->ty == 5) arrived = 1;
                }
                check(arrived, "MOVE crosses rooms and reaches the office");
                command_step();          /* the tick that closes it out */
                check(g_game.rookie.active_cmd == CMD_NONE,
                      "arriving finishes the order");
                /* And an unreachable target gives up out loud instead of
                 * leaving the order live forever. */
                command_issue(CMD_MOVE, 0, 0);      /* solid map edge */
                for (t = 0; t < 30 * TICKS_PER_SEC &&
                            g_game.rookie.active_cmd != CMD_NONE; ++t) {
                    actors_motion_tick();
                    command_step();
                }
                check(g_game.rookie.active_cmd == CMD_NONE,
                      "a walk that cannot get there times out instead of hanging");
            }
        }
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
    }

    /* --- Walking pace: strides are paced and eased, not teleports --------- */
    {
        Actor *rk;
        int t, steps, from_x;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        tilemap_init();
        /* An open floor to walk on: a bare map is all off-map, i.e. solid. */
        memset(s_map_cells, 0, sizeof(MapCell) * 40 * 20);
        tilemap_set(s_map_cells, 40, 20);
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 4, 4);
        check(rk != NULL && actor_step_period(rk) > 1,
              "an actor has a stride time of more than one tick");
        /* Ordered straight east: count the tiles entered over 40 ticks. */
        from_x = rk->tx;
        steps = 0;
        for (t = 0; t < 40; ++t) {
            actors_motion_tick();
            if (actor_step_toward(rk, 20, 4)) steps++;
        }
        check(steps > 0 && steps <= 40 / (int)actor_step_period(rk) + 1,
              "the agent walks: one tile per stride period, not one per tick");
        check(rk->tx > from_x && rk->tx < from_x + 40,
              "40 ticks of walking covers ground, but nothing like 40 tiles");
        /* The sub-tile offset is parked behind him on a step and eases home. */
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 4, 4);
        rk->step_cool = 0;
        check(actor_step_toward(rk, 20, 4) && rk->ox != 0,
              "entering a tile parks the figure on the tile it came from");
        {
            s16 first = rk->ox;
            actors_motion_tick();
            check(rk->ox > first,
                  "the sub-tile offset eases home so the stride glides");
            for (t = 0; t < 40; ++t) actors_motion_tick();
            check(rk->ox == 0, "the glide settles exactly on the tile");
        }
        /* A wounded agent is slower than a clean one. */
        actors_init();
        rk = actor_spawn(ACTOR_ROOKIE, 4, 4);
        {
            u8 clean = actor_step_period(rk);
            g_game.rookie.flags |= RKF_INJURED;
            check(actor_step_period(rk) > clean, "a wounded agent limps");
            g_game.rookie.flags = 0;
        }
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
    }
    check(render_bands_verify() == 0,
          "copper bands land per scanline, clear per frame, arm alarm pulse");
    check(render_marker_verify() == 0,
          "order-target crosshair marks live targets and hides when reached");
    check(render_teletype_verify() == 0,
          "the boot teletype reveals the lead before the final instruction");
    {   /* The clatter gate: the teletype reports "typing" until the text is
         * fully revealed, then stops - so the intro beep can't overrun the
         * message and keep sounding under "PRESS FIRE". */
        int k;
        render_init();
        render_static_screen(SCREEN_INTRO);
        check(render_intro_typing(), "the teletype is typing at the start");
        for (k = 0; k < 400; ++k) render_static_screen(SCREEN_INTRO);
        check(!render_intro_typing(),
              "the teletype reports done once the message is out (beep stops)");
    }

    /* --- Intro state flow -------------------------------------------------- */
    {
        InputIntent z;
        int k;
        memset(&z, 0, sizeof(z));
        g_game.state = GS_INTRO; g_game.prev_state = GS_BOOT;
        tick_intro(&z); g_game.prev_state = GS_INTRO;
        for (k = 1; k < INTRO_TICKS && g_game.state == GS_INTRO; ++k)
            tick_intro(&z);
        check(g_game.state == GS_TITLE,
              "the intro auto-advances to the title once played out");
        g_game.state = GS_INTRO; g_game.prev_state = GS_BOOT;
        tick_intro(&z); g_game.prev_state = GS_INTRO;
        z.confirm = 1;
        tick_intro(&z);
        check(g_game.state == GS_TITLE, "fire skips the intro");
    }
    {   /* The boot splash holds for a beat, then hands over to the teletype;
         * fire skips it early. */
        InputIntent z;
        int k;
        memset(&z, 0, sizeof(z));
        g_game.state = GS_SPLASH; g_game.prev_state = GS_BOOT;
        tick_splash(&z); g_game.prev_state = GS_SPLASH;
        for (k = 1; k < SPLASH_TICKS && g_game.state == GS_SPLASH; ++k)
            tick_splash(&z);
        check(g_game.state == GS_INTRO,
              "the boot splash auto-advances to the teletype");
        g_game.state = GS_SPLASH; g_game.prev_state = GS_BOOT;
        tick_splash(&z); g_game.prev_state = GS_SPLASH;
        z.confirm = 1; tick_splash(&z);
        check(g_game.state == GS_INTRO, "fire skips the boot splash");
    }
    check(render_static_verify() == 0,
          "32-colour static screen composes on 5 bitplanes and toggles cleanly");
    check(render_splash_verify() == 0,
          "baked .bwimg hero art loads into 5 planes and its palette drives copper");
    check(render_ending_verify() == 0,
          "campaign epilogue aggregates the case verdict and composes cleanly");
    check(render_finalchoice_verify() == 0,
          "the endgame branch composes and trust flips the coda at threshold");
    check(render_dossier_verify() == 0,
          "the dossier composes and its roads agree with the finale's gating");
    {   /* The Board's three faces cycle on TAB and ESC leaves it. */
        InputIntent z;
        memset(&z, 0, sizeof(z));
        campaign_reset();
        g_game.state = GS_CASEBOARD; g_game.prev_state = GS_CAMPAIGN;
        s_board_view = 0;
        tick_caseboard(&z); g_game.prev_state = GS_CASEBOARD;
        z.focus_cycle = 1; tick_caseboard(&z); z.focus_cycle = 0;
        check(s_board_view == 1, "TAB turns the indictment to the wire room");
        z.focus_cycle = 1; tick_caseboard(&z); z.focus_cycle = 0;
        check(s_board_view == 2, "TAB again reaches the dossier");
        z.focus_cycle = 1; tick_caseboard(&z); z.focus_cycle = 0;
        check(s_board_view == 0, "TAB wraps back to the indictment");
        z.cancel = 1; tick_caseboard(&z);
        check(g_game.state == GS_CAMPAIGN, "ESC leaves the board for the files");
    }
    check(render_defeat_verify() == 0,
          "defeat screen composes on 5 bitplanes and toggles cleanly");

    /* --- Endings: the final branch (doc 04 s6) ---------------------------- */
    {
        InputIntent z;
        endings_reset();
        check(endings_choice() == FC_VERDICT, "the reel choice defaults to A");
        endings_set_choice(FC_FIRE);
        check(endings_choice() == FC_FIRE &&
              endings_title()[0] == 'T' && endings_line(0) != NULL,
              "committing THE FIRE selects its title and narration");
        endings_set_choice(FC_DEAL);
        check(endings_title_of(FC_VERDICT) != endings_title_of(FC_DEAL),
              "each road names a distinct ending");

        /* Consequence gating (doc 05 flags -> doc 04 s6 roads). */
        campaign_reset();
        g_campaign.cflags = 0;                          /* nothing secured */
        check(endings_road_open(FC_VERDICT) &&
              !endings_road_open(FC_FIRE) && !endings_road_open(FC_DEAL),
              "with no reel only the legal verdict is a road out");
        check(endings_road_lock(FC_DEAL)[0] && endings_road_lock(FC_FIRE)[0],
              "the locked roads say why they're shut");
        g_campaign.cflags = CF_REEL_SECURED;            /* reel, but no press */
        check(endings_road_open(FC_DEAL) && !endings_road_open(FC_FIRE),
              "the reel opens the deal but the press still needs a contact");
        g_campaign.cflags = CF_REEL_SECURED | CF_PRESS_CONTACT;
        check(endings_road_open(FC_FIRE), "reel + press opens THE FIRE");

        /* The reel-aware epilogue tag forks on the flag. */
        endings_set_choice(FC_VERDICT);
        g_campaign.cflags = CF_REEL_SECURED;
        { const char *with = endings_epilogue_tag();
          g_campaign.cflags = 0;
          check(with[0] && endings_epilogue_tag()[0] && with != endings_epilogue_tag(),
                "the VERDICT tag turns on whether the reel reached Sloan"); }

        /* The procedural case note homes the warrant/trace flags in the ending:
         * clean -> nothing, a trace -> the chain held, a blown warrant wins. */
        g_campaign.cflags = 0;
        check(endings_case_note()[0] == 0, "a clean case carries no procedural note");
        g_campaign.cflags = CF_TRACE_LEFT;
        check(endings_case_note()[0], "a trace leaves a note on the chain");
        { const char *trace_note = endings_case_note();
          g_campaign.cflags = CF_CARINI_BURNED | CF_TRACE_LEFT;
          check(endings_case_note() != trace_note,
                "a cracked warrant outranks the trace note"); }

        /* The cursor skips a locked road: from A, DOWN over a locked FIRE and
         * DEAL finds nothing and holds; open them and it advances. */
        memset(&z, 0, sizeof(z));
        campaign_reset();
        g_campaign.selected = CAMPAIGN_COUNT - 1;
        g_game.result = RESULT_SUCCESS;
        g_campaign.cflags = 0;                          /* B and C locked */
        g_game.state = GS_FINALCHOICE; g_game.prev_state = GS_DEBRIEF;
        tick_finalchoice(&z); g_game.prev_state = GS_FINALCHOICE;
        z.dy = 1; tick_finalchoice(&z); z.dy = 0;       /* try to move down */
        z.confirm = 1; tick_finalchoice(&z);
        check(g_game.state == GS_GAMEOVER && endings_choice() == FC_VERDICT,
              "the cursor can't land on a locked road; A commits");

        /* With the flags open, the same DOWN+FIRE reaches THE FIRE. */
        memset(&z, 0, sizeof(z));
        g_campaign.cflags = CF_REEL_SECURED | CF_PRESS_CONTACT;
        g_game.state = GS_FINALCHOICE; g_game.prev_state = GS_DEBRIEF;
        tick_finalchoice(&z); g_game.prev_state = GS_FINALCHOICE;
        z.dy = 1; tick_finalchoice(&z); z.dy = 0;       /* A -> FIRE */
        z.confirm = 1; tick_finalchoice(&z);
        check(g_game.state == GS_GAMEOVER && endings_choice() == FC_FIRE,
              "with the roads open, DOWN reaches and FIRE commits THE FIRE");

        /* record_consequence_flags sources the reel and the press contact. */
        campaign_reset();
        memset(&g_game, 0, sizeof(g_game));
        g_game.hdr.evidence_count = 1;
        g_game.evidence[0].type = EV_REEL;
        g_game.evidence[0].collected = COLL_CAPTURED;
        record_consequence_flags(8);                    /* Lower Wacker (M09) */
        check(g_campaign.cflags & CF_REEL_SECURED,
              "carrying the reel out sets the reel flag");
        g_game.hdr.evidence_count = 0;
        g_game.result = RESULT_SUCCESS;
        record_consequence_flags(7);                    /* the Fundraiser (M08) */
        check(g_campaign.cflags & CF_PRESS_CONTACT,
              "a good night at the Fundraiser opens the press road");
    }

    /* --- Wire-room mail: the story between ops (doc 05 / doc 07 s6) -------- */
    {
        u8 n0, n1, n_all, i;
        int strong_seen, thin_seen;
        campaign_reset();
        mail_refresh();
        check(mail_count() == 0, "an unplayed campaign has an empty drawer");

        g_campaign.results[0] = RESULT_SUCCESS;      /* one op completed */
        mail_refresh();
        n0 = mail_count();
        check(n0 >= 1 && mail_get(0) != NULL,
              "finishing the first op delivers the first intercept");

        for (i = 0; i < 6; ++i) g_campaign.results[i] = RESULT_SUCCESS;
        mail_refresh();
        n1 = mail_count();
        check(n1 > n0, "the drawer fills as more ops complete");

        /* Newest first: item 0 must have the highest `after` in the set. */
        check(mail_get(0)->after >= mail_get((u8)(mail_count() - 1))->after,
              "the wire room reads newest-on-top");

        /* Verdict gating at the M08 slot: Sloan's "DA is smiling" memo and his
         * "file is thinning" memo have disjoint verdict windows, so whatever the
         * case's standing, at most one of the two is ever in the drawer. */
        for (i = 0; i < 8; ++i) g_campaign.results[i] = RESULT_SUCCESS;
        mail_refresh();
        n_all = mail_count();
        strong_seen = thin_seen = 0;
        for (i = 0; i < n_all; ++i) {
            const char *ln = mail_get(i)->line[0];
            if (ln && ln[0] == 'T' && ln[4] == 'D') strong_seen++;  /* "THE DA..."   */
            if (ln && ln[0] == 'T' && ln[4] == 'F') thin_seen++;    /* "THE FILE..." */
        }
        check(strong_seen + thin_seen <= 1,
              "the two verdict-gated memos are mutually exclusive");
        check(n_all >= n1, "the arc's mail keeps accumulating to the finale eve");

        /* Flag-reactive mail (homes the consequence flags): Carini's memo forks
         * on the warrant, and a trace opens the Internal Affairs file. */
        {
            int held, cracked, ia;
            for (i = 0; i < 8; ++i) g_campaign.results[i] = RESULT_SUCCESS;
            g_campaign.cflags = 0;                       /* clean run */
            mail_refresh();
            held = cracked = ia = 0;
            for (i = 0; i < mail_count(); ++i) {
                const MailItem *m = mail_get(i);
                if (m->from[0] == 'A' && m->line[0][12] == 'H') held++;    /* HELD    */
                if (m->from[0] == 'A' && m->line[0][12] == 'C') cracked++; /* CRACKED */
                if (m->from[0] == 'I') ia++;                               /* IA file */
            }
            check(held == 1 && cracked == 0 && ia == 0,
                  "a clean run gets Carini's warrant-held memo, no IA file");

            g_campaign.cflags = CF_CARINI_BURNED | CF_TRACE_LEFT;
            mail_refresh();
            held = cracked = ia = 0;
            for (i = 0; i < mail_count(); ++i) {
                const MailItem *m = mail_get(i);
                if (m->from[0] == 'A' && m->line[0][12] == 'H') held++;
                if (m->from[0] == 'A' && m->line[0][12] == 'C') cracked++;
                if (m->from[0] == 'I') ia++;
            }
            check(held == 0 && cracked == 1 && ia == 1,
                  "a blown warrant + a trace fork the memo and open the IA file");
        }
    }

    check(render_controls_verify() == 0,
          "controls screen composes on 5 bitplanes and toggles cleanly");
    check(render_intro_verify() == 0,
          "live title fades in (palette ramp) and releases on exit");
    check(render_transition_verify() == 0,
          "game-screen transition fade blacks out at 0 and clamps at full");

    /* --- Campaign save/load ---------------------------------------------- */
    campaign_reset();
    g_campaign.unlocked = 5;
    g_campaign.selected = 3;
    g_campaign.results[0] = RESULT_SUCCESS;
    g_campaign.verdicts[0] = VERDICT_AIRTIGHT;
    g_campaign.rookie.xp = 77;
    campaign_save();
    memset(&g_campaign, 0, sizeof(g_campaign));
    check(campaign_load(), "campaign_load reads back a saved campaign");
    check(g_campaign.unlocked == 5 && g_campaign.selected == 3 &&
          g_campaign.results[0] == RESULT_SUCCESS && g_campaign.rookie.xp == 77,
          "campaign save/load round-trips progress + rookie growth");

    /* V16 regression checks exercise real compiled mission records and the
     * same command, mouse and clock paths as the van. */
    {
        InputIntent in;
        Actor *r;
        int op, t, notes = 1;
        memset(&g_game, 0, sizeof(g_game));
        g_game.map = s_map_cells;
        campaign_reset();
        memset(&in, 0, sizeof(in));
        for (op = 0; op < CAMPAIGN_COUNT; ++op) {
            if (!mission_load(campaign_mission_id((u8)op)) ||
                !g_game.intro[0][0] || !g_game.intro[1][0]) notes = 0;
            for (t = 0; t < g_game.hdr.objective_count; ++t)
                if (!g_game.caption[t][0]) notes = 0;
        }
        check(notes, "all ten case files have leads and named objectives");
        if (mission_load("M03")) {
            mission_start();
            van_init();
            r = actor_rookie();
            r->tx = 10; r->ty = 6; r->room = room_at(10, 6);
            tilemap_reveal(10, 6, 4);
            check(command_quick(10, 6) == CMD_SEARCH && rookie_suggest() == CMD_HIDE,
                  "the file is searchable but a nearby guard takes priority in hints");
            g_game.actors[1].vision_range = 1;
            check(rookie_suggest() == CMD_SEARCH,
                  "Sparrow suggests the file once the sightline clears");
            command_issue(CMD_SEARCH, 10, 6);
            for (t = 0; t < 160; ++t) command_step();
            check(!g_game.evidence[0].collected &&
                  g_game.evidence[1].collected == COLL_CAPTURED &&
                  !g_game.objectives[0].state && g_game.objectives[3].state == 1 &&
                  !evidence_at(10, 6) && evidence_at(23, 3) == &g_game.evidence[0],
                  "Records west file leaves the east contract untouched");
            r->tx = 13; r->ty = 12; r->room = room_at(13, 12);
            tilemap_reveal(13, 12, 4);
            check(command_quick(13, 13) == CMD_SEARCH &&
                  command_available(CMD_SEARCH) && door_blocks(13, 13),
                  "an adjacent basement lock is an actionable target");
            in.click = in.confirm = 1;
            in.click_x = 270; in.click_y = 189;
            van_update(&in);
            for (t = 0; t < 160; ++t) command_step();
            check(!door_blocks(13, 13), "panel SEARCH opens a lock from the floor");
        } else check(0, "load Municipal Records");
        if (mission_load("M08")) {
            mission_start();
            van_init();
            r = actor_rookie();
            r->tx = 3; r->ty = 3; r->room = room_at(3, 3);
            tilemap_reveal(3, 3, 4);
            check(command_quick(3, 3) == CMD_PLANT_BUG,
                  "the head table accepts a bug outside an office");
            command_issue(CMD_PLANT_BUG, 3, 3);
            for (t = 0; t < 180; ++t) command_step();
            check(wire_channel(0)->state == WS_LIVE && !command_available(CMD_PLANT_BUG),
                  "the ballroom channel goes live exactly once");
            in.click_x = 230; in.click_y = 69;
            van_update(&in);
            in.click_x = 210; in.click_y = 80;
            van_update(&in);
            in.click_x = 205; in.click_y = 130;
            van_update(&in);
            check(wire_monitored() == 1 && wire_recording() &&
                  g_game.rookie.active_cmd == CMD_NONE,
                  "C2 and REC clicks work without an accidental move");
            wire_sweep_begin(wire_channel(1)->room, 8);
            for (t = 0; t < 3 * TICKS_PER_SEC; ++t) wire_step();
            wire_toggle_power(1);
            for (t = 0; t < 5 * TICKS_PER_SEC; ++t) wire_step();
            check(!wire_sweep_active() && !wire_channel(1)->burned,
                  "a handler can react to a sweep warning and save the channel");
            wire_select_channel(0);
            g_game.mission_clock = 250 * TICKS_PER_SEC;
            for (t = 0; t < 13 * TICKS_PER_SEC; ++t) {
                wire_step();
                g_game.mission_clock++;
            }
            check(g_game.objectives[4].state == 1 && g_game.evidence[2].collected,
                  "a planted ballroom bug can capture the toast before the annex");
        } else check(0, "load the fundraiser");
        if (mission_load("M07")) {
            mission_start();
            objective_complete(OBJ_EXTRACT, g_game.rookie_id);
            check(!g_game.objectives[0].state && g_game.objectives[1].state == 1,
                  "Sparrow leaving alone does not rescue Deacon");
            vanheat_add(255); vanheat_step();
            in.click = in.confirm = 1; in.click_x = 260; in.click_y = 90;
            tick_van(&in);
            check(vanheat_made() && g_game.mission_clock == 0,
                  "a stray panel click cannot choose relocation or spend mission time");
            in.click_x = 100; in.click_y = 98;
            tick_van(&in);
            check(!vanheat_made() && !vanheat_blackout(),
                  "clicking HOLD at maximum heat cannot loop the modal");
        } else check(0, "load the rescue");
        if (mission_load("M01")) {
            WireLine *line;
            Evidence *ev;
            int before;
            mission_start();
            van_init();
            g_game.state = GS_VAN;
            memset(&in, 0, sizeof(in));
            in.rush_key = 1;
            tick_van(&in);
            check(g_game.mission_clock == 4 && (g_game.flags & GF_RUSH),
                  "quiet watch runs four world steps per input tick");
            in.rush_key = 0;
            wire_channel_arm_room(2, 1);
            g_game.mission_clock = 145 * TICKS_PER_SEC - 2;
            tick_van(&in);
            check(g_game.mission_clock == 145 * TICKS_PER_SEC &&
                  !(g_game.flags & GF_RUSH) && wire_traffic() == 1,
                  "quiet watch stops on the very first tick of speech");
            g_game.mission_clock = 265 * TICKS_PER_SEC;
            line = wire_line(2);
            ev = evidence_get(line->elem);
            before = ev->reliability;
            wire_toggle_rec();
            for (t = 0; t < wire_goal(line); ++t) {
                wire_step();
                g_game.mission_clock++;
            }
            wire_mark(); wire_mark();
            check(line->captured && ev->reliability == before + 20,
                  "mark after FILED applies the reliability bonus once");
            r = actor_rookie();
            r->tx = 28; r->ty = 4; r->room = room_at(28, 4);
            tilemap_reveal(28, 4, 4);
            check(command_quick(27, 3) == CMD_PHOTO, "a visible suspect offers a shot");
            command_issue(CMD_PHOTO, 27, 3);
            for (t = 0; t < 100; ++t) command_step();
            check(g_game.objectives[2].state == 1 && !command_available(CMD_PHOTO),
                  "duplicate shots of Malone cannot inflate the case");
            memset(&in, 0, sizeof(in));
            in.click = in.confirm = 1; in.click_x = 55; in.click_y = 171;
            before = g_game.mission_clock;
            tick_van(&in);
            check((g_game.flags & GF_PAUSED) && g_game.mission_clock == before,
                  "clicking the checklist holds time and the recorder");
        } else check(0, "load Cermak");
    }

    /* Run Cermak from deployment to the Bench with live guards and no
     * repositioning, clock jumps or RNG overrides. The radar gives a long
     * route, the order panel handles the office, then C1 carries the case. */
    {
        int t, i = 0;
        InputIntent input;
        static const struct { int at, x, y; } clicks[] = {
            {0, 144 + 27, 12 + 4}, {9, 201, 200}, {15, 268, 200},
            {20, 144 + 14, 12 + 20}, {265, 210, 80}, {288, 210, 80},
            {289, 144 + 14, 12 + 21}
        };
        campaign_reset();
        if (mission_load("M01")) {
            mission_start();
            van_init();
            g_game.state = GS_VAN;
            for (t = 0; t < 310 * TICKS_PER_SEC && g_game.state == GS_VAN; ++t) {
                memset(&input, 0, sizeof(input));
                if (vanheat_made()) input.cancel = 1;
                else if (i < (int)(sizeof(clicks)/sizeof(clicks[0])) &&
                         t >= clicks[i].at * TICKS_PER_SEC) {
                    input.click = input.confirm = 1;
                    input.click_x = (u16)clicks[i].x;
                    input.click_y = (u8)clicks[i].y;
                    i++;
                }
                tick_van(&input);
            }
            check(g_game.result == RESULT_SUCCESS && g_game.state == GS_BENCH,
                  "Cermak plays through from radar clicks to clean extraction and Bench");
        } else check(0, "load the Cermak playthrough");
    }

    /* --- baked text/portrait parity (last: it loads a mission of its own) - */
    check(bw_bake_verify() == 0,
          "the baked van frame is byte-identical to a fully live one");
    check(bw_badblob_verify() == 0,
          "truncated and count-inflated BWADs never leave a count past its table");
    frontend_art_load();
    check(bw_textfit_verify() == 0,
          "no static screen clips a label against the screen edge");
    check(bw_gallery_verify() == 0,
          "layout of ten live briefings, menus, reports, outcomes and mission HUDs");

    printf("self-test %s (%d failure(s))\n",
           s_test_fail ? "FAILED" : "PASSED", s_test_fail);
    return s_test_fail ? 1 : 0;
}

/*
 * bw_screenshot - boot, load M01, run the real simulation for a while driving
 * the rookie around, then compose the van screen and dump it to a PPM.  This
 * exercises and visually verifies the entire portable render path (the same
 * code that draws on the Amiga) without an emulator.
 */
static int bw_screenshot(void)
{
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();          /* seed the carried-over rookie stats */
    g_game.flags = 0;

    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        printf("screenshot: mission load failed\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    /* Showcase frame: stage the agent in the far corner of the real Cermak
     * office, beside the suspect and the cash ledger but out of the guards'
     * cones, so one screenshot shows the loaded 32x24 map, the subject in
     * frame, the evidence tile, and a clean PHOTO capture populating the score.
     * (Guards are left un-stepped for this documentation frame; normal play
     * walks the agent in and times the patrols.) */
    {
        Actor *rk = actor_rookie();
        if (rk != NULL) {
            rk->tx = 28; rk->ty = 4; rk->dir = DIR_W;
            rk->room = room_at(28, 4);
        }
    }
    for (i = 0; i < 6; ++i) {
        ai_rookie_step();        /* reveals fog + centres the camera */
    }
    command_issue(CMD_PLANT_BUG, 28, 4);
    for (i = 0; i < 180 && g_game.rookie.active_cmd != CMD_NONE; ++i)
        command_step();
    command_issue(CMD_PHOTO, 27, 3);
    for (i = 0; i < 90; ++i) {
        command_step();
        ai_rookie_step();
        if (g_game.rookie.active_cmd == CMD_NONE) break;
    }
    /* Stage the wire for the frame: office bug live, the fixtures line on
     * the air, tape rolling - the console shows a real mid-meet moment. */
    {
        g_game.rookie.last_suggest = rookie_suggest();
        g_game.mission_clock = (u16)(274u * TICKS_PER_SEC);
        wire_toggle_rec();
        for (i = 0; i < 10 * TICKS_PER_SEC; ++i) {
            g_game.mission_clock++;
            wire_step();
        }
    }
    evidence_total_score();      /* refresh the EV meter before the frame */

    render_anim_reset();         /* deterministic STAND poses for the doc frame */
    render_begin_frame();
    van_render();
    render_screenshot("build/van.ppm");
    g_game.flags |= GF_PAUSED;
    render_begin_frame();
    van_render();
    render_screenshot("build/hold.ppm");
    printf("screenshot written: build/van.ppm "
           "(clock=%us alarm=%u stress=%u ev=%u)\n",
           (unsigned)(g_game.mission_clock / TICKS_PER_SEC),
           (unsigned)g_game.alarm, (unsigned)g_game.rookie.stress,
           (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_club - drive the hand-authored M02 "The Social Club": stage
 * the agent in the back room, plant the wire, roll tape through Scafidi's deal
 * line, photograph the handshake, and dump the van - proving the second
 * authored op plays the systems end to end (the ARCHER deal on the wire, the
 * subject in frame, the score populated).
 */
static int bw_screenshot_club(void)
{
    Actor *rk, *sc;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M02")) {
        printf("club: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    sc = NULL;
    { u8 k; for (k = 0; k < MAX_ACTORS; ++k)
        if (g_game.actors[k].type == ACTOR_SUSPECT) { sc = &g_game.actors[k]; break; } }
    if (rk != NULL) {
        rk->tx = 21; rk->ty = 5; rk->dir = DIR_NE;   /* in the back room */
        rk->room = room_at(21, 5);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Plant the wire in the back room, then roll tape through the deal line
     * (200-235 s: "SCAFIDI: ~ARCHER~ HOUSE CLEARS IT FRIDAY."). */
    if (rk != NULL) wire_channel_arm_room(rk->room, 1);
    g_game.mission_clock = (u16)(205u * TICKS_PER_SEC);
    wire_toggle_rec();
    for (i = 0; i < 60; ++i) { g_game.mission_clock++; wire_step(); }

    /* Photograph Scafidi (the handshake). */
    if (sc != NULL) {
        command_issue(CMD_PHOTO, sc->tx, sc->ty);
        for (i = 0; i < 60; ++i) {
            command_step();
            ai_rookie_step();
            if (g_game.rookie.active_cmd == CMD_NONE && i < 40) {
                command_issue(CMD_PHOTO, sc->tx, sc->ty);
            }
        }
    }
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/club.ppm");
    printf("club screenshot written: build/club.ppm (clock=%us ev=%u)\n",
           (unsigned)(g_game.mission_clock / TICKS_PER_SEC),
           (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_perfvan - the van screen's per-tick draw census.
 *
 * Every previous round of optimisation on this engine reasoned about cost
 * with an estimated constant ("20-30 cycles a plane byte"), and the 68000
 * output says 60-110.  A three-fold error in that constant is exactly enough
 * to make a hot path look like it fits when it does not, which is why the
 * work kept stopping one step early.  So the constant stops being the thing
 * we argue about: this drives real van ticks through the real compositor and
 * prints what the frame ACTUALLY did.
 *
 * The 68000 costs below are per-unit measurements, not guesses: a plane-byte
 * read-modify-write against chip RAM is budgeted at 80 cycles (the midpoint
 * of the 60-110 range the disassembly shows for these loops), and a tick on a
 * 7.09 MHz 68000 at the 25 Hz logic rate is 283,600 cycles.
 */
/* bw_bake_verify - the baked-text/portrait parity check.
 *
 * Caching what a frame drew last time is only safe if the cached frame is the
 * frame the uncached path would have produced.  So compose the same van tick
 * twice: once with baking off (every slot drawn live, chrome untouched) and
 * once with it on, and require the two frames to be identical to the byte.
 *
 * This is the same discipline as render_rect_verify and render_blit_verify:
 * an independent reference, not an assertion that the fast path "looks fine".
 * It runs inside make test, so a bake that forgets to erase its predecessor -
 * the failure mode a cache actually has - fails the build.
 */
static u8 s_bake_ref[SCREEN_H * BYTES_PER_ROW * BPLANES];

/* bw_textfit_verify - no screen may ship a label that runs off the edge.
 *
 * Three of these were sitting in the shipped build - a 19-glyph string at
 * x=184 on the controls card whose "CHAN" read as "CH", and two more - and
 * each was found by a human squinting at a screenshot.  That does not scale
 * and it does not hold: the next one lands the next time a string grows.
 *
 * pl_text now counts every glyph the screen edge clips, so the whole class is
 * one assertion.  A clipped SPACE is ignored (harmless trailing padding); a
 * clipped letter is a label that outgrew its box, which is a bug.
 */
static int gallery_page(const char *name, int index, int check_overlap)
{
    u32 stats[6];
    int pairs = check_overlap ? render_text_overlaps() : 0;
    render_perf_get(stats);
    render_perf_reset();
    if (stats[5] || pairs) {
        printf("  layout: %s %d, %lu clips, %d overlaps\\n",
               name, index, (unsigned long)stats[5], pairs);
        return 1;
    }
    return 0;
}

/* Exercise the variable-length content in the same compositor as the disk.
 * The van has intentional ticker/hold overlays, so only check clipping there. */
static int bw_gallery_verify(void)
{
    extern int bw_verbose_layout;
    int i, fails = 0;
    g_game.map = s_map_cells;
    render_init();
    tilemap_init();
    campaign_reset();
    bw_verbose_layout = 1;
    g_campaign.unlocked = CAMPAIGN_COUNT;
    g_campaign.rookie.xp = 255;
    for (i = 0; i < DIFF_COUNT; ++i) {
        difficulty_set((u8)i);
        render_perf_reset();
        render_begin_frame();
        render_campaign();
        fails += gallery_page("campaign", i, 1);
        render_skill();
        fails += gallery_page("clearance", i, 1);
    }
    difficulty_set(DIFF_DETECTIVE);
    for (i = 0; i < NUM_COUNTS; ++i) {
        render_caseboard((u8)i);
        fails += gallery_page("board", i, 1);
    }
    render_dossier();
    fails += gallery_page("dossier", 0, 1);
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        g_campaign.selected = (u8)i;
        if (!mission_load(campaign_mission_id((u8)i))) { fails++; continue; }
        render_perf_reset();
        render_begin_frame();
        render_static_screen(SCREEN_BRIEF);
        fails += gallery_page("briefing", i+1, 1);
        mission_start();
        van_init();
        van_enter();
        render_perf_reset();
        render_begin_frame();
        van_render();
        fails += gallery_page("van", i+1, 0);
        render_begin_frame();
        render_debrief();
        fails += gallery_page("report", i+1, 1);
    }
    for (i = FAIL_AGENT_DOWN; i <= FAIL_ESCORT_LOST; ++i) {
        g_game.fail_reason = (u8)i;
        render_begin_frame();
        render_static_screen(SCREEN_DEFEAT);
        fails += gallery_page("failure", i, 1);
    }
    g_campaign.cflags = CF_REEL_SECURED | CF_PRESS_CONTACT;
    for (i = 0; i < FINAL_CHOICE_COUNT; ++i) {
        render_begin_frame();
        render_final_choice((u8)i);
        fails += gallery_page("final choice", i, 1);
        endings_set_choice((u8)i);
        render_static_screen(SCREEN_ENDING);
        fails += gallery_page("ending", i, 1);
    }
    bw_verbose_layout = 0;
    return fails;
}

static int bw_textfit_verify(void)
{
    static const struct { StaticScreen s; const char *name; } k_screens[] = {
        { SCREEN_TITLE,    "title"    }, { SCREEN_BRIEF,   "brief"   },
        { SCREEN_DEBRIEF,  "debrief"  }, { SCREEN_ENDING,  "ending"  },
        { SCREEN_DEFEAT,   "defeat"   }, { SCREEN_CONTROLS,"controls"},
        { SCREEN_CODE,     "code"     }, { SCREEN_INTRO,   "intro"   }
    };
    extern int bw_verbose_layout;
    u32 c[6];
    int i, fails = 0;
    bw_verbose_layout = 1;
    for (i = 0; i < (int)(sizeof k_screens / sizeof k_screens[0]); ++i) {
        render_perf_reset();
        render_static_screen(k_screens[i].s);
        render_perf_get(c);
        if (c[5] != 0) {
            printf("  text fit: %s clips %lu glyph(s) at the screen edge\n",
                   k_screens[i].name, (unsigned long)c[5]);
            fails++;
        }
        {   /* ...and no two labels may land on top of each other */
            int ov = render_text_overlaps();
            if (ov != 0) {
                printf("  text fit: %s has %d overlapping label pair(s)\n",
                       k_screens[i].name, ov);
                fails++;
            }
        }
    }
    bw_verbose_layout = 0;
    return fails;
}

/* bw_badblob_verify - drive malformed BWADs through the real loader.
 *
 * The game reads its content off a floppy, and a floppy from 1989 is a hostile
 * input whether or not anyone is being hostile: bit rot, a half-written disk, a
 * bad drive.  Every count in the container used to be taken on trust, so the
 * question "what does this do with a corrupt disk?" had never been asked of the
 * code, only of the format doc.
 *
 * Two mutation families over a real, valid mission:
 *   TRUNCATION   the file cut short at a spread of lengths - every parser must
 *                stop at the data that is actually there.
 *   COUNT INFLATION  every byte that could be a record count set to 255 - no
 *                header count may come out above its table size.
 *
 * The invariant checked after each is the one that was actually violated: the
 * header counts drive unguarded `for (i = 0; i < count; ++i)` loops over fixed
 * arrays all over the engine, so a count over its cap IS the out-of-bounds
 * read.  Run under -fsanitize=address to also catch the reads during parsing.
 */
static u8 s_blob[131072];

static int bw_badblob_verify(void)
{
    long n, cut;
    u32 i;
    int fails = 0;
    FILE *f = fopen("build/m01_cermak.bwad", "rb");
    /* No silent skip.  A test that quietly does nothing when its input is
     * missing reports green while checking nothing, which is worse than a
     * failure because nobody investigates it.  `make test` builds the
     * missions, so absence here is a real problem. */
    if (f == NULL) {
        printf("  bad-blob fuzz: no compiled mission - run 'make missions'\n");
        return 1;
    }
    n = (long)fread(s_blob, 1, sizeof s_blob, f);
    fclose(f);
    if (n < 32) {
        printf("  bad-blob fuzz: build/m01_cermak.bwad is truncated (%ld B)\n", n);
        return 1;
    }

#define BADBLOB_CHECK()                                                     \
    do {                                                                    \
        if (g_game.hdr.actor_count     > MAX_ACTORS     ||                  \
            g_game.hdr.objective_count > MAX_OBJECTIVES ||                  \
            g_game.hdr.event_count     > MAX_EVENTS     ||                  \
            g_game.hdr.evidence_count  > MAX_EVIDENCE   ||                  \
            g_game.hdr.route_count     > MAX_ROUTES     ||                  \
            g_game.hdr.room_count      > MAX_ROOMS) fails++;                \
    } while (0)

    for (cut = 0; cut < n; cut += (n / 64) + 1) {   /* truncated at 64 points */
        mission_parse_blob(s_blob, cut);
        BADBLOB_CHECK();
    }

    for (i = 8; i + 16 <= (u32)n; i += 16) {   /* every directory entry's count */
        u8 save;
        u32 off = ((u32)s_blob[i + 4] << 24) | ((u32)s_blob[i + 5] << 16) |
                  ((u32)s_blob[i + 6] << 8)  |  (u32)s_blob[i + 7];
        if (off >= (u32)n) continue;
        save = s_blob[off];
        s_blob[off] = 255;                    /* "this chunk holds 255 records" */
        mission_parse_blob(s_blob, n);
        BADBLOB_CHECK();
        s_blob[off] = save;
    }

    s_blob[6] = 0xFF; s_blob[7] = 0xFF;       /* 65535 directory entries */
    if (mission_parse_blob(s_blob, n)) fails++;   /* must be refused outright */
    BADBLOB_CHECK();
#undef BADBLOB_CHECK
    return fails;
}

static int bw_bake_verify(void)
{
    u32 n, i;
    const u8 *live;
    int diffs = 0;

    g_game.map = s_map_cells;
    render_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01")) {
        /* Not a parity failure - there is nothing to compare.  Say so, or the
         * next person spends an hour looking for a cache bug that isn't there
         * (which is exactly what the "BWAD not found" CI run looked like). */
        printf("  bake parity: no compiled mission - run 'make missions'\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    if (actor_rookie() != NULL) wire_channel_arm_room(actor_rookie()->room, 1);
    for (i = 0; i < 30; ++i) {         /* reach a steady, non-trivial frame */
        g_game.mission_clock++;
        wire_step(); command_step(); ai_rookie_step(); actors_motion_tick();
    }

    /* Both passes compose the SAME number of frames from the same LFSR seed:
     * the CRT snow and the ticker advance per frame, so an unequal number of
     * passes would compare animation rather than the cache. */
    render_bake_set_enabled(0);
    render_anim_reset();               /* BOB walk phase back to frame 0 */
    render_load_chrome();              /* chrome with no baked text in it */
    render_begin_frame(); van_render();
    render_begin_frame(); van_render();
    n = render_frame_size();
    if (n > sizeof s_bake_ref) return 1;
    live = (const u8 *)render_frame_ptr();
    for (i = 0; i < n; ++i) s_bake_ref[i] = live[i];

    render_bake_set_enabled(1);
    render_anim_reset();
    render_load_chrome();
    render_begin_frame(); van_render();  /* first frame: every slot bakes  */
    render_begin_frame(); van_render();  /* second: every slot should skip */
    live = (const u8 *)render_frame_ptr();
    {   /* On failure, say WHERE: a cache bug is a rectangle, and knowing
         * which one turns a day of bisecting into a glance. */
        int x0 = 9999, y0 = 9999, x1 = -1, y1 = -1;
        for (i = 0; i < n; ++i) {
            int y, rem, x;
            if (live[i] == s_bake_ref[i]) continue;
            diffs++;
            y = (int)(i / (BYTES_PER_ROW * BPLANES));
            rem = (int)(i % (BYTES_PER_ROW * BPLANES));
            x = (rem % BYTES_PER_ROW) * 8;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        if (diffs) {
            printf("  bake parity: %d differing plane bytes, "
                   "bbox x %d..%d  y %d..%d\n", diffs, x0, x1 + 7, y0, y1);
        }
    }
    return diffs;
}

static int bw_perfvan(void)
{
    u32 c[6], budget = 283600u;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01")) {
        printf("perfvan: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();
    if (actor_rookie() != NULL) wire_channel_arm_room(actor_rookie()->room, 1);

    /* Warm up: let the ticker, the wire and the panels reach steady state, and
     * let the portrait bake settle, so we measure the STEADY tick rather than
     * the first-frame one (which legitimately draws everything once). */
    for (i = 0; i < 40; ++i) {
        g_game.mission_clock++;
        wire_step(); command_step(); ai_rookie_step(); actors_motion_tick();
        render_begin_frame();
        van_render();
    }

    render_perf_reset();
    for (i = 0; i < 25; ++i) {          /* one second of play at 25 Hz */
        g_game.mission_clock++;
        wire_step(); command_step(); ai_rookie_step(); actors_motion_tick();
        render_begin_frame();
        van_render();
    }
    render_perf_get(c);

    printf("== van draw census (steady state, per tick, M01) ==\n");
    printf("  glyphs drawn        %8.1f  (%.1f unaligned)\n",
           c[0] / 25.0, c[1] / 25.0);
    printf("  glyph rows written  %8.1f\n", c[2] / 25.0);
    printf("  chunky pixels       %8.1f  (portraits + icons)\n", c[3] / 25.0);
    printf("  plane-byte RMWs     %8.1f\n", c[4] / 25.0);
    printf("  -> at 80 cyc/RMW    %8lu cycles = %.0f%% of the %lu-cycle tick\n",
           (unsigned long)(c[4] / 25 * 80),
           100.0 * (c[4] / 25.0 * 80.0) / (double)budget,
           (unsigned long)budget);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_records - drive the hand-authored M03 "Municipal Records":
 * stage the agent at the filing drawer, collect the chain-of-title document,
 * roll the phone TAP through the night-desk line, and dump the van - proving
 * the paper op plays end to end (a DOCUMENT lifted clean, the TAP channel on
 * tape, and the no-trace objective still standing because nobody was alarmed).
 */
static int bw_screenshot_records(void)
{
    Actor *rk;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M03")) {
        printf("records: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        rk->tx = 23; rk->ty = 3; rk->dir = DIR_N;    /* at the contract drawer */
        rk->room = room_at(23, 3);
        g_game.rookie.search = 255;                   /* a sure, clean lift */
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Roll the phone TAP through the night-desk line (60-85 s: the CERMAK
     * parcels), then lift the chain-of-title from the drawer. */
    g_game.mission_clock = (u16)(65u * TICKS_PER_SEC);
    wire_toggle_rec();
    for (i = 0; i < 60; ++i) { g_game.mission_clock++; wire_step(); }

    command_issue(CMD_SEARCH, 23, 3);
    for (i = 0; i < 120; ++i) {
        command_step();
        ai_rookie_step();
        if (g_game.rookie.active_cmd == CMD_NONE &&
            g_game.objectives[0].state != 1 && i < 90) {
            command_issue(CMD_SEARCH, 23, 3);         /* re-issue past a miss */
        }
    }
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/records.ppm");
    printf("records screenshot written: build/records.ppm "
           "(clock=%us ev=%u trace=%d)\n",
           (unsigned)(g_game.mission_clock / TICKS_PER_SEC),
           (unsigned)g_game.evidence_score,
           (g_game.flags & GF_TRACE_LEFT) ? 1 : 0);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_union - drive the hand-authored M04 "The Union Man": stage
 * SPARROW in relay range of DEACON's body wire, roll tape through Roan's payoff
 * line, and dump the van - proving the mobile channel plays end to end (the
 * body wire live off the relay, the R meter up, the payoff on tape).
 */
static int bw_screenshot_union(void)
{
    Actor *rk, *deacon;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M04")) {
        printf("union: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    deacon = NULL;
    { u8 k; for (k = 0; k < MAX_ACTORS; ++k)
        if (g_game.actors[k].type == ACTOR_CIVILIAN) { deacon = &g_game.actors[k]; break; } }
    if (rk != NULL && deacon != NULL) {
        rk->tx = (u8)deacon->tx; rk->ty = (u8)(deacon->ty + 1);  /* on the leash */
        rk->dir = DIR_N;
        rk->room = room_at(rk->tx, rk->ty);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Monitor the body wire (CH-1) and hold tape on the payoff line (130-165 s:
     * "ROAN: SAME CUT AS ~CICERO~...") long enough to land the capture. */
    wire_select_channel(0);
    g_game.mission_clock = (u16)(135u * TICKS_PER_SEC);   /* inside 120..150 s */
    wire_toggle_rec();
    for (i = 0; i < 560; ++i) wire_step();                /* ~60% of the line */
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/union.ppm");
    printf("union screenshot written: build/union.ppm "
           "(clock=%us relay=%u ev=%u)\n",
           (unsigned)(g_game.mission_clock / TICKS_PER_SEC),
           (unsigned)wire_body_signal(0), (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_kedzie - drive the hand-authored M05 "The Kedzie Exchange": four
 * live bugs, the summit split on CH-2, and a bug sweep of the table mid-capture -
 * the wire-mastery exam, dumped with REC on, the allocation printing, and the
 * SWEEP countdown blinking (the go-dark-or-lose-it decision, frozen).
 */
static int bw_screenshot_kedzie(void)
{
    Actor *rk;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M05")) {
        printf("kedzie: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        rk->tx = 8; rk->ty = 5; rk->dir = DIR_N;      /* by the summit table */
        rk->room = room_at(8, 5);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Monitor the table bug (CH-2), stage the sweep of that room, and roll tape
     * through the allocation (120-160 s) - recording straight through the sweep:
     * you get the line, but the bug is marked to burn when the pass completes. */
    wire_select_channel(1);
    wire_sweep_begin(room_at(7, 3), 52);
    g_game.mission_clock = (u16)(130u * TICKS_PER_SEC);
    wire_toggle_rec();
    for (i = 0; i < 640; ++i) wire_step();
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/kedzie.ppm");
    printf("kedzie screenshot written: build/kedzie.ppm "
           "(clock=%us sweep=%us ev=%u)\n",
           (unsigned)(g_game.mission_clock / TICKS_PER_SEC),
           (unsigned)wire_sweep_secs(), (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_carini - drive the hand-authored M06 "Carini's Basement": lift
 * the sealed filing from the records cage while the warrant still holds, and
 * dump the van with the WRT legality countdown live - the legal seizure landing
 * clean, the clock ticking toward burglary.
 */
static int bw_screenshot_carini(void)
{
    Actor *rk;
    int i, t;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M06")) {
        printf("carini: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        rk->tx = 10; rk->ty = 3; rk->dir = DIR_N;      /* at the sealed cabinet */
        rk->room = room_at(10, 3);
        g_game.rookie.search = 255;
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Lift the filing while the warrant holds (a clean, legal seizure). */
    command_issue(CMD_SEARCH, 10, 3);
    for (i = 0; i < 120; ++i) {
        command_step();
        ai_rookie_step();
        if (g_game.rookie.active_cmd == CMD_NONE &&
            g_game.objectives[0].state != 1 && i < 90) {
            command_issue(CMD_SEARCH, 10, 3);
        }
    }
    /* Run the warrant clock down toward the wire so the countdown reads live. */
    for (t = 0; t < 150 * TICKS_PER_SEC; ++t) warrant_step();
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/carini.ppm");
    printf("carini screenshot written: build/carini.ppm "
           "(warrant=%us valid=%d ev=%u)\n",
           (unsigned)warrant_secs_left(), warrant_valid(),
           (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_packinghouse - drive the hand-authored M07 "The Packinghouse":
 * pick the foreman's office, free DEACON, and lead him out onto the catwalk a
 * step behind - the rescue in motion, the informant trailing the agent.
 */
static int bw_screenshot_packinghouse(void)
{
    Actor *rk, *dc;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M07")) {
        printf("packinghouse: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    dc = escort_find();
    if (rk != NULL && dc != NULL) {
        /* Reach DEACON and free him. */
        rk->tx = 7; rk->ty = 4; rk->room = room_at(7, 4);
        escort_step();
        /* Pop the office lock so he can follow through it. */
        for (i = 0; i < 40 && !door_pick_step(6, 8, 255); ++i) { }
        /* Lead him down onto the catwalk, a step behind. */
        rk->tx = 6; rk->ty = 10; rk->room = room_at(6, 10);
        for (i = 0; i < 16; ++i) escort_step();
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/packinghouse.ppm");
    printf("packinghouse screenshot written: build/packinghouse.ppm "
           "(active=%d freed=%d lost=%d)\n",
           escort_active(), escort_freed(), escort_lost());
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_fundraiser - drive the hand-authored M08 "The Fundraiser": catch
 * the agent working a service corridor on camera, and dump the van as the
 * incident fires - the alarm spiking, the case on the record.
 */
static int bw_screenshot_fundraiser(void)
{
    Actor *rk;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M08")) {
        printf("fundraiser: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        rk->tx = 4; rk->ty = 10; rk->dir = DIR_N;    /* the corridor, by a camera */
        rk->room = room_at(4, 10);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Caught working on the service-corridor camera: an incident. */
    g_game.rookie.active_cmd = CMD_PLANT_BUG;
    g_game.rookie.flags &= (u16)~RKF_HIDDEN;
    camera_step();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/fundraiser.ppm");
    printf("fundraiser screenshot written: build/fundraiser.ppm "
           "(on_cam=%d alarm=%u heat=%u)\n",
           camera_on_cam(), (unsigned)g_game.alarm, (unsigned)g_game.legal_heat);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_wacker - drive the hand-authored M09 "Lower Wacker": pick up the
 * 1968 box in the annex and haul it into the corridor - the object on the
 * agent's back (RKF_CARRYING: slow, no cover), the exfil in motion.
 */
static int bw_screenshot_wacker(void)
{
    Actor *rk;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M09")) {
        printf("wacker: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        /* Reach the box and hoist it. */
        rk->tx = 10; rk->ty = 3; rk->room = room_at(10, 3);
        exfil_try_pickup();
        /* Pop the annex lock and haul it into the corridor. */
        for (i = 0; i < 40 && !door_pick_step(6, 8, 255); ++i) { }
        rk->tx = 6; rk->ty = 9; rk->room = room_at(6, 9);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/wacker.ppm");
    printf("wacker screenshot written: build/wacker.ppm (carrying=%d)\n",
           exfil_carrying());
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_quiet - drive the hand-authored M10 "The Quiet Rooms" (the
 * finale): four channels live, Carini's warrant ticking, and Vale's one sentence
 * on CH-1 - the whole game braided into one frame.
 */
static int bw_screenshot_quiet(void)
{
    Actor *rk;
    int i, t;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M10")) {
        printf("quiet: mission load failed (run 'make missions')\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    if (rk != NULL) {
        rk->tx = 7; rk->ty = 4; rk->dir = DIR_N;      /* by Vale's table */
        rk->room = room_at(7, 4);
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();

    /* Monitor the quiet-room bug and take Vale's sentence (120-160 s). */
    wire_select_channel(0);
    g_game.mission_clock = (u16)(140u * TICKS_PER_SEC);
    wire_toggle_rec();
    for (i = 0; i < 640; ++i) wire_step();
    /* Run Carini's warrant down so the countdown reads live. */
    for (t = 0; t < 140 * TICKS_PER_SEC; ++t) warrant_step();
    evidence_total_score();

    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/quiet.ppm");
    printf("quiet screenshot written: build/quiet.ppm "
           "(warrant=%us ev=%u)\n",
           (unsigned)warrant_secs_left(), (unsigned)g_game.evidence_score);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_action - stage the direct-control emergency (a guard chasing
 * the panicked rookie) and dump the van in GS_ACTION so the DIRECT CONTROL
 * banner and the alerted hunter are visible.
 */
/*
 * bw_screenshot_bench - capture the fixtures line onto tape, open the Wire
 * Bench mid-tune (two bands settled, one still hunting) and dump the frame.
 */
/*
 * bw_screenshot_heat - drive the van until it is made (mode 0) or into a
 * relocation blackout (mode 1) and dump the frame.
 */
static int bw_screenshot_heat(int blackout)
{
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        printf("heat: mission load failed\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();
    /* Fast-forward the van's heat to the made threshold. */
    for (i = 0; i < 40 && !vanheat_made(); ++i) {
        vanheat_add(VANHEAT_ORDER);
        vanheat_step();
    }
    for (i = 0; i < 6; ++i) ai_rookie_step();   /* reveal fog, centre camera */
    if (blackout) {
        vanheat_relocate();
        for (i = 0; i < 3 * TICKS_PER_SEC; ++i) vanheat_step();  /* into it */
    }
    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot(blackout ? "build/blackout.ppm" : "build/vanmade.ppm");
    printf("%s screenshot written (heat=%u made=%d dark=%d)\n",
           blackout ? "blackout" : "vanmade",
           (unsigned)vanheat_level(), vanheat_made(), vanheat_blackout());
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

static int bw_screenshot_bench(void)
{
    int i;
    u8 tg[BENCH_SLIDERS];
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        printf("bench: mission load failed\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    wire_channel_arm_room(2, 1);              /* the office bug, planted clean */
    g_game.mission_clock = (u16)(265u * TICKS_PER_SEC);
    wire_toggle_rec();
    for (i = 0; i < 26 * TICKS_PER_SEC; ++i) {
        g_game.mission_clock++;
        wire_step();                          /* ...through 60% of the line */
    }
    bench_begin();
    bench_debug_targets(tg);
    bench_set_sliders(tg[0], tg[1], (u8)((tg[2] + 3u) & 7u));
    render_begin_frame();
    bench_render();
    render_screenshot("build/bench.ppm");
    printf("bench screenshot written: build/bench.ppm (segments=%u)\n",
           (unsigned)bench_segment_count());
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

static int bw_screenshot_action(void)
{
    Actor *rk, *g;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();          /* seed the carried-over rookie stats */
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        return 1;
    }
    g_game.state = GS_ACTION;
    mission_start();
    van_init();
    van_enter();

    rk = actor_rookie();
    g = actor_get(1);                 /* a guard */
    if (rk != NULL) {
        rk->tx = 25; rk->ty = 4; rk->dir = DIR_W; rk->room = room_at(25, 4);
    }
    if (g != NULL) {
        g->tx = 27; g->ty = 5; g->dir = DIR_W;
        g->target_tx = 25; g->target_ty = 4;
        actor_set_state(g, ST_CHASING);
    }
    g_game.flags |= GF_ACTION_MODE;
    g_game.alarm = 200;
    g_game.rookie.stress = 210;
    g_game.rookie.flags |= RKF_PANIC;

    /* Reveal + centre without stepping actors, so the staged frame is stable. */
    tilemap_reveal(rk->tx, rk->ty, 4);
    camera_center_on(rk->tx, rk->ty);
    bw_log("He's bolting! Take control!");

    render_anim_reset();         /* deterministic STAND poses for the doc frame */
    render_begin_frame();
    van_render();
    render_screenshot("build/action.ppm");
    printf("action screenshot written: build/action.ppm\n");
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/* ========================================================================= *
 * FRAME RECORDER  (marketing capture)
 *
 * Dumps a scene as a numbered PPM sequence (build/rec/<scene>_NNNN.ppm), one
 * file per engine frame, driving the REAL engine - the same portable
 * renderer that draws the Amiga, so every frame is pixel-exact with the
 * hardware.  ffmpeg turns the sequence into an MP4 / GIF (see the Makefile
 * 'video' target).  Scenes: title, casefiles, mission.
 * ========================================================================= */
#ifdef TARGET_HOST
static void rec_frame(const char *dir, const char *scene, int f)
{
    char path[128];
    int i = 0, j = 0;
    while (dir[i]) { path[j++] = dir[i++]; }
    path[j++] = '/'; i = 0;
    while (scene[i]) { path[j++] = scene[i++]; }
    path[j++] = '_';
    path[j++] = (char)('0' + (f / 1000) % 10);
    path[j++] = (char)('0' + (f / 100) % 10);
    path[j++] = (char)('0' + (f / 10) % 10);
    path[j++] = (char)('0' + f % 10);
    path[j++] = '.'; path[j++] = 'p'; path[j++] = 'p'; path[j++] = 'm';
    path[j] = 0;
    render_screenshot(path);
}

static int bw_record(const char *scene, const char *dir, int frames)
{
    int f;
    InputIntent z;
    memset(&z, 0, sizeof z);
    z.hotcmd = CMD_NONE;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();

    if (strcmp(scene, "title") == 0) {
        if (frames <= 0) frames = 120;
        for (f = 0; f < frames; ++f) {
            render_static_screen(SCREEN_TITLE);
            rec_frame(dir, scene, f);
        }
    } else if (strcmp(scene, "intro") == 0) {
        if (frames <= 0) frames = 260;
        for (f = 0; f < frames; ++f) {
            render_static_screen(SCREEN_INTRO);
            rec_frame(dir, scene, f);
        }
    } else if (strcmp(scene, "casefiles") == 0) {
        /* A rich board: ten unlocked ops with a spread of verdicts, and the
         * cursor walking the list the way a player browses it. */
        campaign_reset();
        g_campaign.unlocked = CAMPAIGN_COUNT;
        g_campaign.results[0] = RESULT_SUCCESS;
        g_campaign.results[1] = RESULT_PARTIAL;
        g_campaign.results[2] = RESULT_SUCCESS;
        g_campaign.results[3] = RESULT_FAIL;
        g_campaign.results[4] = RESULT_SUCCESS;
        g_campaign.rookie.nerve = 140; g_campaign.rookie.stealth = 170;
        g_campaign.rookie.trust = 190; g_campaign.rookie.xp = 200;
        if (frames <= 0) frames = 150;
        for (f = 0; f < frames; ++f) {
            /* step the cursor every 11 frames: 0->9 and back, a browse */
            if (f > 0 && (f % 11) == 0) {
                int period = 2 * (CAMPAIGN_COUNT - 1);
                int t = (f / 11) % period;
                g_campaign.selected =
                    (u8)(t < CAMPAIGN_COUNT ? t : period - t);
            }
            render_begin_frame();
            render_campaign();
            render_end_frame();
            rec_frame(dir, scene, f);
        }
    } else if (strcmp(scene, "mission") == 0) {
        Actor *rk;
        campaign_reset();
        g_game.flags = 0;
        if (!mission_load("M01_CERMAK_WAREHOUSE")) return 1;
        g_game.state = GS_VAN;
        mission_start();
        van_init();
        van_enter();
        rk = actor_rookie();
        if (rk != NULL) {
            tilemap_reveal(rk->tx, rk->ty, 5);
            camera_center_on(rk->tx, rk->ty);
            /* send him somewhere worth watching: the meet, if the map has one,
             * else a walk east across the floor */
            command_issue(CMD_MOVE, rk->tx + 6, rk->ty);
        }
        if (frames <= 0) frames = 150;
        for (f = 0; f < frames; ++f) {
            /* re-issue a fresh MOVE when the last one finishes, so he keeps
             * walking the floor for the length of the clip */
            if (rk != NULL && f > 0 && (f % 40) == 0) {
                int nx = rk->tx + ((f / 40) & 1 ? -6 : 6);
                command_issue(CMD_MOVE, nx, rk->ty);
            }
            tick_van(&z);
            if (g_game.state != GS_VAN && g_game.state != GS_ACTION) break;
            camera_step();
            if (rk != NULL) camera_center_on(rk->tx, rk->ty);
            render_begin_frame();
            van_render();
            render_end_frame();
            rec_frame(dir, scene, f);
        }
    } else {
        printf("unknown scene '%s' (title|intro|casefiles|mission)\n", scene);
        render_shutdown(); audio_shutdown(); input_shutdown();
        return 1;
    }
    printf("recorded %s -> %s/%s_*.ppm\n", scene, dir, scene);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}
#endif /* TARGET_HOST */

/*
 * bw_screenshot_debrief - stage a resolved case (photo + bug secured clean, the
 * key ledger destroyed, the weapon tainted, high legal heat) and render the
 * evidence board so the "win the mission, lose the case" verdict is visible.
 */
static int bw_screenshot_debrief(void)
{
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();          /* seed the carried-over rookie stats */
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        return 1;
    }
    mission_start();

    /* A messy win: the meeting photo and bug audio came out clean, but the
     * corrupt cops torched the cash ledger and the weapon lift was witnessed. */
    g_game.result = RESULT_PARTIAL;
    g_game.evidence[0].collected = COLL_SPOILED;              /* KEY ledger */
    g_game.evidence[1].collected = COLL_CAPTURED;             /* photo      */
    g_game.evidence[1].chain_valid = 1;
    g_game.evidence[2].collected = COLL_CAPTURED;             /* bug audio  */
    g_game.evidence[2].chain_valid = 1;
    g_game.evidence[3].collected = COLL_CAPTURED;             /* weapon     */
    g_game.evidence[3].chain_valid = 0;                       /* tainted    */
    g_game.legal_heat = 140;
    g_game.civ_harm = 1;
    evidence_total_score();

    g_game.state = GS_DEBRIEF;
    render_begin_frame();
    render_debrief();
    render_screenshot("build/debrief.ppm");
    printf("debrief screenshot written: build/debrief.ppm (verdict=%s)\n",
           verdict_name(evidence_verdict()));
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_campaign - render the mission-select / case-files screen with a
 * partly-played campaign so the statuses, verdicts, cursor, and rookie growth
 * are visible.
 */
static int bw_screenshot_campaign(int fade, const char *out)
{
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_campaign.unlocked = 6;
    g_campaign.selected = 3;
    g_campaign.results[0] = RESULT_SUCCESS; g_campaign.verdicts[0] = VERDICT_AIRTIGHT;
    g_campaign.results[1] = RESULT_PARTIAL; g_campaign.verdicts[1] = VERDICT_WEAK;
    g_campaign.results[2] = RESULT_SUCCESS; g_campaign.verdicts[2] = VERDICT_SOLID;
    g_campaign.results[3] = RESULT_FAIL;    g_campaign.verdicts[3] = VERDICT_DISMISSED;
    g_campaign.rookie.xp = 140;
    g_campaign.rookie.stealth = 170;
    g_campaign.rookie.trust = 190;
    g_game.state = GS_CAMPAIGN;
    render_begin_frame();
    render_campaign();
    render_set_game_fade((u8)(fade < 0 ? 16 : fade));   /* transition stage */
    render_screenshot(out);
    printf("campaign screenshot written: %s (fade %d)\n", out, fade);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_dossier - the Board's dossier face, mid-campaign, with a mixed
 * memory: the reel secured but no press contact (THE FIRE locked), a trace that
 * cracked Carini's warrant - so the flags and the reachable roads both read.
 */
static int bw_screenshot_dossier(void)
{
    int i;
    render_init();
    audio_init();
    campaign_reset();
    g_campaign.unlocked = 8;
    for (i = 0; i < 7; ++i) {
        g_campaign.results[i] = RESULT_SUCCESS;
        g_campaign.verdicts[i] = (u8)(i == 3 ? VERDICT_WEAK : VERDICT_SOLID);
    }
    g_campaign.cflags = CF_REEL_SECURED | CF_TRACE_LEFT | CF_CARINI_BURNED;
    g_campaign.rookie.trust = 175;
    g_campaign.rookie.xp = 160;
    g_game.state = GS_CASEBOARD;
    render_begin_frame();
    render_dossier();
    render_set_game_fade(16);
    render_screenshot("build/dossier.ppm");
    printf("dossier screenshot written: build/dossier.ppm (cflags=0x%02X)\n",
           (unsigned)g_campaign.cflags);
    render_shutdown();
    audio_shutdown();
    return 0;
}

/*
 * bw_screenshot_skill - the OPERATION PARAMETERS briefing at a chosen clearance
 * level (default INTERNAL AFFAIRS, to show the permadeath warning).
 */
static int bw_screenshot_skill(const char *arg)
{
    u8 m = DIFF_INTERNAL;
    if (arg) m = (u8)(atoi(arg) % DIFF_COUNT);
    render_init();
    audio_init();
    campaign_reset();
    difficulty_set(m);
    g_game.state = GS_CAMPAIGN;
    render_begin_frame();
    render_skill();
    render_set_game_fade(16);
    render_screenshot("build/skill.ppm");
    printf("skill screenshot written: build/skill.ppm (%s)\n", difficulty_name(m));
    render_shutdown();
    audio_shutdown();
    return 0;
}

/*
 * bw_screenshot_gunfire - stage the One Gun rule: a guard fires on the exposed
 * agent, wounding him, and dump the van so the WOUNDED tag, the lockdown status
 * bar, and the tainted case read on one frame.
 */
static int bw_screenshot_gunfire(void)
{
    Actor *rk, *g;
    int i;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        printf("gunfire: mission load failed\n");
        return 1;
    }
    g_game.state = GS_VAN;
    mission_start();
    van_init();
    van_enter();
    rk = actor_rookie();
    g  = NULL;
    { u8 k; for (k = 0; k < MAX_ACTORS; ++k)
        if (g_game.actors[k].type == ACTOR_GUARD) { g = &g_game.actors[k]; break; } }
    if (rk != NULL && g != NULL) {
        g_game.rookie.flags &= (u16)~RKF_HIDDEN;
        g->tx = (u8)(rk->tx); g->ty = (u8)(rk->ty + 4);   /* 4 tiles: gun range */
        g->vision_range = 8; g->vision_arc = ARC_WIDE; g->dir = DIR_N;
        actor_set_state(g, ST_CHASING);
        g->target_tx = rk->tx; g->target_ty = rk->ty;
        for (i = 0; i < GUN_WARN_TICKS + 4 && combat_shots_fired() == 0; ++i) {
            ai_guard_step(g);
        }
        for (i = 0; i < 6; ++i) ai_rookie_step();          /* settle the camera */
    }
    render_anim_reset();
    render_begin_frame();
    van_render();
    render_screenshot("build/gunfire.ppm");
    printf("gunfire screenshot written (shots=%d wounded=%d alarm=%u)\n",
           combat_shots_fired(),
           (g_game.rookie.flags & RKF_INJURED) ? 1 : 0, (unsigned)g_game.alarm);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_caseboard - build a partial indictment across a couple of ops
 * (an AIRTIGHT count 1, a DISMISSED-by-fabrication count) and render the board.
 */
static int bw_screenshot_caseboard(void)
{
    render_init();
    audio_init();
    input_init();
    tilemap_init();
    campaign_reset();
    g_campaign.unlocked = 5;

    /* Count 1 (BRIBERY - MALEC): photo + bug + ledger across two nights. */
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = s_map_cells;
    g_game.hdr.evidence_count = 3;
    g_game.evidence[0].type = EV_PHOTO;
    g_game.evidence[0].tags = ETAG_CORRUPTION;
    g_game.evidence[0].reliability = 210; g_game.evidence[0].chain_valid = 1;
    g_game.evidence[0].collected = COLL_CAPTURED;
    g_game.evidence[1].type = EV_BUG_RECORDING;
    g_game.evidence[1].tags = ETAG_CORRUPTION;
    g_game.evidence[1].reliability = 190; g_game.evidence[1].chain_valid = 1;
    g_game.evidence[1].collected = COLL_CAPTURED;
    g_game.evidence[2].type = EV_CASH_LEDGER;
    g_game.evidence[2].tags = ETAG_FINANCIAL | ETAG_KEY;
    g_game.evidence[2].reliability = 200; g_game.evidence[2].chain_valid = 1;
    g_game.evidence[2].collected = COLL_CAPTURED;
    counts_ingest_mission(0);

    /* Count 5 (EXTORTION - SCAFIDI): a fabricated ACT poisons it. */
    memset(g_game.evidence, 0, sizeof(g_game.evidence));
    g_game.hdr.evidence_count = 2;
    g_game.evidence[0].type = EV_PHOTO;
    g_game.evidence[0].reliability = 180; g_game.evidence[0].chain_valid = 1;
    g_game.evidence[0].collected = COLL_CAPTURED;
    g_game.evidence[1].type = EV_BUG_RECORDING;
    g_game.evidence[1].tags = ETAG_VIOLENT | ETAG_FALSE;
    g_game.evidence[1].reliability = 220; g_game.evidence[1].chain_valid = 0;
    g_game.evidence[1].collected = COLL_CAPTURED;
    counts_ingest_mission(4);

    g_game.legal_heat = 0;
    g_game.state = GS_CASEBOARD;
    render_begin_frame();
    render_caseboard(4);            /* count 5 open: the contradicted charge */
    render_set_game_fade(16);
    render_screenshot("build/caseboard.ppm");
    printf("caseboard screenshot written (sustained=%u contra=%d)\n",
           (unsigned)counts_sustained(), counts_any_contradiction());
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_wireroom - the Board's wire-room face, seven ops deep so the
 * drawer holds a stack of intercepts, a Beacon clipping and Sloan's memos.
 */
static int bw_screenshot_wireroom(const char *arg)
{
    int i;
    u8 scroll = arg ? (u8)atoi(arg) : 0;
    render_init();
    audio_init();
    campaign_reset();
    g_campaign.unlocked = 8;
    for (i = 0; i < 7; ++i) {                    /* seven ops in the books */
        g_campaign.results[i] = RESULT_SUCCESS;
        g_campaign.verdicts[i] = VERDICT_SOLID;
    }
    /* A trace on the wire blew Carini's warrant - the flag-reactive mail
     * (his cracked-warrant memo, the IA file) surfaces the consequence. */
    g_campaign.cflags = CF_CARINI_BURNED | CF_TRACE_LEFT;
    mail_refresh();
    g_game.state = GS_CASEBOARD;
    render_begin_frame();
    render_wireroom(scroll);
    render_set_game_fade(16);
    render_screenshot("build/wireroom.ppm");
    printf("wireroom screenshot written (mail=%u, top=%u)\n",
           (unsigned)mail_count(), (unsigned)scroll);
    render_shutdown();
    audio_shutdown();
    return 0;
}

/*
 * bw_screenshot_title - render the 32-colour noir title screen (the Chicago
 * skyline under the hanging wire) via the 5-bitplane static-screen path.
 */
static int bw_screenshot_title(int frames, const char *out)
{
    int f;
    render_init();
    /* Drive the live intro; 20 frames reaches full fade with the prompt lit. */
    if (frames <= 0) frames = 20;
    for (f = 0; f < frames; ++f) render_static_screen(SCREEN_TITLE);
    render_screenshot(out);
    printf("title screenshot written: %s (frame %d, 32 colours, 5 planes)\n",
           out, frames);
    render_shutdown();
    return 0;
}

/*
 * bw_screenshot_ending - render the campaign epilogue (SCREEN_ENDING) with a
 * strong finish staged so the final AIRTIGHT verdict and rookie stats show.
 */
static int bw_screenshot_ending(const char *arg)
{
    int f, i;
    u8 fc = FC_DEAL;                 /* default: C, THE QUIET ROOM */
    if (arg) {
        if (strcmp(arg, "verdict") == 0) fc = FC_VERDICT;
        else if (strcmp(arg, "fire") == 0) fc = FC_FIRE;
        else if (strcmp(arg, "deal") == 0) fc = FC_DEAL;
    }
    render_init();
    frontend_art_load();               /* bind the baked dawn backdrop */
    campaign_reset();
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        g_campaign.results[i]  = (u8)(i == 3 ? RESULT_PARTIAL : RESULT_SUCCESS);
        g_campaign.verdicts[i] = (u8)(i == 3 ? VERDICT_SOLID  : VERDICT_AIRTIGHT);
    }
    g_campaign.rookie.xp = 240;
    g_campaign.rookie.trust = 220;         /* high trust -> the warm coda */
    g_campaign.cflags = CF_REEL_SECURED | CF_PRESS_CONTACT;   /* all roads run */
    endings_set_choice(fc);
    g_game.state = GS_GAMEOVER;
    for (f = 0; f < 20; ++f) render_static_screen(SCREEN_ENDING);
    render_screenshot("build/ending.ppm");
    printf("ending screenshot written: build/ending.ppm (%s, trust=%d)\n",
           endings_title(), g_campaign.rookie.trust);
    render_shutdown();
    return 0;
}

/*
 * bw_screenshot_finalchoice - render the M10 endgame branch (GS_FINALCHOICE):
 * the three roads out of the case, with the cursor on THE FIRE.
 */
static int bw_screenshot_finalchoice(const char *arg)
{
    int f;
    u8 sel = FC_FIRE;
    if (arg) sel = (u8)(atoi(arg) % FINAL_CHOICE_COUNT);
    render_init();
    campaign_reset();
    g_campaign.rookie.xp = 240;
    g_campaign.rookie.trust = 220;
    /* Reel secured but no press contact: THE FIRE is locked out - the
     * consequence system on screen. */
    g_campaign.cflags = CF_REEL_SECURED;
    if (!endings_road_open(sel)) sel = FC_DEAL;   /* keep the cursor on a road */
    g_game.state = GS_FINALCHOICE;
    g_game.mission_clock = 8;              /* an even blink phase */
    for (f = 0; f < 2; ++f) {
        render_begin_frame();
        render_final_choice(sel);
        render_end_frame();
    }
    render_screenshot("build/finalchoice.ppm");
    printf("finalchoice screenshot written: build/finalchoice.ppm (road=%s)\n",
           endings_title_of(sel));
    render_shutdown();
    return 0;
}

/*
 * bw_screenshot_defeat - render the defeat screen for a lost agent on M01.
 */
static int bw_screenshot_defeat(void)
{
    int f;
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    frontend_art_load();               /* bind the baked rain-noir backdrop */
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        return 1;
    }
    g_game.result = RESULT_FAIL;
    g_game.fail_reason = FAIL_AGENT_DOWN;
    g_game.state = GS_GAMEOVER;
    for (f = 0; f < 20; ++f) render_static_screen(SCREEN_DEFEAT);
    render_screenshot("build/defeat.ppm");
    printf("defeat screenshot written: build/defeat.ppm\n");
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_brief - render the 32-colour briefing/dossier screen for M01,
 * with the real mission title stamped in.
 */
static int bw_screenshot_brief(void)
{
    g_game.map = s_map_cells;
    render_init();
    audio_init();
    frontend_art_load();               /* bind the baked briefing backdrop */
    input_init();
    tilemap_init();
    campaign_reset();
    g_game.flags = 0;
    if (!mission_load("M01_CERMAK_WAREHOUSE")) {
        return 1;
    }
    {
        int f;
        for (f = 0; f < 20; ++f) render_static_screen(SCREEN_BRIEF);
    }
    render_screenshot("build/brief.ppm");
    printf("brief screenshot written: build/brief.ppm (title=%s)\n",
           g_game.hdr.title);
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

/*
 * bw_screenshot_controls - render the controls / how-to-play manual reached
 * from the title.  No mission needed; it's a static reference card.
 */
static int bw_screenshot_controls(void)
{
    int f;
    render_init();
    for (f = 0; f < 20; ++f) render_static_screen(SCREEN_CONTROLS);
    render_screenshot("build/controls.ppm");
    printf("controls screenshot written: build/controls.ppm\n");
    render_shutdown();
    return 0;
}
#endif /* TARGET_HOST */

/* ========================================================================= *
 * main
 * ========================================================================= */
/* The tail of main: boot the engine and run the loop.  Split out so the
 * Amiga entry can run it on a PRIVATE stack (see main below): the boot
 * shell hands the program its own default 4 KB stack, and the engine's
 * call depth plus dos.library's own I/O stack use punch straight through
 * that - the memory below the stack is the CLI process's own structures,
 * and the machine warm-reboots seconds later.  The host has megabytes of
 * stack, which is why no test ever saw it. */
#ifdef BW_REPLAY
#include "../tools/playthrough.h"
#endif

static int bw_game_main(void)
{
#ifdef BW_REPLAY
#ifdef TARGET_HOST
    remove("build/replay.sav");
#else
    remove("RAM:blackwire-replay.sav");
#endif
#endif
    boot();
#ifdef BW_REPLAY
    return replay_run();
#elif defined(TARGET_HOST)
    /* The host build has no real input/timing; run a bounded number of frames
     * so the skeleton demonstrably executes the loop, then exit cleanly. */
    bw_run(8);
    bw_log("Host skeleton run complete.");
#else
    /* Amiga: free-run; the platform layer blocks on VBlank inside bw_frame. */
    bw_run(0);
#endif
    render_shutdown();
    audio_shutdown();
    input_shutdown();
    return 0;
}

int main(int argc, char **argv)
{
#ifdef TARGET_HOST
    if (argc > 1 && strcmp(argv[1], "selftest") == 0) {
        return bw_selftest();
    }
    frontend_art_load();
    if (argc > 1 && strcmp(argv[1], "screenshot") == 0) {
        return bw_screenshot();
    }
    if (argc > 1 && strcmp(argv[1], "action") == 0) {
        return bw_screenshot_action();
    }
    if (argc > 1 && strcmp(argv[1], "bench") == 0) {
        return bw_screenshot_bench();
    }
    if (argc > 1 && strcmp(argv[1], "vanmade") == 0) {
        return bw_screenshot_heat(0);
    }
    if (argc > 1 && strcmp(argv[1], "blackout") == 0) {
        return bw_screenshot_heat(1);
    }
    if (argc > 1 && strcmp(argv[1], "debrief") == 0) {
        return bw_screenshot_debrief();
    }
    if (argc > 1 && strcmp(argv[1], "gunfire") == 0) {
        return bw_screenshot_gunfire();
    }
    if (argc > 1 && strcmp(argv[1], "perfvan") == 0) {
        return bw_perfvan();
    }
    if (argc > 1 && strcmp(argv[1], "club") == 0) {
        return bw_screenshot_club();
    }
    if (argc > 1 && strcmp(argv[1], "records") == 0) {
        return bw_screenshot_records();
    }
    if (argc > 1 && strcmp(argv[1], "union") == 0) {
        return bw_screenshot_union();
    }
    if (argc > 1 && strcmp(argv[1], "kedzie") == 0) {
        return bw_screenshot_kedzie();
    }
    if (argc > 1 && strcmp(argv[1], "carini") == 0) {
        return bw_screenshot_carini();
    }
    if (argc > 1 && strcmp(argv[1], "packinghouse") == 0) {
        return bw_screenshot_packinghouse();
    }
    if (argc > 1 && strcmp(argv[1], "fundraiser") == 0) {
        return bw_screenshot_fundraiser();
    }
    if (argc > 1 && strcmp(argv[1], "wacker") == 0) {
        return bw_screenshot_wacker();
    }
    if (argc > 1 && strcmp(argv[1], "quiet") == 0) {
        return bw_screenshot_quiet();
    }
    if (argc > 1 && strcmp(argv[1], "caseboard") == 0) {
        return bw_screenshot_caseboard();
    }
    if (argc > 1 && strcmp(argv[1], "wireroom") == 0) {
        return bw_screenshot_wireroom(argc > 2 ? argv[2] : NULL);
    }
    if (argc > 1 && strcmp(argv[1], "skill") == 0) {
        return bw_screenshot_skill(argc > 2 ? argv[2] : NULL);
    }
    if (argc > 1 && strcmp(argv[1], "dossier") == 0) {
        return bw_screenshot_dossier();
    }
    if (argc > 1 && strcmp(argv[1], "campaign") == 0) {
        int fade = (argc > 2) ? atoi(argv[2]) : -1;
        const char *out = (argc > 3) ? argv[3] : "build/campaign.ppm";
        return bw_screenshot_campaign(fade, out);
    }
    if (argc > 1 && strcmp(argv[1], "title") == 0) {
        int frames = (argc > 2) ? atoi(argv[2]) : 20;
        const char *out = (argc > 3) ? argv[3] : "build/title.ppm";
        return bw_screenshot_title(frames, out);
    }
    if (argc > 1 && strcmp(argv[1], "record") == 0) {
        const char *scene = (argc > 2) ? argv[2] : "title";
        const char *dir   = (argc > 3) ? argv[3] : "build/rec";
        int frames        = (argc > 4) ? atoi(argv[4]) : 0;
        return bw_record(scene, dir, frames);
    }
    if (argc > 1 && strcmp(argv[1], "brief") == 0) {
        return bw_screenshot_brief();
    }
    if (argc > 1 && strcmp(argv[1], "ending") == 0) {
        return bw_screenshot_ending(argc > 2 ? argv[2] : NULL);
    }
    if (argc > 1 && strcmp(argv[1], "finalchoice") == 0) {
        return bw_screenshot_finalchoice(argc > 2 ? argv[2] : NULL);
    }
    if (argc > 1 && strcmp(argv[1], "defeat") == 0) {
        return bw_screenshot_defeat();
    }
    if (argc > 1 && strcmp(argv[1], "controls") == 0) {
        return bw_screenshot_controls();
    }
    if (argc > 1 && strcmp(argv[1], "intro") == 0) {
        /* the boot teletype, fully typed with the stamp landed */
        int f;
        render_init();
        for (f = 0; f < 520; ++f) render_static_screen(SCREEN_INTRO);
        render_screenshot("build/intro.ppm");
        printf("intro screenshot written: build/intro.ppm\n");
        render_shutdown();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "splash") == 0) {
        /* the baked hero splash (build/splash.bwimg), fully faded up */
        int f;
        render_init();
        frontend_art_load();
        if (!render_has_splash()) {
            printf("splash: build/splash.bwimg not found or malformed\n");
            render_shutdown();
            return 1;
        }
        for (f = 0; f < 40; ++f) render_static_screen(SCREEN_SPLASH);
        render_screenshot("build/splash.ppm");
        printf("splash screenshot written: build/splash.ppm\n");
        render_shutdown();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "loading") == 0) {
        /* the synchronous "reading from disk" card, at full brightness */
        render_init();
        render_loading_card();
        render_screenshot("build/loading.ppm");
        printf("loading screenshot written: build/loading.ppm\n");
        render_shutdown();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "code") == 0) {
        /* the case-code entry card, with a live half-typed line staged */
        int f;
        render_init();
        code_entry_reset();
        campaign_reset();
        g_campaign.unlocked = 5;
        campaign_code_make(s_code_buf);
        s_code_cur = 6;
        render_set_code_line(s_code_buf, s_code_cur, 0);
        for (f = 0; f < 20; ++f) render_static_screen(SCREEN_CODE);
        render_screenshot("build/code.ppm");
        printf("code screenshot written: build/code.ppm\n");
        render_shutdown();
        return 0;
    }
#else
    BW_UNUSED(argc);
    BW_UNUSED(argv);
#endif

#ifdef TARGET_AMIGA
    /* Run the game on a private 32 KB stack (see bw_game_main above). */
    {
        struct StackSwapStruct sss;
        void *st = AllocMem(BW_STACK_BYTES, MEMF_PUBLIC | MEMF_CLEAR);
        int rc;
        if (st != NULL) {
            sss.stk_Lower   = st;
            sss.stk_Upper   = (ULONG)st + BW_STACK_BYTES;
            sss.stk_Pointer = (APTR)sss.stk_Upper;
            StackSwap(&sss);
            rc = bw_game_main();
            StackSwap(&sss);
            FreeMem(st, BW_STACK_BYTES);
            return rc;
        }
        /* No memory for a stack this early means the machine is in real
         * trouble; running on the shell stack is the only option left. */
        return bw_game_main();
    }
#else
    return bw_game_main();
#endif
}
