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
#include "ui_van.h"

/* --- Session state ---------------------------------------------------------- */

static u8 s_seg_line[BENCH_MAX_SEGMENTS];  /* wire line index per segment      */
static u8 s_seg_count;
static u8 s_cur;                           /* current segment                  */
static u8 s_phase;                         /* BP_TUNE / BP_RESOLVED            */
static u8 s_done;

static u8 s_slider[BENCH_SLIDERS];
static u8 s_target[BENCH_SLIDERS];
static u8 s_slider_sel;                    /* which slider the cursor is on    */
static u8 s_quality;                       /* filters exactly on the mark      */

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
    /* Mix the line index INTO the seed instead of shifting by it.  The shift
     * count used to be (k*3 + line_idx) applied to a 16-bit seed, so every
     * wire line from index 16 on shifted the whole value away: all three
     * targets came out 0 and all three sliders 4 - the same degenerate
     * puzzle every time, on every mission, for the back half of any busy
     * night's transcript (and one MAX_WIRE_LINES bump from undefined). */
    u16 mix = (u16)(g_game.hdr.rng_seed ^ (u16)(line_idx * 0x9E37u));
    mix = (u16)(mix ^ (u16)(mix >> 7));
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        s_target[k] = (u8)((mix >> (k * 3)) & 7u);
        /* Start each slider off-target so nothing resolves for free. */
        s_slider[k] = (u8)((s_target[k] + 4u) & 7u);
    }
}

/* How many filters are EXACTLY on their mark (0..BENCH_SLIDERS).  This is the
 * "confidence tell" the design always called for: the band can be brought
 * close enough to resolve a redaction while still sitting slightly off, and
 * how cleanly it settled decides how much the Bench can tell you. */
static u8 settle_quality(void)
{
    u8 k, exact = 0;
    for (k = 0; k < BENCH_SLIDERS; ++k)
        if (s_slider[k] == s_target[k]) exact++;
    return exact;
}

/* The band resolves once every filter is within one detent of its mark, not
 * only on a perfect match - so tuning is a judgement ("is this clean enough
 * to certify?") instead of hunt-until-green. */
