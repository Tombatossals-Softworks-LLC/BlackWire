/*
 * audio.c - Music + SFX implementation (PLATFORM FILE), milestone M2.
 *
 * Amiga: wraps ptplayer (Frank Wille's public-domain ProTracker replay, the
 * A500 standard).  ptplayer's CIA-B interrupt drives the music at the module's
 * tempo across channels 0..2; one-shot SFX play through ptplayer's effect
 * mechanism (mt_playfx) so music and SFX share Paula cleanly (TDD section 14).
 * Samples/module must live in CHIP RAM (the mission loader binds them via
 * audio_set_module / audio_set_sfx_bank).
 *
 * Host: no real sound, but every call updates a small trace (current module,
 * intensity, SFX counter + last id) so the audio wiring is inspectable and
 * unit-testable without hardware.  See the audio self-tests in main.c.
 *
 * Getting ptplayer: it is not bundled (it is a separate work).  Drop
 * ptplayer.asm into tools/ptplayer/ and the Makefile assembles + links it; see
 * README / Makefile.  Until then the Amiga build links a tiny weak-stub set so
 * it still compiles.
 */
#include "audio.h"

/* ptplayer is linked only when tools/ptplayer/ptplayer.asm is present and the
 * Makefile defines HAVE_PTPLAYER.  Without it the Amiga build still compiles
 * and links (music silent) - handy for bring-up before the audio assets land. */
#if defined(TARGET_AMIGA) && defined(HAVE_PTPLAYER)
#define BW_PT 1
#endif

/* Song positions in bw_tension_01.mod: each mood is a self-looping pattern
 * (order [0,1,2], each ending in a Bxx position-jump back to itself), so
 * jumping here holds that mood until the engine changes intensity again. */
#define MUS_POS_CALM  0
#define MUS_POS_TENSE 1
#define MUS_POS_ALARM 2

/* --- Shared state + trace ------------------------------------------------ */
static u8  s_cur_mod;
static u8  s_intensity;
static u8  s_song_pos;                  /* last song position jumped to */
static u8  s_mod_playing;
static u8  s_silenced;                  /* silence policy: music stepped out */
static u16 s_sfx_total;
static u8  s_last_sfx = SFX_COUNT;
static const void *s_module;
static const u8   *s_sfx_bank;
static u16         s_sfx_bank_len;

/* ========================================================================= *
 * AMIGA: ptplayer bindings
 * ========================================================================= */
#ifdef BW_PT
#include <exec/types.h>
#include <hardware/custom.h>

/* $DFF000 register block (vbcc has no SAS/C 'far'); non-volatile so &custom
 * matches ptplayer's `struct Custom *` parameters exactly. */
#define custom (*(struct Custom *)0xDFF000)

/* ptplayer 6.4 SfxStructure (matches tools/ptplayer/ptplayer.h exactly). */
struct SfxStructure {
    void *sfx_ptr;      /* sample start in chip RAM, even address */
    UWORD sfx_len;      /* length in words                       */
    UWORD sfx_per;      /* hardware replay period                */
    UWORD sfx_vol;      /* 0..64                                 */
    BYTE  sfx_cha;      /* 0..3 channel, or -1 = best channel    */
    BYTE  sfx_pri;      /* priority 1..127                       */
};

/* ptplayer's entry points use register-argument calling; these vbcc __reg()
 * bindings match ptplayer 6.4 (verified: the game links against ptplayer.o). */
extern void  mt_install(__reg("a6") struct Custom *c, __reg("a0") void *vbr,
                        __reg("d0") UBYTE pal);
extern void  mt_remove(__reg("a6") struct Custom *c);
extern void  mt_init(__reg("a6") struct Custom *c, __reg("a0") void *mod,
                     __reg("a1") void *samp, __reg("d0") UBYTE pos);
