/*
 * wire.c - The live wire: channel bank, tape economy, transcript capture.
 *
 * PORTABLE.  The second attention stream (Director's Cut doc 02): channels go
 * live when a bug is planted, exactly one channel is monitored at a time, and
 * speech becomes evidence only while the finite tape is rolling on it.  All
 * state is per-mission volatile; the data streams from the BWAD 'WIRE'
 * payload.  Deterministic: no RNG, pure clock-driven, so the headless sim and
 * the mission compiler can prove a wire script capturable.
 */
#include "wire.h"
#include "mission.h"
#include "evidence.h"
#include "actors.h"     /* the body wire rides an informant, relays off the rookie */
#include "ai_guard.h"   /* alarm_raise - a found bug turns the room */
#include "audio.h"

static WireChannel s_chan[MAX_WIRE_CHANNELS];
static u8  s_chan_count;
static WireLine s_line[MAX_WIRE_LINES];
static u8  s_line_count;
static u16 s_tape_total;      /* seconds on the reel at mission start        */
static u16 s_tape_ticks;      /* ticks remaining                             */
static u8  s_monitored;
static u8  s_recording;
static u8  s_warned_low;      /* one-shot "one minute" warning               */
static u8  s_warned_out;      /* one-shot "15 seconds" warning               */
static u8  s_sweep_room = ID_NONE;   /* the room a bug sweep is checking      */
static u16 s_sweep_ticks;            /* ticks left before the sweep resolves  */
static u16 s_sweep_grace;
static u8  s_sweep_seen;             /* bitmask: channels caught hot mid-sweep */

/* --- Small helpers --------------------------------------------------------- */

static u16 rd16(const u8 *p) { return (u16)(((u16)p[0] << 8) | p[1]); }

/* "TRAFFIC ON CH-n." style lines need a digit patched in. */
static void log_chan(const char *tmpl, u8 chan_idx)
{
    char buf[LOG_LINE_CHARS + 1];
    int i;
    for (i = 0; i < LOG_LINE_CHARS && tmpl[i]; ++i) {
        buf[i] = (char)(tmpl[i] == '\x01' ? ('1' + chan_idx) : tmpl[i]);
    }
    buf[i] = 0;
    bw_log(buf);
}

/* --- Lifecycle ------------------------------------------------------------- */

void wire_reset(void)
{
    u8 i;
    s_chan_count = 0;
    s_line_count = 0;
    s_tape_total = 0;
    s_tape_ticks = 0;
    s_monitored = 0;
    s_recording = 0;
    s_warned_low = s_warned_out = 0;
    s_sweep_room = ID_NONE;
    s_sweep_ticks = 0;
    s_sweep_seen = 0;
    for (i = 0; i < MAX_WIRE_CHANNELS; ++i) {
        s_chan[i].state = WS_DEAD;
        s_chan[i].powered = 1;
        s_chan[i].burned = 0;
        s_chan[i].name[0] = 0;
    }
}

