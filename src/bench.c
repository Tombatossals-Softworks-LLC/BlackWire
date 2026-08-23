/*
 * bench.c - The Wire Bench: post-mission tape work (PORTABLE).
 *
 * v1 of the signature minigame (Director's Cut doc 06).  Segments are the
 * night's captured-but-redacted wire lines.  Per segment: tune three filter
 * sliders until every waveform band settles (the target profile is derived
 * from the mission seed - fully deterministic, consumes no RNG), then the
 * redaction resolves into candidates and the player CERTIFIES one - or backs
 * away and leaves the word redacted.
 *
 * Consequences are the point: a correct certification firms the evidence's
 * reliability; a WRONG one looks identical here and is caught by the defense
 * at the debrief (chain voided, legal heat spikes); a skip costs reliability.
 * The bench itself never tells you which you did.  Testimony is like that.
 *
 * No world simulation runs in GS_BENCH; rendering uses only public renderer
 * primitives, so this file stays off the hardware per the portability rule.
 */
#include "bench.h"
#include "wire.h"
#include "evidence.h"
#include "audio.h"
#include "difficulty.h"
#include "renderer.h"

/* --- Session state ---------------------------------------------------------- */

static u8 s_seg_line[BENCH_MAX_SEGMENTS];  /* wire line index per segment      */
static u8 s_seg_count;
static u8 s_cur;                           /* current segment                  */
static u8 s_phase;                         /* BP_TUNE / BP_RESOLVED            */
static u8 s_done;

static u8 s_slider[BENCH_SLIDERS];
static u8 s_target[BENCH_SLIDERS];
static u8 s_slider_sel;                    /* which slider the cursor is on    */

static char s_truth[WIRE_ALT_MAX + 1];     /* the real redacted word           */
static u8 s_cand_count;
static u8 s_truth_at;                      /* truth's position among candidates*/
static u8 s_cand_sel;

static u8 s_move_cool;                     /* input repeat gate (ticks)        */
static u16 s_anim;                         /* render-only spinner phase        */

/* --- Helpers ----------------------------------------------------------------- */

static WireLine *cur_line(void)
{
    if (s_cur >= s_seg_count) {
        return NULL;
    }
    return wire_line(s_seg_line[s_cur]);
}

/* Find the first ~span~ in a line's text; returns TRUE and the char range
 * (a = first '~', b = second '~') when present. */
