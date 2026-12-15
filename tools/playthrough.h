/* QA only. Feed ordinary intents into the game on a fresh disk. */
#include <stdio.h>
#include <string.h>

typedef struct { u16 sec, x, y; } Gesture;
#define MOVE(t,x,y) {t,146+x,12+y}
#define SEARCH(t) {t,268,190}
#define PHOTO(t) {t,268,200}
#define BUG(t) {t,201,200}
#define REC(t) {t,210,80}
#define OUT(t) MOVE(t,3,15)
static const Gesture route[10][12] = {
    {{0,171,16},BUG(9),PHOTO(15),{20,158,32},REC(265),REC(288),{289,158,33}},
    {MOVE(6,5,4),SEARCH(11),MOVE(15,18,4),BUG(21),PHOTO(26),MOVE(29,10,17),REC(206),REC(231),MOVE(232,10,18)},
    {MOVE(0,23,3),SEARCH(15),MOVE(21,3,2)},
    {MOVE(0,7,5),REC(120),REC(145),MOVE(146,3,16)},
    {MOVE(0,7,4),PHOTO(10),OUT(15)},
    {MOVE(3,6,9),SEARCH(9),MOVE(15,10,3),SEARCH(25),OUT(32)},
    {MOVE(3,6,9),SEARCH(9),MOVE(15,7,4),OUT(27)},
    {MOVE(3,16,4),PHOTO(15),{20,0,2},REC(150),REC(175),OUT(182)},
    {MOVE(3,6,9),SEARCH(9),MOVE(15,10,3),SEARCH(25),OUT(32)},
    {REC(120),REC(150),OUT(151)}
};
static int replay_run(void)
{
    u32 n;
    u16 age = 0;
    u8 last = GS_BOOT, step = 0;
    for (n = 0; n < 120000UL; ++n) {
        InputIntent in;
        u8 state = g_game.state, op = g_campaign.selected, action = 0;
        memset(&in, 0, sizeof(in));
        if (last != state) { last = state; age = 0; }
        if (state == GS_VAN) {
            const Gesture *a;
            if (op >= CAMPAIGN_COUNT || step >= 12) return 2;
            a = &route[op][step];
            if (vanheat_made()) in.cancel = 1;
            else if (a->y && g_game.mission_clock >= a->sec * TICKS_PER_SEC) {
                if (!a->x) in.chan_sel = (u8)a->y;
                else {
                    in.click = in.confirm = 1;
                    in.click_x = a->x;
                    in.click_y = (u8)a->y;
                }
                ++step;
                action = 1;
            }
        } else if (state == GS_CAMPAIGN) {
            if (age > 3) {
                if (op + 1 < g_campaign.unlocked) in.dy = 1;
                else in.confirm = 1;
            }
        } else if (state == GS_BENCH) {
            if (age >= 10) in.cancel = 1;
        } else if (state != GS_GAMEOVER && age > 20) {
            in.confirm = 1;
        }
#ifdef TARGET_HOST
        if (state == GS_DEBRIEF && !age)
            printf("REPLAY M%02u time=%us result=%u failure=%u\n",
                   op+1,g_game.mission_clock/TICKS_PER_SEC,g_game.result,g_game.fail_reason);
        BW_UNUSED(action);
#endif
        if (state == GS_BRIEF) step = 0;
        state_tick(&in);
#ifdef TARGET_AMIGA
        if (state == g_game.state && (age < 3 || action || in.dy ||
            (age < 16 && (state <= GS_BRIEF || state == GS_GAMEOVER)) ||
            age % 375 == 0)) {
            s_ui_dirty = (u8)(age == 0 || in.dy != 0 || state == GS_BENCH);
            s_ticked = 1;
            screen_fade();
            state_render();
            render_pointer_update(in.click ? in.click_x : 318, in.click ? in.click_y : 250);
            ++s_frame;
            if (!age && (state == GS_DEBRIEF || state == GS_CAMPAIGN ||
                         state == GS_FINALCHOICE || state == GS_BENCH)) {
                u8 i;
                for (i = 0; i < 35; ++i) render_idle_frame();
            }
        }
#endif
        ++age;
        if ((state == GS_GAMEOVER || (state == GS_DEBRIEF && g_game.result == RESULT_FAIL)) && age == 20) {
#ifdef TARGET_AMIGA
            for (;;) state_render();
#endif
            if (state != GS_GAMEOVER) return 1;
            for (op = 0; op < CAMPAIGN_COUNT; ++op)
                if (g_campaign.results[op] != RESULT_SUCCESS) return 1;
            return 0;
        }
    }
    return 2;
}