int wire_load(const u8 *p, u32 len)
{
    u32 off;
    u8 i, nch, nln;

    wire_reset();
    if (p == NULL || len < 4) {
        return FALSE;
    }
    nch = p[0];
    nln = p[1];
    s_tape_total = rd16(p + 2);
    if (nch > MAX_WIRE_CHANNELS) nch = MAX_WIRE_CHANNELS;
    if (nln > MAX_WIRE_LINES)    nln = MAX_WIRE_LINES;

    off = 4;
    for (i = 0; i < nch; ++i) {
        WireChannel *ch = &s_chan[i];
        u8 j;
        if (off + 16 > len) return FALSE;
        ch->id    = p[off + 0];
        ch->kind  = p[off + 1];
        ch->state = p[off + 3];
        ch->chain = 1;
        ch->signal = 0;
        ch->powered = 1;
        ch->burned = 0;
        /* The anchor byte is a room id for a bug/tap, an actor id for a body
         * wire - the compiler writes whichever the kind needs. */
        if (ch->kind == WK_BODY) {
            ch->actor = p[off + 2];
            ch->room  = ID_NONE;
        } else {
            ch->room  = p[off + 2];
            ch->actor = ID_NONE;
        }
        for (j = 0; j < WIRE_NAME_MAX; ++j) {
            ch->name[j] = (char)p[off + 4 + j];
        }
        ch->name[WIRE_NAME_MAX] = 0;
        off += 16;
    }
    s_chan_count = nch;

    for (i = 0; i < nln; ++i) {
        WireLine *ln = &s_line[i];
        u8 stored, tlen, j;
        if (off + 9 > len) return FALSE;
        ln->t_start = rd16(p + off + 0);
        ln->t_end   = rd16(p + off + 2);
        ln->chan    = p[off + 4];
        ln->quality = p[off + 5];
        ln->elem    = p[off + 6];
        ln->flags   = p[off + 7];
        stored      = p[off + 8];
        off += 9;
        if (off + stored > len) return FALSE;
        tlen = (u8)(stored > WIRE_TEXT_MAX ? WIRE_TEXT_MAX : stored);
        for (j = 0; j < tlen; ++j) {
            ln->text[j] = (char)p[off + j];
        }
        ln->text[tlen] = 0;
        off += stored;
        /* Authored decoy candidates for the Bench (n_alts, {len, chars}*). */
        if (off >= len) return FALSE;
        ln->n_alts = p[off++];
        if (ln->n_alts > WIRE_MAX_ALTS) return FALSE;
        for (j = 0; j < ln->n_alts; ++j) {
            u8 alen, k;
            if (off >= len) return FALSE;
            alen = p[off++];
            if (off + alen > len) return FALSE;
            for (k = 0; k < alen && k < WIRE_ALT_MAX; ++k) {
                ln->alt[j][k] = (char)p[off + k];
            }
            ln->alt[j][k < WIRE_ALT_MAX ? k : WIRE_ALT_MAX] = 0;
            off += alen;
        }
        if (ln->chan >= nch || ln->t_end <= ln->t_start) return FALSE;
        ln->captured = ln->expired = ln->noted = 0;
        ln->rec_ticks = 0;
    }
    s_line_count = nln;
    return TRUE;
}

void wire_scale_tape(u16 pct)
{
    s_tape_total = (u16)(((u32)s_tape_total * pct) / 100u);
    s_tape_ticks = (u16)(((u32)s_tape_ticks * pct) / 100u);
}

void wire_start(void)
{
    u8 i;
    s_tape_ticks = (u16)(s_tape_total * TICKS_PER_SEC);
    s_recording = 0;
    s_monitored = 0;
    s_warned_low = s_warned_out = 0;
    s_sweep_room = ID_NONE;
    s_sweep_ticks = 0;
    s_sweep_seen = 0;
    for (i = 0; i < s_chan_count; ++i) {
        s_chan[i].powered = 1;
        s_chan[i].burned = 0;
    }
    for (i = 0; i < s_line_count; ++i) {
        s_line[i].captured = s_line[i].expired = s_line[i].noted = 0;
        s_line[i].rec_ticks = 0;
        s_line[i].flags &= (u8)~(WLF_MARKED | WLF_CERT_TRUE | WLF_CERT_FALSE);
    }
}

/* --- Capture / miss -------------------------------------------------------- */

static void wire_capture(WireLine *ln)
{
    Evidence *ev = evidence_get(ln->elem);
    WireChannel *ch = &s_chan[ln->chan];

    /* A body wire captured on a weak relay comes in damaged: knock a clear line
     * below the redaction floor so it lands on the Bench as a beat to recover. */
    if (ch->kind == WK_BODY && ch->signal < SIGNAL_CLEAR &&
        ln->quality >= WIRE_Q_CLEAR) {
        ln->quality = (u8)(WIRE_Q_CLEAR - 20);
    }
    ln->captured = 1;
    if (ev != NULL) {
        ev->tags &= (u16)~ETAG_LOCKED;
        ev->source_room = ch->room;
        evidence_take(ev, ID_NONE, ch->chain);
        if (ln->flags & WLF_MARKED) {
            /* A marked moment goes to the case board annotated: firmer. */
            ev->reliability = (u8)BW_MIN(255, (int)ev->reliability + 20);
        }
    }
    audio_sfx(SFX_EVIDENCE_FOUND);
    bw_radio("ON TAPE. THAT'S THE CASE TALKING.");
    objective_complete(OBJ_RECORD, ln->elem);
}

