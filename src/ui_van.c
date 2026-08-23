/*
 * ui_van.c - Surveillance van: command UI, monitor composition, event log.
 *
 * PARTLY PLATFORM.  Selection/menu logic is portable; rendering is delegated to
 * renderer.c primitives so this file never touches hardware directly.  Owns the
 * MON 4 event-log ring buffer (bw_log forwards here).  Layout per TDD section 4;
 * behaviour per docs/03_VERTICAL_SLICE.md.  Freestanding: no libc string calls.
 */
#include "ui_van.h"
#include "renderer.h"
#include "commands.h"
#include "actors.h"
#include "audio.h"
#include "wire.h"
#include "vanheat.h"

/* Input focus: which zone the d-pad drives. */
#define FOCUS_MAP  0
#define FOCUS_MENU 1
static u8 s_focus;

/* Event-log ring buffer: newest line is always the bottom row. */
static char s_log[MAX_LOG_LINES][LOG_LINE_CHARS + 1];

/* Wire ticker: radio traffic typed out live over the map viewport. */
#define TICKER_CHARS 22                 /* "> " prefix + 22 glyphs = 192 px  */
#define TICKER_HOLD  150                /* ~3 s at 50 Hz once fully typed    */
static char s_tick_text[TICKER_CHARS + 1];
static char s_tick_vis[TICKER_CHARS + 1];
static u8   s_tick_len, s_tick_shown, s_tick_phase;
static u16  s_tick_hold;

/* Command-menu order (indices into the Command enum), laid out 2 columns. */
#define MENU_COUNT 11
static const u8 k_menu[MENU_COUNT] = {
    CMD_MOVE, CMD_WAIT, CMD_HIDE, CMD_SEARCH, CMD_PLANT_BUG, CMD_PHOTO,
    CMD_SHADOW, CMD_INTERROGATE, CMD_ARREST, CMD_RETREAT, CMD_USE_ITEM
};

/* ------------------------------------------------------------------------- *
 * Small freestanding string helpers (avoid libc for the Amiga build).
 * ------------------------------------------------------------------------- */

