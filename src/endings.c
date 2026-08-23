/* =========================================================================
 * endings.c - the campaign's final branch (PORTABLE).  See endings.h.
 *
 * All copy is drawn from doc 11 s11 (ending narration samples) and doc 04 s6
 * (the endings).  Lines are kept <= ~34 chars so spl_text_c centres them
 * cleanly on the 320px screen.
 * ========================================================================= */
#include "endings.h"

/* The player's committed pick.  Module state (not saved): the choice is made
 * once, on the final-choice screen after the M10 win, and consumed by the
 * ending render in the same session. */
static u8 s_choice = FC_VERDICT;

void endings_reset(void)      { s_choice = FC_VERDICT; }
void endings_set_choice(u8 fc){ s_choice = (u8)(fc % FINAL_CHOICE_COUNT); }
u8   endings_choice(void)     { return s_choice; }

/* The coda selector: SPARROW's trust in the handler carried across the
 * campaign (doc 04 s6).  High trust reads the warm coda, low the cold. */
int endings_high_trust(void)
{
    return g_campaign.rookie.trust >= ENDING_TRUST_HIGH;
}

/* --- Final-choice screen: the three roads ------------------------------- */

static const char *k_menu_label[FINAL_CHOICE_COUNT] = {
    "ENTER THE REEL INTO EVIDENCE",
    "GIVE THE REELS TO THE PRESS",
    "TRADE THE REEL FOR THE MEETING"
};
static const char *k_menu_hint[FINAL_CHOICE_COUNT] = {
    "The law, in full. It reaches Sloan.",
    "All true. None of it admissible.",
    "The Firm, gift-wrapped. Ask why."
};

const char *endings_menu_label(u8 fc)
{
    return fc < FINAL_CHOICE_COUNT ? k_menu_label[fc] : "";
}
const char *endings_menu_hint(u8 fc)
{
    return fc < FINAL_CHOICE_COUNT ? k_menu_hint[fc] : "";
}

/* --- The three endings --------------------------------------------------- */

static const char *k_title[FINAL_CHOICE_COUNT] = {
    "THE VERDICT", "THE FIRE", "THE QUIET ROOM"
};

/* Body paragraphs, 0-terminated.  Kept to ENDING_MAX_LINES lines each. */
static const char *k_body_verdict[] = {
    "THE CLERK READ FOR FORTY MINUTES.",
    "THE FIRM LOST ITS MIDDLE. THE CITY",
    "LOST A SUPERVISOR IT NEVER DESERVED.",
    "VALE CAUGHT A NOON FLIGHT, DISBARRED",
    "AND UNINDICTED, HIS HANDS QUITE FREE.",
    0
};
static const char *k_body_fire[] = {
    "ELEVEN DAYS OF FRONT PAGES.",
    "EVERY WORD TRUE. NONE ADMISSIBLE.",
    "EVERY CASE THE UNIT EVER BUILT",
    "UNRAVELLED WITH THE ROOT EXPOSED.",
    "THE MACHINE BECAME THE REFORM PANEL.",
    0
};
static const char *k_body_deal[] = {
    "THE CONVICTIONS WERE THE CLEANEST",
    "ANYONE HAD SEEN. THAT WAS THE TELL.",
    "THE UNIT GOT A BUDGET LINE. SLOAN",
    "RETIRED WITH HONOURS. THE REEL WENT",
    "INTO A BOX, IN A CAGE, IN A BASEMENT.",
    0
};

static const char **body_for(u8 fc)
{
    if (fc == FC_FIRE) return k_body_fire;
    if (fc == FC_DEAL) return k_body_deal;
    return k_body_verdict;
}

/* Personal codas: warm (high trust) and cold (low trust).  Ending C's coda
 * is the same line either way - the game's last held breath (doc 04 s6). */
static const char *k_coda_warm[FINAL_CHOICE_COUNT] = {
    "SPARROW: \"YOU TAUGHT ME THE JOB.\"",
    "SPARROW STAYED IN THE WRECKAGE.",
    "SPARROW: \"WHO RAN THE '68 WIRE?\""
};
static const char *k_coda_cold[FINAL_CHOICE_COUNT] = {
    "SPARROW TESTIFIED TO YOUR GRAY AREAS.",
    "IN SPRING, SPARROW LEAKS YOUR FILE.",
    "SPARROW: \"WHO RAN THE '68 WIRE?\""
};

/* --- Flag-gated road availability (the campaign's memory) ---------------- */

int endings_road_open(u8 fc)
{
    u8 f = g_campaign.cflags;
    if (fc == FC_FIRE) return (f & CF_REEL_SECURED) && (f & CF_PRESS_CONTACT);
    if (fc == FC_DEAL) return (f & CF_REEL_SECURED) != 0;
    return 1;                       /* FC_VERDICT: always a road out */
}

const char *endings_road_lock(u8 fc)
{
    u8 f = g_campaign.cflags;
    if (fc == FC_FIRE) {
        if (!(f & CF_REEL_SECURED))  return "NO REEL TO GIVE THE PRESS";
        if (!(f & CF_PRESS_CONTACT)) return "NO ONE AT THE BEACON OWES YOU";
    } else if (fc == FC_DEAL) {
        if (!(f & CF_REEL_SECURED))  return "NO REEL TO TRADE VALE";
    }
    return "";
}

/* A last flag-aware beat under the epilogue: whether the reel took Sloan down
 * with the rest (only the VERDICT road turns on it - doc 04 s6). */
const char *endings_epilogue_tag(void)
{
    if (s_choice != FC_VERDICT) return "";
    return (g_campaign.cflags & CF_REEL_SECURED)
         ? "THE REEL REACHED SLOAN. HE WENT TOO."
         : "SLOAN WAS NEVER IN IT. HE STAYED.";
}

/* The case's procedural standing, whatever road you took: a blown warrant
 * (Carini's night) costs counts; a trace left on the wire is attacked but the
 * chain can still hold.  Homes CF_CARINI_BURNED / CF_TRACE_LEFT in the ending
 * so no consequence is an orphan (doc 05). */
const char *endings_case_note(void)
{
    u8 f = g_campaign.cflags;
    if (f & CF_CARINI_BURNED) return "THE WARRANT CRACKED. COUNTS WALKED.";
    if (f & CF_TRACE_LEFT)    return "THE DEFENSE HIT THE CHAIN. IT HELD.";
    return "";
}

const char *endings_title_of(u8 fc)
{
    return fc < FINAL_CHOICE_COUNT ? k_title[fc] : "";
}

const char *endings_title(void)
{
    return k_title[s_choice];
}

const char *endings_line(u8 i)
{
    const char **b = body_for(s_choice);
    u8 n = 0;
    while (b[n]) n++;
    return i < n ? b[i] : 0;
}

const char *endings_coda(void)
{
    return endings_high_trust() ? k_coda_warm[s_choice] : k_coda_cold[s_choice];
}