extern void  mt_end(__reg("a6") struct Custom *c);
extern void  mt_mastervol(__reg("a6") struct Custom *c, __reg("d0") UWORD vol);
extern void *mt_playfx(__reg("a6") struct Custom *c,
                       __reg("a0") struct SfxStructure *sfx);
extern UBYTE mt_Enable;

/* Default periods/volumes for one-shot SFX when the bank omits them. */
#define SFX_DEF_PER 428     /* ~ middle-C at PAL */
#define SFX_DEF_VOL 64

/* Master music volume for a mood - or a near-silent room-tone bed when the
 * silence policy (doc 10 s3) has the music stepped out. */
#define ROOM_TONE_VOL 6
static UWORD mood_vol(u8 level)
{
    if (s_silenced) return ROOM_TONE_VOL;
    return (UWORD)(level == MUS_ALARM ? 64 : level == MUS_TENSE ? 58 : 48);
}
#endif /* TARGET_AMIGA */

/* ========================================================================= *
 * Lifecycle
 * ========================================================================= */

void audio_init(void)
{
    s_cur_mod = 0;
    s_intensity = MUS_CALM;
    s_mod_playing = FALSE;
    s_silenced = FALSE;
    s_sfx_total = 0;
    s_last_sfx = SFX_COUNT;
    s_module = NULL;
    s_sfx_bank = NULL;
    s_sfx_bank_len = 0;
#ifdef BW_PT
    /* Install the CIA-B replay interrupt (PAL).  Music stays disabled until a
     * module is initialised by audio_play_mod(). */
    mt_install(&custom, (void *)0, 1);
    mt_Enable = 0;
#endif
}

void audio_shutdown(void)
{
    audio_stop_mod();
#ifdef BW_PT
    mt_remove(&custom);
#endif
}

/* ========================================================================= *
 * Music
 * ========================================================================= */

void audio_play_mod(u8 mod_id)
{
    s_cur_mod = mod_id;
    s_mod_playing = TRUE;
    s_intensity = MUS_CALM;
    s_silenced = FALSE;                 /* a new op starts with the music in */
    s_song_pos = MUS_POS_CALM;
#ifdef BW_PT
    if (s_module != NULL) {
        mt_init(&custom, (APTR)s_module, (APTR)0, MUS_POS_CALM);
        mt_mastervol(&custom, 48);
        mt_Enable = 1;              /* CIA int now advances the song */
    }
#endif
}

void audio_stop_mod(void)
{
    s_mod_playing = FALSE;
#ifdef BW_PT
    mt_Enable = 0;
    mt_end(&custom);               /* silence the music channels */
#endif
}

void audio_set_intensity(u8 level)
{
    u8 pos;
    if (level == s_intensity) {
        return;
    }
    s_intensity = level;
    switch (level) {
        case MUS_TENSE: pos = MUS_POS_TENSE; break;
        case MUS_ALARM: pos = MUS_POS_ALARM; break;
        default:        pos = MUS_POS_CALM;  break;
    }
    s_song_pos = pos;
#ifdef BW_PT
    /* Real dynamic intensity: jump the module to the mood's self-looping
     * pattern (mt_init restarts at that song position and disables playback),
     * then re-enable and set a mood master volume. */
    if (s_module != NULL && s_mod_playing) {
        mt_init(&custom, (APTR)s_module, (APTR)0, pos);
        mt_Enable = 1;
        mt_mastervol(&custom, mood_vol(level));
    }
#endif
}

void audio_music_silence(u8 on)
{
    on = (u8)(on ? 1 : 0);
    if (on == s_silenced) {
        return;                         /* idempotent: no needless re-set */
    }
    s_silenced = on;
#ifdef BW_PT
    /* On: fade the music down to the room-tone bed so the wire carries the
     * moment.  Off: bring it back to the current mood.  (A real 2-bar fade
     * would ramp via ptplayer volume commands; the target is what matters to
     * the mix and the silence-policy tests.) */
    if (s_module != NULL && s_mod_playing) {
        mt_mastervol(&custom, mood_vol(s_intensity));
    }
#endif
}

