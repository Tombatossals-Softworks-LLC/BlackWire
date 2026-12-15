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
#include "tilemap.h"
#include "vanheat.h"

/* Input focus: which zone the d-pad drives. */
#define FOCUS_MAP  0
#define FOCUS_MENU 1
static u8 s_focus;

/* Event-log ring buffer: newest line is always the bottom row. */
static char s_log[MAX_LOG_LINES][LOG_LINE_CHARS + 1];

/* Wire ticker: radio traffic typed out live over the map viewport. */
#define TICKER_CHARS 22                 /* "> " prefix + 22 glyphs = 192 px  */
/* Beat at input cadence even if a frame is skipped or the watch runs at
 * four times speed. Give the last strip of each sentence a longer hold. */
#define TICKER_HOLD  50                 /* ~2 s at the real 25 Hz cadence    */
#define TICKER_HOLD_CONT 28             /* ~1.1 s for a continuation strip   */
static char s_tick_text[TICKER_CHARS + 1];
static char s_tick_vis[TICKER_CHARS + 1];
static u8   s_tick_len, s_tick_shown, s_tick_phase;
static u16  s_tick_hold;

/* Pending ticker chunks.  Radio traffic is written as whole sentences, and
 * the ones that MATTER are the long ones - "THE MEET HAPPENED. WE WERE NOT ON
 * THE WIRE.", "WARRANT'S EXPIRED. ANYTHING NOW IS A BURGLARY."  The ticker
 * used to keep the first 22 characters of those and throw the rest away, so
 * every explanation of a failure reached the player cut off mid-sentence.
 * Now a line is word-wrapped into chunks and the chunks are QUEUED: the wire
 * says the whole thing, one readable strip at a time, and a new transmission
 * never overwrites one still being read. */
#define TICK_QUEUE 6
static char s_tickq[TICK_QUEUE][TICKER_CHARS + 1];
static u8   s_tickq_head, s_tickq_count;

