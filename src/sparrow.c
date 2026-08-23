/*
 * sparrow.c - SPARROW's voice (PORTABLE).
 *
 * A tiny deterministic bark system: each cue owns a small pool of lines and a
 * rotation counter, so the same situation varies without ever calling
 * bw_rand().  A single cooldown keeps him from chattering; the two cues that
 * must always land (REFUSE, PANIC) bypass it.  Lines are terse, procedural on
 * the surface, frightened underneath - he says "Nest," never "boss," and his
 * sentences shorten as things go wrong (docs/directors-cut/03, /11).
 */
#include "sparrow.h"

#define BARK_COOLDOWN (3 * TICKS_PER_SEC)   /* min gap between ordinary barks */

/* Line pools, one per cue.  Kept <= 22 chars where they type on the ticker. */
static const char *k_in_position[] = {
    "SPARROW. IN POSITION.",
    "I'M INSIDE, NEST.",
    "WEST HATCH. IT'S QUIET.",
};
static const char *k_holding[] = {
    "HOLDING. WAITING HIM OUT.",
    "COPY. SITTING TIGHT.",
    "LET HIM PASS, NEST.",
};
static const char *k_hesitate[] = {
    "GIVE ME A SECOND.",
    "I DON'T LIKE THIS, NEST.",
    "...SAY THAT AGAIN?",
};
static const char *k_refuse[] = {
    "NEGATIVE. KILL BOX.",
    "NO. THAT'S A CONE.",
    "NOT THAT WAY, NEST.",
};
static const char *k_near_miss[] = {
    "GOING DARK. TOO CLOSE.",
    "THAT WAS CLOSE.",
    "YOU DIDN'T CALL THAT.",
};
static const char *k_strained[] = {
    "SAY THE ROUTE BACK.",
    "TALK TO ME, NEST.",
    "IT'S GETTING LOUD IN HERE.",
};
static const char *k_panic[] = {
    "I CAN'T-- I CAN'T!",
    "GIVE ME A TASK, NEST!",
    "THERE'S TOO MANY!",
};
static const char *k_capture[] = {
    "GOT IT. ON THE BOARD.",
    "THAT'S THE CASE TALKING.",
    "FACES AND ALL, NEST.",
};
static const char *k_extract[] = {
    "MOVING TO THE WAY OUT.",
    "BRINGING IT HOME.",
    "DON'T SPEND MY LUCK.",
};

typedef struct { const char **lines; u8 count; } Pool;

static const Pool k_pool[SP_CUE_COUNT] = {
    { k_in_position, 3 }, { k_holding, 3 }, { k_hesitate, 3 },
    { k_refuse, 3 },      { k_near_miss, 3 }, { k_strained, 3 },
    { k_panic, 3 },       { k_capture, 3 },  { k_extract, 3 },
};

static u8  s_rot[SP_CUE_COUNT];    /* rotation index per cue                  */
static u16 s_cool;                  /* ticks until the next ordinary bark      */

void sparrow_reset(void)
{
    u8 i;
    for (i = 0; i < SP_CUE_COUNT; ++i) {
        s_rot[i] = 0;
    }
    s_cool = 0;
}

void sparrow_tick(void)
{
    if (s_cool > 0) {
        s_cool--;
    }
}

void sparrow_say(u8 cue)
{
    const Pool *p;
    int priority;
    if (cue >= SP_CUE_COUNT) {
        return;
    }
    priority = (cue == SP_REFUSE || cue == SP_PANIC);
    if (!priority && s_cool > 0) {
        return;                         /* still cooling down: stay quiet */
    }
    p = &k_pool[cue];
    if (p->count == 0) {
        return;
    }
    bw_radio(p->lines[s_rot[cue] % p->count]);
    s_rot[cue]++;
    s_cool = BARK_COOLDOWN;
}

/* --- Identity & dials ------------------------------------------------------- */

const char *sparrow_callsign(void) { return g_campaign.is_wren ? "WREN" : "SPARROW"; }
const char *sparrow_surname(void)  { return g_campaign.is_wren ? "OKAFOR" : "WROBEL"; }

const char *sparrow_instinct_word(const RookieState *rk)
{
    /* The field stats - what he is good at without you.  Averaged and bucketed
     * into a single word the player learns to read at a glance. */
    int field;
    if (rk == NULL) {
        return "GREEN";
    }
    field = ((int)rk->instinct + rk->street_sense + rk->stealth + rk->search) / 4;
    if (field >= 210) return "VETERAN";
    if (field >= 175) return "SHARP";
    if (field >= 140) return "STEADY";
    return "GREEN";
}

u8 sparrow_nerve(const RookieState *rk)
{
    if (rk == NULL) {
        return METER_MAX;
    }
    return (u8)(METER_MAX - rk->stress);   /* falls as he frays */
}