static void str_copy_clip(char *dst, const char *src, int cap)
{
    int i = 0;
    if (src != NULL) {
        for (; i < cap && src[i]; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = 0;
}

/* ------------------------------------------------------------------------- *
 * Lifecycle.
 * ------------------------------------------------------------------------- */

void van_init(void)
{
    u8 i;
    for (i = 0; i < MAX_LOG_LINES; ++i) {
        s_log[i][0] = 0;
    }
    s_tick_len = 0; s_tick_shown = 0; s_tick_vis[0] = 0; s_tick_hold = 0;
    s_focus = FOCUS_MAP;
    g_game.menu_cursor = 0;

    {
        Actor *r = actor_rookie();
        if (r != NULL) {
            g_game.sel_tx = r->tx;
            g_game.sel_ty = r->ty;
        }
    }
}

void van_enter(void)
{
    /* Repaint the static chrome and force a full panel redraw on (re)entry. */
    render_load_chrome();
    /* STUB M2: mark every monitor zone dirty so the first frame fully draws. */
}

/* ------------------------------------------------------------------------- *
 * Per-tick update.
 * ------------------------------------------------------------------------- */

void van_update(const InputIntent *in)
{
    if (in == NULL) {
        return;
    }

    /* Tab cycles which zone the d-pad controls. */
    if (in->focus_cycle) {
        s_focus = (u8)(s_focus ^ 1u);
        audio_sfx(SFX_UI_MOVE);
    }

    /* The wire console: left hand works the tape while the right hand works
     * the floor (Director's Cut doc 02).  No-ops when no console is fitted. */
    if (in->chan_sel >= 1 && in->chan_sel <= MAX_WIRE_CHANNELS) {
        wire_select_channel((u8)(in->chan_sel - 1));
    }
    if (in->rec_toggle) {
        wire_toggle_rec();
    }
    if (in->mark_key) {
        wire_mark();
    }
    if (in->power_key) {
        wire_toggle_power(wire_monitored());   /* go dark to survive a sweep */
    }

    /* A hotkey issues its command immediately at the current selection tile. */
    if (in->hotcmd != CMD_NONE) {
        command_issue(in->hotcmd, g_game.sel_tx, g_game.sel_ty);
        return;
    }

    /* Mouse/joystick pointing snaps the selection to a specific tile. */
    if (in->point_valid) {
        g_game.sel_tx = in->point_tx;
        g_game.sel_ty = in->point_ty;
    }

    if (s_focus == FOCUS_MENU) {
        /* Move the command cursor through the 10-verb menu (tick per verb). */
        int m = (int)g_game.menu_cursor + in->dy;
        m = BW_CLAMP(m, 0, MENU_COUNT - 1);
        if ((u8)m != g_game.menu_cursor) audio_sfx(SFX_UI_MOVE);
        g_game.menu_cursor = (u8)m;
        if (in->confirm) {
            command_issue(k_menu[g_game.menu_cursor], g_game.sel_tx, g_game.sel_ty);
        }
    } else {
        /* Move the map selection cursor, clamped to the map.  This is the one
         * place the MOUSE delta steers alongside the arrows - pointing is the
         * mouse's job; option menus stay keyboard-only. */
        int sx = (int)g_game.sel_tx + in->dx + in->mdx;
        int sy = (int)g_game.sel_ty + in->dy + in->mdy;
        sx = BW_CLAMP(sx, 0, g_game.map_w ? g_game.map_w - 1 : 0);
        sy = BW_CLAMP(sy, 0, g_game.map_h ? g_game.map_h - 1 : 0);
        g_game.sel_tx = (u8)sx;
        g_game.sel_ty = (u8)sy;
        if (in->confirm) {
            /* Quick-issue a MOVE to the pointed tile. */
            command_issue(CMD_MOVE, g_game.sel_tx, g_game.sel_ty);
        }
    }

    if (in->cancel) {
        s_focus = FOCUS_MAP;                    /* back out to the map */
    }
}

/* ------------------------------------------------------------------------- *
 * Render (composes renderer zones; primitives are no-ops on host).
 * ------------------------------------------------------------------------- */

/* Draw the command menu with availability greying and cursor highlight. */
static void van_render_menu(void)
{
    int i;
    for (i = 0; i < MENU_COUNT; ++i) {
        int col = i & 1;                        /* 2 columns */
        int row = i >> 1;
        int x = 196 + col * 62;                 /* inside the menu bezel */
        int y = 180 + row * 12;                 /* below the bezel top frame */
        u8 cmd = k_menu[i];
        u8 colour;
        if (i == g_game.menu_cursor && s_focus == FOCUS_MENU) {
            colour = 15;                        /* highlighted */
        } else if (!command_available(cmd)) {
            colour = 2;                         /* greyed/disabled */
        } else {
            colour = 5;                         /* normal */
        }
        render_text(x, y, command_name(cmd), colour);
    }
}

void van_render(void)
{
    render_status_bar();        /* timer / tape / heat / suspicion / ev       */
    if (vanheat_blackout()) {
        /* The van's gone dark and moving: the whole console is static. */
        render_van_blackout();
    } else {
        render_map_viewport();      /* MON1                                   */
        render_vision_cones();      /* guard vision cones (under the actors)  */
        render_map_ambience();      /* pulsing glow on evidence / extraction  */
        render_bobs();              /* actors                                 */
        render_order_marker();      /* crosshair on the active order's target */
        render_radar();             /* whole-level radar HUD (corner overlay) */
        render_warrant_hud();       /* the legality-window countdown (M06)    */
        render_panel_camera();      /* MON2                                   */
        render_panel_wire();        /* the wire console: channels, tape, text */
        render_panel_vitals();      /* MON3                                   */
    }
    render_panel_objectives();  /* MON4 top: live objective checklist         */
    render_panel_log();         /* MON4 bottom (reads van_log_line)           */
    van_render_menu();          /* command menu                              */

    /* Wire ticker: radio traffic types itself out along the viewport foot. */
    van_ticker_step();
    if (van_ticker_line()[0] != 0) {
        int ty = VIEW_Y + VIEW_H - 11;
        render_rect(VIEW_X, ty, VIEW_W, 11, 0);
        render_rect(VIEW_X, ty, VIEW_W, 1, 6);
        render_text(VIEW_X + 2, ty + 2, ">", 8);
        render_text(VIEW_X + 12, ty + 2, van_ticker_line(), 10);
    }

    /* The van's been made: the one hard choice sits over the map. */
    if (vanheat_made()) {
        render_van_made();
    }

    if (g_game.flags & GF_PAUSED) {
        /* Surveillance hold: a banner across the viewport; world is frozen. */
        int by = VIEW_Y + VIEW_H / 2 - 10;
        render_rect(VIEW_X + 12, by, VIEW_W - 24, 20, 0);
        render_rect(VIEW_X + 12, by, VIEW_W - 24, 1, 12);
        render_rect(VIEW_X + 12, by + 19, VIEW_W - 24, 1, 12);
        render_text(VIEW_X + 28, by + 6, "SURVEILLANCE HOLD", 15);
    }
}

/* ------------------------------------------------------------------------- *
 * Event log (MON 4).
 * ------------------------------------------------------------------------- */

void van_log(const char *line)
{
    u8 i;
    /* Scroll up by one; newest line goes to the bottom row. */
    for (i = 0; i + 1 < MAX_LOG_LINES; ++i) {
        str_copy_clip(s_log[i], s_log[i + 1], LOG_LINE_CHARS);
    }
    str_copy_clip(s_log[MAX_LOG_LINES - 1], line, LOG_LINE_CHARS);
}

const char *van_log_line(u8 row)
{
    if (row >= MAX_LOG_LINES) {
        return "";
    }
    return s_log[row];
}

/* ------------------------------------------------------------------------- *
 * Wire ticker (radio traffic typed out over the map).
 * ------------------------------------------------------------------------- */

void van_radio(const char *line)
{
    u8 i = 0;
    if (line == NULL) return;
    for (; i < TICKER_CHARS && line[i]; ++i) s_tick_text[i] = line[i];
    s_tick_text[i] = 0;
    s_tick_len = i;
    s_tick_shown = 0;
    s_tick_vis[0] = 0;
    s_tick_phase = 0;
    s_tick_hold = TICKER_HOLD;
}

void van_ticker_step(void)
{
    if (s_tick_len == 0) return;
    if (s_tick_shown < s_tick_len) {
        /* One new character every other step, a soft key-blip every fourth. */
        s_tick_phase++;
        if (s_tick_phase & 1) {
            s_tick_vis[s_tick_shown] = s_tick_text[s_tick_shown];
            s_tick_shown++;
            s_tick_vis[s_tick_shown] = 0;
            if ((s_tick_shown & 3) == 1) audio_sfx(SFX_UI_MOVE);
        }
    } else if (s_tick_hold > 0) {
        s_tick_hold--;
        if (s_tick_hold == 0) {         /* transmission ends: clear the wire */
            s_tick_len = 0;
            s_tick_shown = 0;
            s_tick_vis[0] = 0;
        }
    }
}

const char *van_ticker_line(void)
{
    return s_tick_vis;
}