static int sliders_settled(void)
{
    u8 k;
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        int d = (int)s_slider[k] - (int)s_target[k];
        if (d < 0) d = -d;
        if (d > 1) {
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

/* The first operation teaches the Bench; it must not be able to fabricate.
 * Doc 06 specifies M01 as guided, with no false candidates. */
static int mission_is_first(void)
{
    const char *id = g_game.hdr.id;
    return id[0] == 'M' && id[1] == '0' && id[2] == '1';
}

static void resolve_candidates(void)
{
    WireLine *ln = cur_line();
    u8 alts;
    if (ln == NULL) {
        return;
    }
    s_quality = settle_quality();
    /* PATROL cannot fabricate, and neither can the teaching mission: the
     * Bench offers only the true word. */
    alts = (u8)((difficulty_bench_decoys() && !mission_is_first())
                ? ln->n_alts : 0);
    /* A cleanly settled band narrows the field: three filters exactly on the
     * mark drops every decoy, two drops all but one.  A sloppy settle leaves
     * the player guessing - which is now a consequence of their tuning
     * rather than a coin flip handed to them. */
    if (s_quality >= BENCH_SLIDERS)      alts = 0;
    else if (s_quality == BENCH_SLIDERS - 1 && alts > 1) alts = 1;
    s_cand_count = (u8)(1 + alts);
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
    s_anim++;                    /* the reel spinner runs on the logic clock */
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
        }
        /* Reading the band is the PLAYER's call, not something that fires the
         * instant the filters cross into tolerance.  It used to auto-resolve,
         * and since a filter moves one detent per input, the last one was
         * always exactly one off at that moment - settle_quality() could
         * never reach 3, so "SIGNAL CLEAN" was unreachable text and the best
         * possible outcome on the default difficulty was a coin flip.  Now
         * the band can be read as soon as it settles, and every further
         * detent of care buys a cleaner read. */
        if (in->confirm && sliders_settled()) {
            resolve_candidates();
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
        resolve_candidates();          /* test hook: read it immediately */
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

/* Die-cut aluminium spool. A small table replaces a per-frame circle
 * rasterizer. The three holes rotate together on the logic clock. */
static void bench_spool(int x, u8 phase)
{
    static const u8 radius[15] = {14,14,14,14,13,13,13,12,11,11,10,9,7,6,3};
    static const int dx[12] = {0,4,7,8,7,4,0,-4,-7,-8,-7,-4};
    int y, i;
    for (y = -14; y <= 14; ++y) {
        int w = radius[y < 0 ? -y : y];
        render_rect(x-w, 36+y, w*2+1, 1, (u8)(y < -10 ? 5 : y > 10 ? 3 : 4));
        if (w > 5) render_rect(x-w+1, 36+y, 1, 1, y < 4 ? 15 : 5);
    }
    for (i = 0; i < 3; ++i) {
        int ph = (phase + 4*i) % 12;
        int hx = x + dx[ph], hy = 36 - dx[(ph+3)%12];
        render_rect(hx-2, hy-3, 5, 7, 5);
        render_rect(hx-2, hy-3, 5, 6, 0);
        render_rect(hx-3, hy-2, 7, 4, 1);
    }
    render_rect(x-3, 33, 7, 7, 3);
    render_rect(x-2, 34, 5, 5, 15);
    render_rect(x-1, 35, 3, 3, 1);
}

void bench_render(void)
{
    WireLine *ln = cur_line();
    char buf[8];
    int c, k;
    static const CopperBand k_lab[5] = {
        { 0,1,0x112 }, { 18,1,0x123 }, { 56,1,0x012 },
        { 110,1,0x123 }, { 164,1,0x112 }
    };
    render_set_copper_bands(k_lab, 5);
    render_clear(1);
    render_rect(0, 0, SCREEN_W, 14, 2);
    render_rect(0, 13, SCREEN_W, 1, 10);
    render_rect(6, 2, 4, 9, 12);
    render_rect(11, 2, 2, 9, 11);
    render_text(20, 3, "THE WIRE BENCH", 15);
    render_text(206, 3, "MERIDIAN 540", 10);
    render_rect(36, 20, 248, 2, 9);
    render_rect(36, 51, 248, 1, 4);
    bench_spool(36, (u8)((s_anim >> 2) % 12));
    bench_spool(283, (u8)((s_anim >> 2) % 12));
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
        amp = 2 + ((c * 37) % 7) + mis * 2 + ((mis > 0) ? jig : 0);
        if (amp > 20) amp = 20;
        col = (u8)(mis == 0 ? 8 : 10);
        render_rect(30 + c * 8, 82 - amp, 5, amp * 2, col == 8 ? 7 : 9);
        render_rect(30 + c * 8, 82 - amp, 5, amp, col);
        render_rect(30 + c * 8, 82 - amp, 5, 1, 15);
    }

    /* Filter sliders: recessed channels with detent ticks; the knob carries
     * a red index line, and the live one lights up. */
    for (k = 0; k < BENCH_SLIDERS; ++k) {
        int y = 116 + k * 14, t;
        u8 hot = (u8)(s_phase == BP_TUNE && k == (int)s_slider_sel);
        int delta = (int)s_slider[k] - (int)s_target[k];
        if (delta < 0) delta = -delta;
        if (hot) {
            render_rect(18, y-2, 284, 12, 3);
            render_rect(18, y-2, 3, 12, 10);
        }
        render_text(28, y, k_band_names[k], (u8)(hot ? 15 : 5));
        render_text(238, y, delta == 0 ? "LOCK" : delta == 1 ? "NEAR" : "NOISE",
                    delta == 0 ? 8 : delta == 1 ? 10 : 14);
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
            u8 skip;
            int m = 0, take = van_wrap_take(disp + off, 34, &skip);
            while (m < take && disp[off + m] != 0) {
                seg[m] = disp[off + m];
                m++;
            }
            seg[m] = 0;
            render_text(26, 170 + row * 10, seg, 10);
            off += skip;
            row++;
        }
    }

    /* Candidates / footer. */
    if (s_phase == BP_RESOLVED) {
        int x = 0, total = 0;
        u8 i;
        for (i = 0; i < s_cand_count; ++i) {
            const char *word = bench_candidate(i);
            while (*word++) total += 8;
            if (i > 0) total += 8;
        }
        x = (SCREEN_W - total) / 2;
        for (i = 0; i < s_cand_count; ++i) {
            const char *w = bench_candidate(i);
            int wl = 0;
            while (w[wl]) wl++;
            if (i == s_cand_sel) {
                render_rect(x - 3, 200, wl * 8 + 6, 12, 3);
                render_rect(x - 3, 211, wl * 8 + 6, 1, 10);
            }
            render_text(x, 202, w, i == s_cand_sel ? 15 : 14);
            x += wl * 8 + 8;
        }
        /* The confidence tell: how cleanly the band settled decides how far
         * the player should trust what came out of it.  A CLEAN read means
         * the field was narrowed to the word itself; a POOR one means the
         * Bench is offering guesses and certifying is a gamble. */
        {
            const char *tell = (s_quality >= BENCH_SLIDERS)
                                 ? "SIGNAL CLEAN - THIS IS THE WORD"
                                 : (s_quality == BENCH_SLIDERS - 1)
                                 ? "SIGNAL FAIR - ONE OF THESE TWO"
                                 : "SIGNAL POOR - THE BENCH IS GUESSING";
            u8 tc = (u8)(s_quality >= BENCH_SLIDERS ? 8
                         : s_quality == BENCH_SLIDERS - 1 ? 10 : 12);
            render_text(26, 216, tell, tc);
        }
        render_text(26, 226, "L/R CHOOSE     FIRE CERTIFY WORD", 7);
        render_text(26, 239, "ESC  LEAVE IT REDACTED", 5);
    } else {
        u8 q = settle_quality();
        if (sliders_settled()) {
            render_text(26, 210, "BAND SETTLED - FIRE TO READ IT", 8);
            render_text(26, 220, (u8)(q >= BENCH_SLIDERS)
                                   ? "DEAD ON. THIS WILL READ CLEAN"
                                   : "TUNE CLOSER FOR A CLEANER READ", 10);
        } else {
            render_text(26, 210, "TUNE EACH FILTER UNTIL IT LOCKS", 7);
            render_text(26, 220, "UP/DOWN SELECT     LEFT/RIGHT TUNE", 7);
        }
        render_text(26, 236, "ESC  LEAVE IT REDACTED", 7);
    }
}