static void wire_miss(WireLine *ln, int was_live)
{
    if (!was_live) {
        bw_radio("THE MEET HAPPENED. WE WERE NOT ON THE WIRE.");
    } else if (ln->rec_ticks > 0) {
        bw_radio("FRAGMENT ONLY. NOT USABLE IN COURT.");
    } else {
        bw_radio("MISSED IT. NOTHING ON TAPE.");
    }
    objective_fail(OBJ_RECORD, ln->elem);
}

/* --- Body wire: the relay -------------------------------------------------- */

/* Relay signal (0..255) from an informant at (ax,ay) to the rookie at (rx,ry):
 * full within RELAY_NEAR, falling linearly to nothing at RELAY_FAR, gone past. */
static u8 relay_signal(int ax, int ay, int rx, int ry)
{
    int d = (ax < rx ? rx - ax : ax - rx) + (ay < ry ? ry - ay : ay - ry);
    if (d <= RELAY_NEAR) return 255;
    if (d >= RELAY_FAR)  return 0;
    return (u8)(255u - (u32)(d - RELAY_NEAR) * 255u / (RELAY_FAR - RELAY_NEAR));
}

static Actor *actor_by_id(u8 id)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        if (g_game.actors[i].type != ACTOR_NONE && g_game.actors[i].id == id) {
            return &g_game.actors[i];
        }
    }
    return NULL;
}

/* A channel "carries" only when it is live, powered on, and not burned. */
static int chan_hot(const WireChannel *ch)
{
    return ch->state == WS_LIVE && ch->powered && !ch->burned;
}

/* The room a channel is checked in for a sweep: a body wire is wherever its
 * informant currently stands; a bug/tap sits in its anchor room. */
static u8 chan_room(const WireChannel *ch)
{
    if (ch->kind == WK_BODY) {
        Actor *inf = actor_by_id(ch->actor);
        return inf != NULL ? inf->room : ID_NONE;
    }
    return ch->room;
}

/* --- Bug sweep ------------------------------------------------------------- */
#define SWEEP_ALARM 80
#define SWEEP_HEAT  30

/* The sweep completes: any channel still carrying in the swept room is found and
 * burned - dead for the op, heat, and a trace they will remember.  A channel
 * taken dark (or a body wire whose informant left the room) survives. */
static void sweep_resolve(void)
{
    u8 i, found = 0;
    /* Any channel caught carrying at ANY point during the sweep is found - you
     * must stay dark the whole pass, not just duck out at the last second. */
    for (i = 0; i < s_chan_count; ++i) {
        if (s_sweep_seen & (u8)(1u << i)) {
            WireChannel *ch = &s_chan[i];
            ch->burned = 1;
            ch->state = WS_DEAD;
            ch->signal = 0;
            log_chan("CH-\x01 FOUND. BUG BURNED.", i);
            found++;
        }
    }
    if (found) {
        alarm_raise(SWEEP_ALARM);
        g_game.legal_heat =
            (u8)BW_MIN(METER_MAX, (int)g_game.legal_heat + SWEEP_HEAT);
        g_game.flags |= GF_TRACE_LEFT;
        bw_radio("THEY SWEPT IT. WE LOST THE ROOM.");
    } else {
        bw_radio("SWEEP CAME UP CLEAN. GOOD CALL.");
    }
    s_sweep_room = ID_NONE;
    s_sweep_ticks = 0;
    s_sweep_seen = 0;
}

/* Recompute every body-wire channel's signal + live state from the geometry: a
 * wire that walks out of relay range goes to dead air (a capture risk), one
 * that comes back carries again.  The player keeps the informant close. */