/* The bottom right slot is shared by all three control schemes. */
#define MENU_VERBS 11
#define MENU_WIRE  5
#define MENU_COUNT (MENU_VERBS + MENU_WIRE)
#define MI_REC   (MENU_VERBS + 0)
#define MI_MARK  (MENU_VERBS + 1)
#define MI_DARK  (MENU_VERBS + 2)
#define MI_CHAN  (MENU_VERBS + 3)
#define MI_RUSH  (MENU_VERBS + 4)
#define MENU_X   196
#define MENU_Y   179
#define MENU_COL 62
#define MENU_ROW 9
static const u8 k_menu[MENU_VERBS] = {
    CMD_MOVE, CMD_WAIT, CMD_HIDE, CMD_SEARCH, CMD_PLANT_BUG, CMD_PHOTO,
    CMD_SHADOW, CMD_INTERROGATE, CMD_ARREST, CMD_RETREAT, CMD_USE_ITEM
};
static const char *const k_menu_wire[MENU_WIRE] = {
    "TAPE", "MARK", "DARK", "CHAN", ">> X4"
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
    s_tickq_head = 0; s_tickq_count = 0;      /* nothing pending on the wire */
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

static void activate(u8 sel)
{
    if (sel < MENU_VERBS) {
        command_issue(k_menu[sel], g_game.sel_tx, g_game.sel_ty);
    } else if (sel == MI_REC) {
        wire_toggle_rec();
    } else if (sel == MI_MARK) {
        wire_mark();
    } else if (sel == MI_DARK) {
        wire_toggle_power(wire_monitored());
    } else if (sel == MI_CHAN) {
        u8 n = wire_channel_count();
        if (n > 0) wire_select_channel((u8)((wire_monitored() + 1) % n));
    } else if (sel == MI_RUSH) {
        g_game.flags ^= GF_RUSH;
        audio_sfx(SFX_UI_SELECT);
    }
}

/* A click belongs to exactly one instrument. In particular, a click on an
 * empty part of the console never sends Sparrow to the last map position. */
static void van_click(int x, int y)
{
    int mx, my, hit = render_radar_pick(x, y, &mx, &my);
    if (hit != 0) {
        if (hit > 0) {
            MapCell *c = tilemap_cell(mx, my);
            s_focus = FOCUS_MAP;
            if (tile_is_solid(mx, my)) audio_sfx(SFX_UI_BACK);
            else command_issue((c->flags & TF_EXIT) ? CMD_RETREAT : CMD_MOVE, mx, my);
        }
        return;
    }
    if (x < VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H) {
        int tx = g_game.cam_tx + (x - VIEW_X) / TILE_SIZE;
        int ty = g_game.cam_ty + (y - VIEW_Y) / TILE_SIZE;
        if (tx >= g_game.map_w || ty >= g_game.map_h) return;
        g_game.sel_tx = (u8)tx;
        g_game.sel_ty = (u8)ty;
        s_focus = FOCUS_MAP;
        command_issue(command_quick(tx, ty), tx, ty);
    } else if (x >= MENU_X - 2 && x < SCREEN_W && y >= MENU_Y &&
               y < MENU_Y + MENU_ROW * 8) {
        g_game.menu_cursor = (u8)(2 * ((y - MENU_Y) / MENU_ROW) +
                                  (x >= MENU_X + MENU_COL - 2));
        activate(g_game.menu_cursor);
        s_focus = FOCUS_MAP;
    } else if (x >= 196 && x < 316 && y >= 66 && y < 77) {
        wire_select_channel((u8)((x - 196) / 30));
    } else if (x >= 196 && x < 235 && y >= 77 && y < 86) {
        wire_toggle_rec();
    } else if (x >= 194 && y >= 18 && y < 54) {
        activate(5); /* camera */
    } else if (y < VIEW_Y && x < 56) {
        activate(MI_RUSH);
    }
}

void van_update(const InputIntent *in)
{
    if (in == NULL) {
        return;
    }

    if (in->click) {
        van_click(in->click_x, in->click_y);
        return;
    }
    if (in->rush_key) activate(MI_RUSH);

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

    if (in->point_valid) {
        g_game.sel_tx = in->point_tx;
        g_game.sel_ty = in->point_ty;
    }
    if (in->hotcmd != CMD_NONE) {
        command_issue(in->hotcmd, g_game.sel_tx, g_game.sel_ty);
        return;
    }

    if (s_focus == FOCUS_MENU) {
        /* The menu is a GRID (2 columns), so DOWN must walk a row - it used
         * to take +1, which moves the highlight sideways half the time - and
         * LEFT/RIGHT must change column. */
        int m = (int)g_game.menu_cursor;
        if (in->dy) m += 2 * (in->dy > 0 ? 1 : -1);
        if (in->dx) m += (in->dx > 0 ? 1 : -1);
        m = BW_CLAMP(m, 0, MENU_COUNT - 1);
        if ((u8)m != g_game.menu_cursor) audio_sfx(SFX_UI_MOVE);
        g_game.menu_cursor = (u8)m;
        if (in->confirm) activate(g_game.menu_cursor);
    } else {
        /* Clamp to what the player can SEE, not to the whole map.  The
         * camera only ever follows the agent, so a map-wide clamp let the
         * crosshair walk off the 12x10 viewport entirely - the renderer just
         * stopped drawing it - and you could then FIRE an order at a tile you
         * could not see. */
        int sx = (int)g_game.sel_tx + in->dx;
        int sy = (int)g_game.sel_ty + in->dy;
        int lo_x = (int)g_game.cam_tx, lo_y = (int)g_game.cam_ty;
        int hi_x = lo_x + VIEW_TILES_W - 1, hi_y = lo_y + VIEW_TILES_H - 1;
        if (g_game.map_w && hi_x > (int)g_game.map_w - 1) hi_x = g_game.map_w - 1;
        if (g_game.map_h && hi_y > (int)g_game.map_h - 1) hi_y = g_game.map_h - 1;
        sx = BW_CLAMP(sx, lo_x, hi_x < lo_x ? lo_x : hi_x);
        sy = BW_CLAMP(sy, lo_y, hi_y < lo_y ? lo_y : hi_y);
        g_game.sel_tx = (u8)sx;
        g_game.sel_ty = (u8)sy;
        if (in->confirm) {
            command_issue(command_quick(sx, sy), sx, sy);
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
        int x = MENU_X + col * MENU_COL;                 /* inside the menu bezel */
        int y = MENU_Y + row * MENU_ROW;                  /* 8 rows now: tighter pitch  */
        u8 colour;
        const char *label;
        if (i < MENU_VERBS) {
            u8 cmd = k_menu[i];
            label = command_name(cmd);
            colour = (u8)(!command_available(cmd) ? 4 : 15);
        } else if (i == MI_RUSH) {
            label = (g_game.flags & GF_RUSH) ? ">> X1" : ">> X4";
            colour = (g_game.flags & GF_RUSH) ? 8 : 5;
        } else {
            label = k_menu_wire[i - MENU_VERBS];
            /* Live state so the console reads at a glance: rolling tape and
             * a dark rig are the two things you must never mistake. */
            colour = (u8)(wire_channel_count() == 0 ? 4 :
                          (i == MI_REC && wire_recording()) ? 12 :
                          (i == MI_DARK && wire_channel(wire_monitored()) != NULL
                           && !wire_channel(wire_monitored())->powered) ? 12 : 10);
        }
        if (i == g_game.menu_cursor && s_focus == FOCUS_MENU) {
            colour = 8;
            render_rect(x - 2, y, 2, 7, 8);
        }
        /* Baked: sixteen actions that change only when their availability or
         * the cursor changes, and were being re-laid glyph by glyph on every
         * one of the twenty-five ticks a second.  The menu alone was the
         * single largest block of repeated text on the screen.  Slot width is
         * the column pitch less the gutter, so a shorter verb erases a longer
         * one that previously sat here (INTERR -> BUG).  The backing colour is
         * 0 because that is what draw_bezel leaves in a panel's feed area -
         * filling it with the console body's 2 both painted grey plates behind
         * the menu and made every unavailable verb, drawn in 2, invisible. */
        render_text_baked(x, y, 56, 0, label, colour);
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
    van_render_menu();
    if (!vanheat_blackout() && !vanheat_made() && !(g_game.flags & GF_ACTION_MODE)) {
        u8 verb = (s_focus == FOCUS_MENU) ? CMD_NONE :
                  command_quick(g_game.sel_tx, g_game.sel_ty);
        render_text(260, 169, verb ? command_name(verb) : "SELECT", 8);
    }

    /* Wire ticker: radio traffic types itself out along the viewport foot. */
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
        int y = VIEW_Y + 25;
        u8 i;
        render_rect(4, VIEW_Y + 3, 184, 152, 1);
        render_rect(4, VIEW_Y + 4, 184, 17, 3);
        render_rect(4, VIEW_Y + 108, 184, 46, 2);
        render_rect(4, VIEW_Y + 3, 184, 1, 8);
        render_rect(4, VIEW_Y + 154, 184, 1, 8);
        render_text(12, VIEW_Y + 9, "ON HOLD", 10);
        render_text(84, VIEW_Y + 9, "F1 TO RESUME", 15);
        for (i = 0; i < g_game.hdr.objective_count; ++i) {
            const Objective *o = &g_game.objectives[i];
            if (o->flags & OF_HIDDEN) continue;
            render_text(8, y, o->state == 1 ? "+" : o->state == 2 ? "X" : "-",
                        (u8)(o->state == 2 ? 12 : 8));
            render_text(24, y, g_game.caption[i][0] ? g_game.caption[i] : "OBJECTIVE",
                        (u8)(o->state == 1 ? 8 : o->state == 2 ? 12 : 10));
            if (!(o->flags & OF_REQUIRED)) render_text(160, y, "OPT", 7);
            y += 10;
        }
        render_rect(8, VIEW_Y + 106, 176, 1, 3);
        render_text(8, VIEW_Y + 112, "TAB ORDERS  F2 X4 WAIT", 7);
        render_text(8, VIEW_Y + 122, "1-4 WIRE    SPACE TAPE", 7);
        render_text(8, VIEW_Y + 132, "M   MARK    D GO DARK", 7);
        render_text(8, VIEW_Y + 142, "CLICK RADAR FOR ROUTE", 5);
    }
}

/* ------------------------------------------------------------------------- *
 * Event log (MON 4).
 * ------------------------------------------------------------------------- */

/* Push exactly one row (already short enough) onto the bottom of the ring. */
static void log_push_row(const char *row)
{
    u8 i;
    for (i = 0; i + 1 < MAX_LOG_LINES; ++i) {
        str_copy_clip(s_log[i], s_log[i + 1], LOG_LINE_CHARS);
    }
    str_copy_clip(s_log[MAX_LOG_LINES - 1], row, LOG_LINE_CHARS);
}

void van_log(const char *line)
{
    const char *p = line;
    if (p == NULL) return;
    if (*p == 0) { log_push_row(""); return; }
    /* Word-wrap across as many rows as it takes: a clipped log line loses
     * exactly the half of the sentence that says WHY. */
    while (*p) {
        char row[LOG_LINE_CHARS + 1];
        u8 skip = 0, take = van_wrap_take(p, LOG_LINE_CHARS, &skip), i;
        if (take == 0) break;
        for (i = 0; i < take; ++i) row[i] = p[i];
        row[take] = 0;
        log_push_row(row);
        p += skip;
        while (*p == ' ') ++p;
    }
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

/* How many characters of 's' fit in 'width', broken on a space where one is
 * available (a word is never split unless it is longer than the strip).
 * Returns the take length; '*skip' is what to step over afterwards (the take
 * plus the space that was consumed as the break). */
u8 van_wrap_take(const char *s, u8 width, u8 *skip)
{
    u8 i = 0, last_space = 0;
    while (i < width && s[i]) {
        if (s[i] == ' ') last_space = i;
        ++i;
    }
    if (s[i] == 0) {                       /* the rest fits whole */
        if (skip) *skip = i;
        return i;
    }
    if (s[i] == ' ') {                    /* a word fits the column exactly */
        if (skip) *skip = (u8)(i + 1);
        return i;
    }
    if (last_space > 0) {                  /* break on the last word boundary */
        if (skip) *skip = (u8)(last_space + 1);
        return last_space;
    }
    if (skip) *skip = i;                   /* one long word: hard break */
    return i;
}

/* Load the next queued chunk into the ticker (typing restarts on it). */
static void tick_pop(void)
{
    u8 i;
    if (s_tickq_count == 0) return;
    for (i = 0; i < TICKER_CHARS && s_tickq[s_tickq_head][i]; ++i)
        s_tick_text[i] = s_tickq[s_tickq_head][i];
    s_tick_text[i] = 0;
    s_tick_len = i;
    s_tick_shown = 0;
    s_tick_vis[0] = 0;
    s_tick_phase = 0;
    s_tickq_head = (u8)((s_tickq_head + 1) % TICK_QUEUE);
    s_tickq_count--;
    /* Hold AFTER consuming this strip, so the count is what is still waiting
     * BEHIND it.  Tested before the decrement, it could never be zero (we
     * return early above when the queue is empty), so every strip took the
     * short continuation hold and TICKER_HOLD was dead code: a lone line got
     * 1.1 s to be read instead of 2. */
    s_tick_hold = (u8)(s_tickq_count > 0 ? TICKER_HOLD_CONT : TICKER_HOLD);
}

void van_radio(const char *line)
{
    const char *p = line;
    if (line == NULL) return;
    /* Split the whole transmission into strip-width chunks and queue them. */
    while (*p) {
        u8 skip = 0, take = van_wrap_take(p, TICKER_CHARS, &skip), i;
        u8 slot;
        if (take == 0) break;
        if (s_tickq_count >= TICK_QUEUE) {  /* full: drop the oldest pending */
            s_tickq_head = (u8)((s_tickq_head + 1) % TICK_QUEUE);
            s_tickq_count--;
        }
        slot = (u8)((s_tickq_head + s_tickq_count) % TICK_QUEUE);
        for (i = 0; i < take; ++i) s_tickq[slot][i] = p[i];
        s_tickq[slot][take] = 0;
        s_tickq_count++;
        p += skip;
        while (*p == ' ') ++p;
    }
    if (s_tick_len == 0) tick_pop();        /* wire idle: start speaking now */
}

void van_ticker_step(void)
{
    if (s_tick_len == 0) return;
    if (s_tick_shown < s_tick_len) {
        /* One new character per step (it used to be every OTHER step, which
         * at the real 25 Hz cadence spent nearly two seconds just typing),
         * with a soft key-blip every fourth glyph. */
        s_tick_phase++;
        s_tick_vis[s_tick_shown] = s_tick_text[s_tick_shown];
        s_tick_shown++;
        s_tick_vis[s_tick_shown] = 0;
        if ((s_tick_shown & 3) == 1) audio_sfx(SFX_UI_MOVE);
    } else if (s_tick_hold > 0) {
        s_tick_hold--;
        if (s_tick_hold == 0) {         /* this strip is read: next, or clear */
            s_tick_len = 0;
            s_tick_shown = 0;
            s_tick_vis[0] = 0;
            tick_pop();                 /* the rest of the sentence, if any  */
        }
    }
}

const char *van_ticker_line(void)
{
    return s_tick_vis;
}
