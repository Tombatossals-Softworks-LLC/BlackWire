/*
 * mission.h - Mission load/unload, timers, scripted events, objectives, and
 * the success/partial/fail evaluation.
 *
 * MOSTLY PORTABLE.  The loader's disk I/O is the only platform-specific part
 * (behind TARGET_AMIGA); the streamed data lands in g_game and all evaluation
 * logic is portable so the headless sim can smoke-test winnability (TDD
 * sections 11 and 16).
 */
#ifndef BW_MISSION_H
#define BW_MISSION_H

#include "blackwire.h"

/* --- Load / unload ------------------------------------------------------- */

/*
 * mission_load - stream the BWAD container for mission 'id' into the engine
 * pools (map+tiles to chip, tables to slow RAM), build the room graph, and
 * place actors.  Returns TRUE on success.
 */
int mission_load(const char *id);

#ifdef TARGET_HOST
/* Parse a BWAD straight from memory - the malformed-container test drives
 * truncated and count-inflated blobs through the real loader without having
 * to write them to disk first. */
int mission_parse_blob(const u8 *buf, long n);
#endif

/*
 * mission_unload - release per-mission resources (chip buffers, MOD, SFX bank)
 * so the next mission can stream cleanly.
 */
void mission_unload(void);

/*
 * frontend_audio_load - load the persistent title/menu audio (SFX bank + music
 * bed) once at boot so the front-end has sound before any mission is streamed.
 * frontend_audio_bind - (re)bind that audio to the mixer; called at boot and
 * after a mission unloads.  On the host (trace-only audio) both are light.
 */
void frontend_audio_load(void);
void frontend_audio_bind(void);

/*
 * frontend_art_load - load the baked full-screen backdrops (splash.bwimg boot
 * card, brief.bwimg briefing folder) once at boot and bind each to its static
 * screen.  A missing or malformed file leaves that screen on its procedural
 * paint.  Host reads them from build/; Amiga reads them from the ADF root.
 */
void frontend_art_load(void);

/* --- Run ----------------------------------------------------------------- */

/*
 * mission_start - begin a freshly loaded mission: seed the RNG, reset meters
 * and the clock, init the rookie's volatile state, and start the MOD.
 */
void mission_start(void);

/*
 * mission_step - one logic tick of mission bookkeeping: advance the clock,
 * evaluate scripted events, check objectives and fail conditions, and set
 * g_game.result when the mission resolves.
 */
void mission_step(void);

/* --- The legality window (Director's Cut doc 05, M06) --------------------- *
 * A warrant that is valid for only the first N seconds of the op.  Evidence
 * seized while it holds is LEGAL (clean chain); seized after it lapses it is a
 * burglary - usable, chain-voided, and hot.  Missions with no warrant (all of
 * M01-M05) are always "valid": the window only constrains ops that declare one. */
void warrant_start(u16 secs);   /* begin the window (0 = the op has no warrant) */
void warrant_step(void);        /* one tick: burn down the clock, warn on lapse */
int  warrant_active(void);      /* non-zero if this op is under a warrant       */
int  warrant_valid(void);       /* non-zero while seizures are still legal       */
u16  warrant_secs_left(void);   /* seconds remaining on the warrant, 0 if lapsed */

/*
 * mission_result - current MissionResult (RUNNING until resolved).
 */
u8 mission_result(void);

/*
 * mission_result_name - short display label for a MissionResult.
 */
const char *mission_result_name(u8 result);

/* --- Campaign persistence (save/load) ------------------------------------ */

/*
 * campaign_reset - initialise g_campaign to a fresh campaign (mission 1
 * unlocked, a green rookie, nothing played).
 */
void campaign_reset(void);

/*
 * campaign_load - read the save file into g_campaign.  Returns TRUE on a valid
 * save; on any failure it resets to a fresh campaign and returns FALSE.
 */
#ifdef TARGET_HOST
void campaign_use_test_save(void);
#endif
int campaign_load(void);

/*
 * campaign_save - write g_campaign to the save file.
 */
void campaign_save(void);

/* --- Case codes (password saves) ------------------------------------------ */
/* Payload: 4b unlocked + 2b*N results + 2b*N verdicts + 32b stats + 2b mode +
 * 1b rookie_injured + 5b cflags + 6b checksum, where N = CAMPAIGN_COUNT.  The
 * mode/injured/cflags fields must ride in the code too, or a password restore
 * (which campaign_reset()s first) would silently drop the difficulty and the
 * consequence flags that gate the endings.  Padded up to a whole number of
 * 5-bit symbols (at N=10 this is exactly 90 bits / 18 chars).  is_wren is not
 * carried: it is INTERNAL AFFAIRS-only, and that mode issues no case code. */
#define CODE_BITS_RAW  (50 + 4 * CAMPAIGN_COUNT)
#define CODE_CHARS     ((CODE_BITS_RAW + 4) / 5)          /* ceil(bits / 5) */
#define CODE_PAD_BITS  (CODE_CHARS * 5 - CODE_BITS_RAW)   /* 5-bit alignment */

/*
 * campaign_code_make - encode the campaign (unlocked, per-mission results and
 * verdicts, the rookie's persistent stats quantised) into an 18-character
 * case code.  'out' must hold CODE_CHARS + 1 bytes.
 */
void campaign_code_make(char *out);

/*
 * campaign_code_apply - validate a case code (checksum + range) and, when
 * valid, rebuild g_campaign from it.  Returns TRUE on success; on a bad code
 * the campaign is left untouched.
 */
int campaign_code_apply(const char *in);

/* --- Scripting ----------------------------------------------------------- */

/*
 * mission_events_step - evaluate every unfired MissionEvent against the clock,
 * alarm, and flags, firing those whose trigger is satisfied.
 */
void mission_events_step(void);

/*
 * mission_event_fire - execute one event's action (spawn, corrupt arrival,
 * unlock evidence, radio line, raise alarm, set flag) and latch it fired.
 */
void mission_event_fire(u8 idx);

/* --- Objectives ---------------------------------------------------------- */

/*
 * objective_complete - mark the objective matching (type, param) as done and
 * log it.  Called by commands/evidence when an objective is satisfied.
 */
void objective_complete(u8 type, u8 param);

/*
 * objective_fail - mark the pending objective matching (type, param) as failed.
 * A failed REQUIRED objective ends the mission (the window only opens once);
 * mission_step enforces that.
 */
void objective_fail(u8 type, u8 param);

/*
 * mission_objectives_done - TRUE if all objectives are complete; when
 * 'required_only' is set, optional objectives are ignored.
 */
int mission_objectives_done(int required_only);

#endif /* BW_MISSION_H */