static void wire_update_body(void)
{
    Actor *rk = actor_rookie();
    u8 i;
    if (rk == NULL) {
        return;
    }
    for (i = 0; i < s_chan_count; ++i) {
        WireChannel *ch = &s_chan[i];
        Actor *inf;
        u8 was_live;
        if (ch->kind != WK_BODY) {
            continue;
        }
        was_live = (u8)(ch->state == WS_LIVE);
        if (ch->burned || !ch->powered) {
            ch->signal = 0;               /* burned for good, or taken dark */
            ch->state = WS_DEAD;
            continue;                      /* no relay chatter for a toggle */
        }
        inf = actor_by_id(ch->actor);
        ch->signal = (inf == NULL || inf->state == ST_DEAD) ? 0
                     : relay_signal(inf->tx, inf->ty, rk->tx, rk->ty);
        ch->state = (u8)(ch->signal > 0 ? WS_LIVE : WS_DEAD);
        if (was_live && ch->state == WS_DEAD) {
            log_chan("CH-\x01 LOST: RELAY GONE.", i);
        } else if (!was_live && ch->state == WS_LIVE) {
            log_chan("CH-\x01 BACK: RELAY OK.", i);
        }
    }
}

/* --- Simulation ------------------------------------------------------------ */

void wire_step(void)
{
    u16 now;
    u8 i;
    int rolling = s_recording && s_tape_ticks > 0;

    if (s_chan_count == 0) {
        return;
    }
    wire_update_body();               /* body wires live or die by the relay */
    if (s_sweep_ticks > 0) {          /* a bug sweep is counting down */
        u8 c;
        if (s_sweep_grace) s_sweep_grace--;
        else for (c = 0; c < s_chan_count; ++c) {
            if (chan_room(&s_chan[c]) == s_sweep_room && chan_hot(&s_chan[c])) {
                s_sweep_seen |= (u8)(1u << c);   /* caught carrying this tick */
            }
        }
        s_sweep_ticks--;
        if (s_sweep_ticks == 0) {
            sweep_resolve();
        }
    }
    now = (u16)(g_game.mission_clock / TICKS_PER_SEC);

    /* Tape burns while REC is on - dead air included.  That is the economy. */
    if (s_recording) {
        if (s_tape_ticks > 0) {
            s_tape_ticks--;
            if (s_tape_ticks == 0) {
                s_recording = 0;
                audio_sfx(SFX_TAPE_REWIND);
                bw_radio("END OF REEL. TAPE OUT.");
            } else if (!s_warned_low &&
                       s_tape_ticks == (u16)(60 * TICKS_PER_SEC)) {
                s_warned_low = 1;
                bw_radio("TAPE LOW. ONE MINUTE LEFT.");
            } else if (!s_warned_out &&
                       s_tape_ticks == (u16)(15 * TICKS_PER_SEC)) {
                s_warned_out = 1;
                bw_radio("TAPE. FIFTEEN SECONDS.");
            }
        } else {
            s_recording = 0;
        }
    }

    for (i = 0; i < s_line_count; ++i) {
        WireLine *ln = &s_line[i];
        WireChannel *ch = &s_chan[ln->chan];
        int live = chan_hot(ch);       /* live, powered on, not swept */
        int on_air = live && now >= ln->t_start && now < ln->t_end;

        if (on_air) {
            if (!ln->noted) {
                audio_sfx(SFX_CARRIER);
                if (ln->chan == s_monitored) ln->noted = 1;
            }
            if (ln->chan == s_monitored) {
                if (rolling) {
                    ln->rec_ticks++;
                    if (!ln->captured && ln->elem != ID_NONE) {
                        if (ln->rec_ticks >= wire_goal(ln)) {
                            wire_capture(ln);
                        }
                    }
                }
            } else if (!ln->noted) {
                /* One pair of ears: traffic elsewhere is only a hint. */
                ln->noted = 1;
                log_chan("TRAFFIC ON CH-\x01.", ln->chan);
            }
        }

        if (!ln->expired && now >= ln->t_end) {
            ln->expired = 1;
            if (ln->elem != ID_NONE && !ln->captured) {
                wire_miss(ln, live);
            }
        }
    }
}

