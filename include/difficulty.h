/*
 * difficulty.h - The four modes (Director's Cut doc 08 s4).
 *
 * PORTABLE.  One mode byte in the campaign save drives every knob through the
 * query helpers below - no mode-specific branches scattered through the code.
 *
 *   PATROL          learn the game: more tape, dimmer guards, the agent never
 *                   dies (capture, not death), the Bench offers no forgeries,
 *                   retry forever.
 *   DETECTIVE       the intended game: as authored; the agent dies only to
 *                   gunfire; two retries, then failure is canon.
 *   TASK FORCE      the 1991 hard: less tape, sharper guards, the agent can
 *                   die to a takedown; failure is canon at once.
 *   INTERNAL AFFAIRS ironman: TASK FORCE plus permadeath - a dead agent is
 *                   replaced by a stranger (Wren) and the case goes on.
 *
 * "Failure is canon" is the spine: on DETECTIVE and up a lost op scars the
 * campaign rather than ending it - the game says "now live with it," not
 * "again."
 */
#ifndef BW_DIFFICULTY_H
#define BW_DIFFICULTY_H

#include "blackwire.h"

typedef enum {
    DIFF_PATROL = 0,
    DIFF_DETECTIVE,
    DIFF_TASKFORCE,
    DIFF_INTERNAL,
    DIFF_COUNT
} Difficulty;

/* difficulty_mode / set - the current mode (stored in g_campaign.mode). */
u8   difficulty_mode(void);
void difficulty_set(u8 mode);
const char *difficulty_name(u8 mode);
const char *difficulty_pitch(u8 mode);   /* one-line pitch (doc 08 s4.1) */

/* difficulty_tape_pct - percent multiplier on the mission's tape allowance
 * (150 / 100 / 75 / 75). */
u16  difficulty_tape_pct(void);

/* difficulty_vision_pct - percent multiplier on guard sight range
 * (80 / 100 / 115 / 115). */
u16  difficulty_vision_pct(void);

/*
 * difficulty_lethal - TRUE if a takedown of this kind kills the agent under
 * the current mode.  by_gun distinguishes a ranged shot (the One Gun rule)
 * from a hands-on melee takedown.
 *   PATROL     : never lethal (capture).
 *   DETECTIVE  : lethal only by gun.
 *   TASK FORCE : lethal either way.
 *   INTERNAL   : lethal either way (permadeath).
 */
int  difficulty_lethal(int by_gun);

/* difficulty_bench_decoys - TRUE if the Bench offers false candidates (all
 * modes except PATROL, which cannot fabricate). */
int  difficulty_bench_decoys(void);

/* difficulty_retry_budget - recoverable-failure retries before the failure
 * becomes canon (PATROL unlimited, DETECTIVE 2, TASK FORCE/IA 0). */
u8   difficulty_retry_budget(void);

/* difficulty_permadeath - TRUE if a dead agent is gone for good and the case
 * continues with a replacement (INTERNAL AFFAIRS only). */
int  difficulty_permadeath(void);

/* difficulty_case_codes - TRUE if this mode issues case codes (all but IA). */
int  difficulty_case_codes(void);

#endif /* BW_DIFFICULTY_H */