/* ========================================================================= *
 * SFX
 * ========================================================================= */

void audio_sfx(u8 sfx_id)
{
    if (sfx_id >= SFX_COUNT) {
        return;
    }
    s_last_sfx = sfx_id;
    s_sfx_total++;
#ifdef BW_PT
    if (s_sfx_bank != NULL && s_sfx_bank_len >= 2 + (sfx_id + 1) * 8 &&
        sfx_id < s_sfx_bank[0]) {
        /* SFX bank layout (docs/FILE_FORMATS.md section 13): count, pad, then a
         * table of {offset:4, len:2, rate:2}, then PCM. */
        const u8 *tbl = s_sfx_bank + 2 + (u16)sfx_id * 8;
        ULONG off = ((ULONG)tbl[0] << 24) | ((ULONG)tbl[1] << 16) |
                    ((ULONG)tbl[2] << 8) | tbl[3];
        UWORD len = (UWORD)(((UWORD)tbl[4] << 8) | tbl[5]);
        UWORD rate = (UWORD)(((UWORD)tbl[6] << 8) | tbl[7]);
        struct SfxStructure fx;
        if ((off & 1) || len < 2 || off > s_sfx_bank_len ||
            len > s_sfx_bank_len - off) return;
        fx.sfx_ptr = (APTR)(s_sfx_bank + off);
        fx.sfx_len = (UWORD)(len >> 1);        /* bytes -> words */
        fx.sfx_per = rate ? rate : SFX_DEF_PER;
        fx.sfx_vol = sfx_id == SFX_UI_MOVE ? 28 :
                     sfx_id == SFX_FOOTSTEP ? 44 : SFX_DEF_VOL;
        fx.sfx_cha = -1;                        /* let ptplayer pick a channel */
        fx.sfx_pri = (sfx_id == SFX_UI_MOVE || sfx_id == SFX_FOOTSTEP) ? 1 :
                     (sfx_id == SFX_SWEEP || sfx_id == SFX_ALARM ||
                      sfx_id == SFX_OBJECTIVE || sfx_id == SFX_SPOTTED) ? 5 :
                     (sfx_id == SFX_CARRIER || sfx_id == SFX_TAPE_REWIND) ? 4 : 2;
#ifdef BW_DIAG
        { extern void render_diag_mark(u8 m); render_diag_mark(0x70); }
#endif
        mt_playfx(&custom, &fx);
#ifdef BW_DIAG
        { extern void render_diag_mark(u8 m); render_diag_mark(0x71); }
#endif
    }
#endif
}

/* ========================================================================= *
 * Service
 * ========================================================================= */

void audio_service(void)
{
#ifdef TARGET_AMIGA
    /* ptplayer's CIA-B interrupt advances the song autonomously, so there is
     * nothing to do per VBlank here in the CIA-driven configuration.  (If a
     * VBlank-driven build is chosen instead, call mt_music(&custom) here.) */
#endif
}

/* ========================================================================= *
 * Data binding (mission loader)
 * ========================================================================= */

void audio_set_module(const void *mod)
{
    s_module = mod;
}

void audio_set_sfx_bank(const void *bank, u16 len)
{
    s_sfx_bank = (const u8 *)bank;
    s_sfx_bank_len = len;
}

/* ========================================================================= *
 * Introspection (host tests; trivial on Amiga)
 * ========================================================================= */

u16 audio_sfx_count(void)       { return s_sfx_total; }
u8  audio_last_sfx(void)        { return s_last_sfx; }
u8  audio_current_intensity(void) { return s_intensity; }
u8  audio_song_pos(void)        { return s_song_pos; }
u8  audio_is_playing(void)      { return s_mod_playing; }
u8  audio_is_silenced(void)     { return s_silenced; }