static WireChannel *free_bug(u8 room)
{
    u8 i;
    for (i = 0; i < s_chan_count; ++i) {
        WireChannel *ch = &s_chan[i];
        if (ch->kind == WK_BUG && ch->room == room &&
            ch->state == WS_DEAD && !ch->burned) return ch;
    }
    return NULL;
}

int wire_can_plant(u8 room) { return free_bug(room) != NULL; }

int wire_channel_arm_room(u8 room, u8 chain)
{
    WireChannel *ch = free_bug(room);
    if (ch == NULL) return FALSE;
    ch->state = WS_LIVE;
    ch->chain = chain;
    log_chan("CH-\x01 LIVE.", (u8)(ch - s_chan));
    return TRUE;
}

/* --- Player controls -------------------------------------------------------- */

void wire_select_channel(u8 idx)
{
    if (idx >= s_chan_count || idx == s_monitored) {
        return;
    }
    s_monitored = idx;
    audio_sfx(SFX_RADIO_CLICK);
    log_chan("MONITORING CH-\x01.", idx);
}

void wire_toggle_rec(void)
{
    if (s_chan_count == 0) {
        return;                             /* no console fitted this op */
    }
    if (!s_recording && s_tape_ticks == 0) {
        bw_log("TAPE OUT. NOTHING LEFT.");
        return;
    }
    s_recording = (u8)!s_recording;
    audio_sfx(s_recording ? SFX_ROLL : SFX_STOP);
    bw_log(s_recording ? "REC ON. TAPE ROLLING." : "REC OFF.");
}

void wire_toggle_power(u8 idx)
{
    WireChannel *ch;
    if (idx >= s_chan_count) {
        return;
    }
    ch = &s_chan[idx];
    if (ch->burned) {
        bw_log("THAT CHANNEL'S BURNED. IT'S GONE.");
        return;
    }
    ch->powered = (u8)!ch->powered;
    audio_sfx(SFX_RADIO_CLICK);
    log_chan(ch->powered ? "CH-\x01 HOT." : "CH-\x01 DARK.", idx);
}

void wire_sweep_begin(u8 room, u16 secs)
{
    if (secs == 0) {
        return;
    }
    s_sweep_room = room;
    s_sweep_ticks = (u16)(secs * TICKS_PER_SEC);
    /* Let the operator react to a long pass. The announced duration
     * includes the approach. Short scripted pulses are immediate. */
    s_sweep_grace = (u16)(secs >= 8 ? 4 * TICKS_PER_SEC : 0);
    audio_sfx(SFX_SWEEP);
    s_sweep_seen = 0;
    bw_radio("SWEEP TEAM IN. GO DARK OR LOSE IT.");
}

int wire_sweep_active(void)
{
    return s_sweep_room != ID_NONE && s_sweep_ticks > 0;
}

u16 wire_sweep_secs(void)
{
    return (u16)((s_sweep_ticks + TICKS_PER_SEC - 1) / TICKS_PER_SEC);
}

void wire_mark(void)
{
    const WireLine *cur;
    u8 i;
    if (s_chan_count == 0) {
        return;
    }
    cur = wire_active_line();
    if (cur == NULL || !s_recording) {
        bw_log("NOTHING TO MARK.");
        return;
    }
    for (i = 0; i < s_line_count; ++i) {
        if (&s_line[i] == cur) {
            if (cur->flags & WLF_MARKED) return;
            if (cur->captured) {
                Evidence *ev = evidence_get(cur->elem);
                if (ev != NULL) ev->reliability =
                    (u8)BW_MIN(255, (int)ev->reliability + 20);
            }
            s_line[i].flags |= WLF_MARKED;
            audio_sfx(SFX_UI_SELECT);
            bw_log("PRIORITY MARK LOGGED.");
            return;
        }
    }
}

/* --- UI queries -------------------------------------------------------------- */

