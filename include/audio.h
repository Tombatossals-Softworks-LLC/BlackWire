/*
 * audio.h - Music (ProTracker MOD via ptplayer) and 8-bit SFX on Paula.
 *
 * PLATFORM FILE.  audio.c wraps ptplayer and a small one-shot SFX mixer.
 * Channels 0..2 carry music, channel SFX_CHANNEL carries one-shots (with
 * sparing channel-steal for stings).  Samples live in chip RAM (TDD 14).
 */
#ifndef BW_AUDIO_H
#define BW_AUDIO_H

#include "blackwire.h"

/* Sound-effect identifiers; index the per-mission SFX bank.  Order matches
 * docs/04_ASSETS.md (the SFX list).                                          */
typedef enum {
    SFX_RADIO_CLICK = 0,
    SFX_CAMERA_SHUTTER,
    SFX_EVIDENCE_FOUND,
    SFX_BUG_PLANTED,
    SFX_ALARM,
    SFX_SUSPICION_RISE,
    SFX_DOOR_OPEN,
    SFX_TAPE_REWIND,
    SFX_ROOKIE_PANIC,
    SFX_FAIL_STING,
    SFX_SUCCESS_STING,
    SFX_UI_MOVE,          /* menu cursor step                                 */
    SFX_UI_SELECT,        /* menu confirm                                     */
    SFX_UI_BACK,          /* menu cancel / back                               */
    SFX_FOOTSTEP,         /* the rookie takes a step                          */
    SFX_SPOTTED,          /* the agent is caught in the open (sharp sting)    */
    SFX_HEARTBEAT,        /* low double thump - the agent's stress bleeding in */
    SFX_OBJECTIVE,        /* rising three-note motif - an objective just fell  */
    SFX_GUNSHOT,          /* the loudest thing on the floor - a real gunshot   */
    SFX_SHOUT,            /* a guard's pre-gunfire warning (pitched-down grunt) */
    SFX_LOCKPICK,         /* working a locked door: a tension scrape, no click */
    SFX_WEDGE,            /* a door kicked/wedged shut - a dull wooden knock   */
    SFX_MURMUR,           /* the wire's murmur bed (bug audio / the Bench)     */
    SFX_ROLL, SFX_STOP,   /* cassette transport, distinct engage/release */
    SFX_CARRIER,          /* new speech on any live channel */
    SFX_SWEEP,            /* urgent two-pulse sweep warning */
    SFX_COUNT
} SfxId;

/* Music intensity levels chosen by gameplay (TDD 14, dynamic intensity).    */
typedef enum {
    MUS_CALM = 0,     /* baseline pattern                                    */
    MUS_TENSE,        /* suspicion rising                                    */
    MUS_ALARM         /* alarm tripped / corrupt police inbound              */
} MusicIntensity;

/* --- Lifecycle ----------------------------------------------------------- */

/*
 * audio_init - install the ptplayer VBlank server and silence all channels.
 */
void audio_init(void);

/*
 * audio_shutdown - stop music, silence Paula, remove the player.
 */
void audio_shutdown(void);

/* --- Music --------------------------------------------------------------- */

/*
 * audio_play_mod - start the loaded module identified by 'mod_id' (the loader
 * places its data in chip RAM; this points ptplayer at it).
 */
void audio_play_mod(u8 mod_id);

/*
 * audio_stop_mod - stop music playback (channels go silent).
 */
void audio_stop_mod(void);

/*
 * audio_set_intensity - shift the soundtrack's mood by jumping pattern
 * position / adjusting master volume; cheap, no second module.
 */
void audio_set_intensity(u8 level);

/* --- SFX ----------------------------------------------------------------- */

/*
 * audio_sfx - trigger a one-shot sample from the SFX bank on SFX_CHANNEL.
 * Higher-priority stings may briefly steal a music channel.
 */
void audio_sfx(u8 sfx_id);

/* --- Service ------------------------------------------------------------- */

/*
 * audio_music_silence - the silence policy (Director's Cut doc 10 s3, "the most
 * important rule").  When on, the music steps out (fades to a near-silent room
 * tone) so the wire audio, the typewriter and the reels carry the moment; when
 * off, it steps back in at the current intensity.  Idempotent.  The van driver
 * turns this on while the agent is on a clean, rolling wire or frozen in panic,
 * and off on danger or when REC stops.
 */
void audio_music_silence(u8 on);

/*
 * audio_service - per-VBlank maintenance (ptplayer step, SFX channel release).
 * Called at 50 Hz from the VBlank handler.
 */
void audio_service(void);

/* --- Data binding (called by the mission loader) ------------------------- */

/*
 * audio_set_module - bind the current mission's MOD data (must be in CHIP RAM
 * on the Amiga).  audio_play_mod() then hands this to ptplayer.  Pass NULL to
 * clear (no music available).
 */
void audio_set_module(const void *mod);

/*
 * audio_set_sfx_bank - bind the loaded 'SFX ' payload (chip RAM on Amiga): a
 * count, a table of {offset,len,rate}, then 8-bit PCM.  audio_sfx() plays from
 * it via ptplayer's effect channel.
 */
void audio_set_sfx_bank(const void *bank, u16 len);

/* --- Introspection (host verification / tests; 0 on Amiga) --------------- */

/*
 * audio_sfx_count - total number of SFX triggered since init.
 * audio_last_sfx  - the most recently triggered SfxId (SFX_COUNT if none).
 * audio_current_intensity - the active MusicIntensity.
 * audio_is_playing - non-zero while a module is playing.
 */
u16 audio_sfx_count(void);
u8  audio_last_sfx(void);
u8  audio_current_intensity(void);
u8  audio_song_pos(void);        /* last MOD song position jumped to (0/1/2) */
u8  audio_is_playing(void);
u8  audio_is_silenced(void);     /* non-zero while the silence policy holds   */

#endif /* BW_AUDIO_H */
