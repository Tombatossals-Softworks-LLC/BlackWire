/*
 * difficulty.c - The four modes (PORTABLE).
 *
 * A pure lookup over the mode byte in g_campaign.  Every knob the rest of the
 * engine reads (tape, guard sight, lethality, Bench forgeries, retries) comes
 * from here, so a mode is one row of a table, not a scatter of branches.
 */
#include "difficulty.h"

u8 difficulty_mode(void)
{
    return g_campaign.mode < DIFF_COUNT ? g_campaign.mode : DIFF_DETECTIVE;
}

void difficulty_set(u8 mode)
{
    if (mode < DIFF_COUNT) {
        g_campaign.mode = mode;
    }
}

const char *difficulty_name(u8 mode)
{
    static const char *k[DIFF_COUNT] = {
        "PATROL", "DETECTIVE", "TASK FORCE", "INTERNAL AFFAIRS"
    };
    return mode < DIFF_COUNT ? k[mode] : "?";
}

const char *difficulty_pitch(u8 mode)
{
    static const char *k[DIFF_COUNT] = {
        "LEARN THE GAME", "THE INTENDED GAME",
        "THE 1991 HARD", "IRONMAN LEGEND"
    };
    return mode < DIFF_COUNT ? k[mode] : "?";
}

u16 difficulty_tape_pct(void)
{
    switch (difficulty_mode()) {
        case DIFF_PATROL:    return 150;
        case DIFF_TASKFORCE:
        case DIFF_INTERNAL:  return 75;
        default:             return 100;   /* DETECTIVE */
    }
}

u16 difficulty_vision_pct(void)
{
    switch (difficulty_mode()) {
        case DIFF_PATROL:    return 80;
        case DIFF_TASKFORCE:
        case DIFF_INTERNAL:  return 115;
        default:             return 100;
    }
}

int difficulty_lethal(int by_gun)
{
    switch (difficulty_mode()) {
        case DIFF_PATROL:    return FALSE;         /* never dies: capture */
        case DIFF_DETECTIVE: return by_gun != 0;   /* dies only to gunfire */
        default:             return TRUE;          /* TASK FORCE / INTERNAL */
    }
}

int difficulty_bench_decoys(void)
{
    return difficulty_mode() != DIFF_PATROL;
}

u8 difficulty_retry_budget(void)
{
    switch (difficulty_mode()) {
        case DIFF_PATROL:    return 255;           /* effectively unlimited */
        case DIFF_DETECTIVE: return 2;
        default:             return 0;             /* failure is canon at once */
    }
}

int difficulty_permadeath(void)
{
    return difficulty_mode() == DIFF_INTERNAL;
}

int difficulty_case_codes(void)
{
    return difficulty_mode() != DIFF_INTERNAL;
}