u8 wire_channel_count(void)  { return s_chan_count; }
u8 wire_monitored(void)      { return s_monitored; }
int wire_recording(void)     { return s_recording; }

u8 wire_body_signal(u8 idx)
{
    if (idx >= s_chan_count || s_chan[idx].kind != WK_BODY) {
        return 0;
    }
    return s_chan[idx].signal;
}
u16 wire_tape_total(void)    { return s_tape_total; }

u16 wire_tape_left(void)
{
    return (u16)((s_tape_ticks + TICKS_PER_SEC - 1) / TICKS_PER_SEC);
}

const WireChannel *wire_channel(u8 idx)
{
    if (idx >= s_chan_count) {
        return NULL;
    }
    return &s_chan[idx];
}

WireLine *wire_line(u8 idx)
{
    if (idx >= s_line_count) {
        return NULL;
    }
    return &s_line[idx];
}

u8 wire_line_count(void)
{
    return s_line_count;
}

const WireLine *wire_next_required(void)
{
    const WireLine *next = NULL;
    u8 i, j;
    for (i = 0; i < s_line_count; ++i) {
        const WireLine *ln = &s_line[i];
        if (ln->elem == ID_NONE || ln->expired || ln->captured ||
            (next && next->t_start <= ln->t_start)) continue;
        for (j = 0; j < g_game.hdr.objective_count; ++j) {
            const Objective *o = &g_game.objectives[j];
            if (o->type == OBJ_RECORD && o->param_a == ln->elem &&
                !o->state && (o->flags & OF_REQUIRED) && !(o->flags & OF_HIDDEN)) {
                next = ln;
                break;
            }
        }
    }
    return next;
}

u16 wire_goal(const WireLine *ln)
{
    return (u16)((ln->t_end - ln->t_start) * (TICKS_PER_SEC * 3 / 5));
}

u8 wire_swept(void)
{
    u8 i;
    if (wire_sweep_active()) {
        for (i = 0; i < s_chan_count; ++i)
            if (chan_room(&s_chan[i]) == s_sweep_room) return i;
    }
    return ID_NONE;
}

u8 wire_traffic(void)
{
    u16 now = (u16)(g_game.mission_clock / TICKS_PER_SEC);
    u8 i, mask = 0;
    for (i = 0; i < s_line_count; ++i) {
        WireLine *ln = &s_line[i];
        if (now >= ln->t_start && now < ln->t_end && chan_hot(&s_chan[ln->chan]))
            mask |= (u8)(1u << ln->chan);
    }
    return mask;
}

const WireLine *wire_active_line(void)
{
    u16 now = (u16)(g_game.mission_clock / TICKS_PER_SEC);
    u8 i;
    if (s_chan_count == 0 || !chan_hot(&s_chan[s_monitored])) {
        return NULL;      /* dead, dark, or burned: nothing on the air here */
    }
    for (i = 0; i < s_line_count; ++i) {
        WireLine *ln = &s_line[i];
        if (ln->chan == s_monitored && now >= ln->t_start && now < ln->t_end) {
            return ln;
        }
    }
    return NULL;
}

int wire_line_display(const WireLine *ln, char *out, int cap)
{
    int n = 0, i, redact = 0;
    u16 reveal;
    u32 air_ticks;

    if (ln == NULL || out == NULL || cap <= 0) {
        if (out != NULL && cap > 0) out[0] = 0;
        return 0;
    }
    /* Typewriter reveal: ~8 characters a second of air time. */
    air_ticks = (u32)g_game.mission_clock - (u32)ln->t_start * TICKS_PER_SEC;
    reveal = (u16)(air_ticks / 3u);

    for (i = 0; ln->text[i] != 0 && n < cap && n < (int)reveal; ++i) {
        char c = ln->text[i];
        if (c == '~') {
            redact = !redact;
            continue;
        }
        if (redact && ln->quality < WIRE_Q_CLEAR && c != ' ') {
            c = (char)0x7F;             /* block glyph: a redacted word */
        }
        out[n++] = c;
    }
    out[n] = 0;
    return n;
}