static int find_span(const char *text, int *a, int *b)
{
    int i, first = -1;
    for (i = 0; text[i] != 0; ++i) {
        if (text[i] == '~') {
            if (first < 0) {
                first = i;
            } else {
                *a = first;
                *b = i;
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* Copy the span's content (between the markers) into out (cap + NUL). */
static void span_word(const char *text, char *out, int cap)
{
    int a, b, n = 0;
    if (find_span(text, &a, &b)) {
        int i;
        for (i = a + 1; i < b && n < cap; ++i) {
            out[n++] = text[i];
        }
    }
    out[n] = 0;
}

/* Replace the ~span~ (markers included) with 'word' in the line's text. */
static void splice_word(WireLine *ln, const char *word)
{
    char buf[WIRE_TEXT_MAX + 1];
    int a, b, n = 0, i;
    if (!find_span(ln->text, &a, &b)) {
        return;
    }
    for (i = 0; i < a && n < WIRE_TEXT_MAX; ++i) {
        buf[n++] = ln->text[i];
    }
    for (i = 0; word[i] != 0 && n < WIRE_TEXT_MAX; ++i) {
        buf[n++] = word[i];
    }
    for (i = b + 1; ln->text[i] != 0 && n < WIRE_TEXT_MAX; ++i) {
        buf[n++] = ln->text[i];
    }
    buf[n] = 0;
    for (i = 0; i <= n; ++i) {
        ln->text[i] = buf[i];
    }
}

/* Deterministic per-segment filter profile from the mission seed. */
static void derive_targets(u8 line_idx)
{
    u8 k;
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        s_target[k] = (u8)((g_game.hdr.rng_seed >> (k * 3 + line_idx)) & 7u);
        /* Start each slider off-target so nothing resolves for free. */
        s_slider[k] = (u8)((s_target[k] + 4u) & 7u);
    }
}

static int sliders_settled(void)
{
    u8 k;
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        if (s_slider[k] != s_target[k]) {
            return FALSE;
        }
    }
    return TRUE;
}

static void enter_segment(void)
{
    WireLine *ln = cur_line();
    s_phase = BP_TUNE;
    s_slider_sel = 0;
    s_cand_sel = 0;
    s_cand_count = 0;
    if (ln != NULL) {
        derive_targets(s_seg_line[s_cur]);
        span_word(ln->text, s_truth, WIRE_ALT_MAX);
    }
}

static void resolve_candidates(void)
{
    WireLine *ln = cur_line();
    if (ln == NULL) {
        return;
    }
    /* PATROL cannot fabricate: the Bench offers only the true word. */
    s_cand_count = (u8)(difficulty_bench_decoys() ? (1 + ln->n_alts) : 1);
    s_truth_at = (u8)((g_game.hdr.rng_seed + s_seg_line[s_cur]) % s_cand_count);
    s_cand_sel = 0;
    s_phase = BP_RESOLVED;
    audio_sfx(SFX_EVIDENCE_FOUND);
}

/* After the last segment: the night's certifications become consequences.
 * False certifications are caught by the defense at the debrief - the chain
 * on that evidence is voided and legal heat spikes.  Silent here; the board
 * delivers the news.  Testimony is like that. */
static void finalize(void)
{
    u8 i;
    for (i = 0; i < wire_line_count(); ++i) {
        WireLine *ln = wire_line(i);
        if (ln->flags & WLF_CERT_FALSE) {
            Evidence *ev = evidence_get(ln->elem);
            if (ev != NULL) {
                ev->tags |= ETAG_FALSE;
                ev->chain_valid = 0;
            }
            g_game.legal_heat =
                (u8)BW_MIN(255, (int)g_game.legal_heat + BENCH_FALSE_HEAT);
        }
    }
    s_done = 1;
}

static void advance_segment(void)
{
    s_cur++;
    if (s_cur >= s_seg_count) {
        finalize();
    } else {
        enter_segment();
    }
}

/* Certify the selected candidate: patch it into the transcript, firm the
 * evidence, and remember (privately) whether it was the truth. */
static void certify(void)
{
    WireLine *ln = cur_line();
    const char *word;
    u8 alt_i;
    if (ln == NULL) {
        return;
    }
    if (s_cand_sel == s_truth_at) {
        word = s_truth;
        ln->flags |= WLF_CERT_TRUE;
    } else {
        alt_i = (u8)(s_cand_sel > s_truth_at ? s_cand_sel - 1 : s_cand_sel);
        word = ln->alt[alt_i];
        ln->flags |= WLF_CERT_FALSE;
    }
    splice_word(ln, word);
    ln->quality = 255;                    /* the certified word displays clear */
    {
        Evidence *ev = evidence_get(ln->elem);
        if (ev != NULL) {
            ev->reliability =
                (u8)BW_MIN(255, (int)ev->reliability + BENCH_CERT_BONUS);
        }
    }
    audio_sfx(SFX_UI_SELECT);             /* right or wrong: the same sound */
    advance_segment();
}

/* Leave the word redacted: always legal, always weaker. */
static void skip_segment(void)
{
    WireLine *ln = cur_line();
    if (ln != NULL) {
        Evidence *ev = evidence_get(ln->elem);
        if (ev != NULL) {
            ev->reliability = (u8)BW_MAX(10,
                (int)ev->reliability - BENCH_SKIP_PENALTY);
        }
    }
    audio_sfx(SFX_UI_BACK);
    advance_segment();
}

/* --- Session ------------------------------------------------------------------ */

int bench_begin(void)
{
    u8 i;
    s_seg_count = 0;
    s_cur = 0;
    s_done = 0;
    s_move_cool = 0;
    for (i = 0; i < wire_line_count() && s_seg_count < BENCH_MAX_SEGMENTS; ++i) {
        WireLine *ln = wire_line(i);
        int a, b;
        if (ln->captured && ln->quality < WIRE_Q_CLEAR &&
            find_span(ln->text, &a, &b)) {
            s_seg_line[s_seg_count++] = i;
        }
    }
    if (s_seg_count == 0) {
        s_done = 1;
        return 0;
    }
    audio_sfx(SFX_MURMUR);           /* the Bench opens on the tape's murmur bed */
    enter_segment();
    return (int)s_seg_count;
}

void bench_update(const InputIntent *in)
{
    if (in == NULL || s_done) {
        return;
    }
    if (s_move_cool > 0) {
        s_move_cool--;
    }

    if (s_phase == BP_TUNE) {
        if (in->dy != 0 && s_move_cool == 0) {
            int sel = (int)s_slider_sel + (in->dy > 0 ? 1 : -1);
            s_slider_sel = (u8)BW_CLAMP(sel, 0, BENCH_SLIDERS - 1);
            s_move_cool = 4;
            audio_sfx(SFX_UI_MOVE);
        }
        if (in->dx != 0 && s_move_cool == 0) {
            int v = (int)s_slider[s_slider_sel] + (in->dx > 0 ? 1 : -1);
            s_slider[s_slider_sel] = (u8)BW_CLAMP(v, 0, BENCH_SLIDER_MAX);
            s_move_cool = 4;
            audio_sfx(SFX_TAPE_REWIND);
            if (sliders_settled()) {
                resolve_candidates();
            }
        }
        if (in->cancel) {
            skip_segment();
        }
    } else if (s_phase == BP_RESOLVED) {
        if (in->dx != 0 && s_move_cool == 0 && s_cand_count > 0) {
            int sel = (int)s_cand_sel + (in->dx > 0 ? 1 : -1);
            s_cand_sel = (u8)BW_CLAMP(sel, 0, s_cand_count - 1);
            s_move_cool = 4;
            audio_sfx(SFX_UI_MOVE);
        }
        if (in->confirm) {
            certify();
        } else if (in->cancel) {
            skip_segment();
        }
    }
}

int bench_done(void)
{
    return s_done;
}

/* --- Introspection -------------------------------------------------------------- */

u8 bench_segment_count(void)  { return s_seg_count; }
u8 bench_current(void)        { return s_cur; }
u8 bench_phase(void)          { return s_phase; }
u8 bench_candidate_count(void){ return s_cand_count; }
u8 bench_truth_index(void)    { return s_truth_at; }

const char *bench_candidate(u8 idx)
{
    WireLine *ln = cur_line();
    u8 alt_i;
    if (ln == NULL || idx >= s_cand_count) {
        return "";
    }
    if (idx == s_truth_at) {
        return s_truth;
    }
    alt_i = (u8)(idx > s_truth_at ? idx - 1 : idx);
    return ln->alt[alt_i];
}

void bench_debug_targets(u8 out[BENCH_SLIDERS])
{
    u8 k;
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        out[k] = s_target[k];
    }
}

void bench_set_sliders(u8 a, u8 b, u8 c)
{
    s_slider[0] = a;
    s_slider[1] = b;
    s_slider[2] = c;
    if (s_phase == BP_TUNE && sliders_settled()) {
        resolve_candidates();
    }
}

/* --- Render ---------------------------------------------------------------------- */

/* Which slider band a waveform column answers to (32 columns, 3 bands). */
static u8 col_band(int c)
{
    if (c < 11) return 0;
    if (c < 22) return 1;
    return 2;
}

static const char *k_band_names[BENCH_SLIDERS] = { "LOW CUT", "BAND", "HI CUT" };

void bench_render(void)
{
    WireLine *ln = cur_line();
    char buf[8];
    int c, k;

    s_anim++;

    render_rect(0, 0, SCREEN_W, SCREEN_H, 1);
    render_rect(0, 0, SCREEN_W, 14, 9);
    render_rect(0, 12, SCREEN_W, 1, 10);            /* lit plate edge     */
    render_rect(0, 13, SCREEN_W, 1, 0);
    render_text(6, 3, "THE WIRE BENCH", 0);
    render_text(180, 3, "MERIDIAN 5-40", 0);

    /* The tape path, strung reel to reel over the machine's head. */
    render_rect(52, 20, 216, 1, 5);
    render_rect(52, 21, 216, 1, 13);

    /* Reels: wound tape packs on lit hubs, phase-locked spinners. */
    {
        static const char spin[4] = { '|', '/', '-', '\\' };
        char sp[2];
        int rx;
        sp[0] = spin[(s_anim >> 3) & 3];
        sp[1] = 0;
        for (rx = 22; rx <= 268; rx += 246) {
            render_rect(rx, 22, 30, 30, 3);         /* housing            */
            render_rect(rx, 22, 30, 1, 5);          /* lit top bevel      */
            render_rect(rx, 51, 30, 1, 0);          /* shadowed base      */
            render_rect(rx + 2, 24, 26, 26, 0);     /* the well           */
            render_rect(rx + 5, 27, 20, 20, 13);    /* wound tape pack    */
            render_rect(rx + 5, 27, 20, 1, 9);      /* tape catches light */
            render_rect(rx + 11, 33, 8, 8, 5);      /* hub                */
            render_text(rx + 11, 33, sp, 1);        /* the spinner        */
        }
    }
    render_text(76, 26, "SEGMENT", 7);
    buf[0] = (char)('1' + s_cur);
    buf[1] = '/';
    buf[2] = (char)('0' + s_seg_count);
    buf[3] = 0;
    render_text(140, 26, buf, 15);
    if (ln != NULL) {
        Evidence *ev = evidence_get(ln->elem);
        render_text(76, 38, "EXHIBIT", 7);
        render_text(140, 38, ev != NULL ? evidence_type_name(ev->type) : "-", 10);
    }

    /* Waveform band in a recessed scope window: dark bevel on the lit side,
     * light on the shadow side (a cut, not a plate), faint phosphor scanlines,
     * and corner screws.  It settles green as each slider finds its mark. */
    render_rect(26, 58, 268, 1, 0);
    render_rect(26, 58, 1, 48, 0);
    render_rect(26, 105, 268, 1, 3);
    render_rect(293, 58, 1, 48, 3);
    render_rect(28, 60, 264, 44, 0);
    for (c = 62; c < 104; c += 8)
        render_rect(28, c, 264, 1, 2);              /* phosphor scanlines */
    render_rect(28, 81, 264, 1, 2);
    render_rect(27, 59, 1, 1, 5); render_rect(292, 59, 1, 1, 5);
    render_rect(27, 104, 1, 1, 5); render_rect(292, 104, 1, 1, 5);
    for (c = 0; c < 32; ++c) {
        u8 band = col_band(c);
        int mis = (int)s_slider[band] - (int)s_target[band];
        int amp, jig;
        u8 col;
        if (mis < 0) mis = -mis;
        jig = (int)((((u16)c * 13u + (s_anim >> 1) * 7u) >> 2) % 5u);
        amp = 4 + ((c * 37) % 7) + mis * 3 + ((mis > 0) ? jig : 0);
        if (amp > 20) amp = 20;
        col = (u8)(mis == 0 ? 8 : 10);
        render_rect(30 + c * 8, 82 - amp, 4, amp * 2, col);
    }

    /* Filter sliders: recessed channels with detent ticks; the knob carries
     * a red index line, and the live one lights up. */
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        int y = 116 + k * 14, t;
        u8 hot = (u8)(s_phase == BP_TUNE && k == (int)s_slider_sel);
        render_text(28, y, k_band_names[k], (u8)(hot ? 15 : 7));
        render_rect(96, y + 1, 130, 5, 0);          /* the channel        */
        render_rect(96, y + 3, 130, 1, 3);          /* groove             */
        render_rect(96, y + 6, 130, 1, 2);          /* lit channel lip    */
        for (t = 0; t < 8; ++t)
            render_rect(96 + t * 18 + 3, y + 8, 1, 2, 2);   /* detents    */
        {
            int kx = 96 + (int)s_slider[k] * 18;
            render_rect(kx, y - 1, 8, 9, (u8)(hot ? 5 : 4));
            render_rect(kx, y - 1, 8, 1, (u8)(hot ? 15 : 5));
            render_rect(kx, y + 7, 8, 1, 0);
            render_rect(kx + 3, y, 1, 7, (u8)(hot ? 12 : 13));  /* index  */
        }
    }

    /* Transcript in its own recessed playback window. */
    render_rect(19, 163, 282, 1, 0);
    render_rect(19, 163, 1, 32, 0);
    render_rect(19, 194, 282, 1, 3);
    render_rect(300, 163, 1, 32, 3);
    render_rect(20, 164, 280, 30, 0);
    render_rect(20, 164, 280, 1, 3);
    if (ln != NULL) {
        char disp[WIRE_TEXT_MAX + 1];
        int n = wire_line_display(ln, disp, WIRE_TEXT_MAX);
        int off = 0, row = 0;
        while (row < 2 && off < n) {
            char seg[36];
            int m = 0;
            while (m < 34 && disp[off + m] != 0) {
                seg[m] = disp[off + m];
                m++;
            }
            seg[m] = 0;
            render_text(26, 170 + row * 10, seg, 10);
            off += m;
            row++;
        }
    }

    /* Candidates / footer. */
    if (s_phase == BP_RESOLVED) {
        int x = 26;
        u8 i;
        render_text(26, 202, "CERTIFY:", 9);
        x = 96;
        for (i = 0; i < s_cand_count; ++i) {
            const char *w = bench_candidate(i);
            int wl = 0;
            while (w[wl] != 0) wl++;
            if (i == s_cand_sel) {
                render_rect(x - 3, 200, wl * 8 + 6, 12, 3);
            }
            render_text(x, 202, w, (u8)(i == s_cand_sel ? 15 : 14));
            x += wl * 8 + 18;
        }
        render_text(26, 226, "FIRE CERTIFY - THIS IS TESTIMONY", 7);
        render_text(26, 236, "ESC  LEAVE IT REDACTED", 7);
    } else {
        render_text(26, 210, "WORK THE FILTERS UNTIL THE BAND", 7);
        render_text(26, 220, "SETTLES.  UP/DOWN PICK - L/R TUNE", 7);
        render_text(26, 236, "ESC  LEAVE IT REDACTED", 7);
    }
}
