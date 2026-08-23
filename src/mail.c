/* =========================================================================
 * mail.c - the wire-room drawer (PORTABLE).  See mail.h.
 *
 * All copy is period-Chicago 1988 and keyed to the ten-op arc: the persistent
 * Cermak machine that pays through the middle of the campaign (doc 05), Adler
 * fishing at the Beacon, Sloan's fourth-floor memos, Carini's warrant, and the
 * 1968 reel surfacing before the finale.  Lines are kept <= ~34 chars so the
 * renderer can lay them out without clipping.
 * ========================================================================= */
#include "mail.h"
#include "counts.h"

/* The whole drawer, authored in delivery order (ascending `after`).  Every
 * item is referenced by the fiction of a later op or an ending - no orphan
 * intercepts (doc 05). */
static const MailItem k_mail[] = {
    /* --- after M01, Cermak ------------------------------------------------ */
    { MAIL_INTERCEPT, 1, 0, 3, "CH: CERMAK DOCK",
      { "SMALL TALK ALL NIGHT. THE COURIER",
        "ASKED IF THE OLD MAN IS NERVOUS.",
        "SOMEONE SAID: NOT YET." }, 0, 0 },
    { MAIL_CLIPPING, 2, 0, 3, "R. ADLER, THE BEACON",
      { "CITY DESK, 3 INCHES: AUDIT STALLS",
        "AT WARD OFFICE. SHE KNOWS SOMETHING",
        "AND SHE IS FISHING FOR A SOURCE." }, 0, 0 },
    /* --- after M03, Municipal Records ------------------------------------- */
    { MAIL_MEMO, 3, 0, 3, "SLOAN, 4TH FLOOR",
      { "GOOD WORK ON THE FILES. KEEP IT",
        "CLEAN - THE ONES WE WANT HAVE",
        "LAWYERS WHO READ CHAIN OF CUSTODY." }, 0, 0 },
    /* --- after M04, the Union Man ----------------------------------------- */
    { MAIL_INTERCEPT, 4, 0, 3, "CH: LOCAL 704",
      { "THE UNION MAN, TO HIS WIFE:",
        "IF THEY PLAY THE TAPE I'M FINISHED",
        "EITHER WAY. HE KNOWS HE IS WIRED." }, 0, 0 },
    /* A trace left on any op opens an Internal Affairs file - it follows you
     * for the rest of the campaign (need CF_TRACE_LEFT). */
    { MAIL_MEMO, 4, 0, 3, "INTERNAL REVIEW",
      { "A TRACE ON YOUR WIRE WENT INTO A",
        "FILE. IA IS WATCHING YOU NOW.",
        "GHOST THE REST OR THEY STAY ON YOU." },
      CF_TRACE_LEFT, 0 },
    /* --- after M05, Kedzie: the persistent Cermak bug finally pays out ----- */
    { MAIL_INTERCEPT, 5, 0, 3, "CH: CERMAK (RELAY)",
      { "THE MACHINE FROM THE DOCK STILL",
        "PAYS OUT: A NAME, KEDZIE, TUESDAY.",
        "THE OLD BUG OUTLIVED THE ROOM." }, 0, 0 },
    /* --- after M06, Carini's Basement: the memo forks on the warrant ------ */
    { MAIL_MEMO, 6, 0, 3, "A.D.A. CARINI",           /* warrant intact */
      { "THE WARRANT HELD. BARELY. ONE MORE",
        "TRACE AND THE JUDGE WALKS AWAY.",
        "GET ME VALE'S VOICE, NOT HIS SHADOW." },
      0, CF_CARINI_BURNED },
    { MAIL_MEMO, 6, 0, 3, "A.D.A. CARINI",           /* warrant blown */
      { "THE WARRANT CRACKED. THE DEFENSE",
        "HAS THE TRACE. HALF OF WHAT WE",
        "BUILT WALKS IN THE MORNING." },
      CF_CARINI_BURNED, 0 },
    /* --- after M07, the Packinghouse: Adler sets up the press road -------- */
    { MAIL_CLIPPING, 7, 0, 3, "R. ADLER, THE BEACON",
      { "WITNESS RESURFACES - PAGE ONE.",
        "SHE WILL RUN THE WHOLE THING IF",
        "SOMEONE HANDS HER THE REELS." }, 0, 0 },
    /* --- after M08, strong case: the DA leans in -------------------------- */
    { MAIL_MEMO, 8, VERDICT_SOLID, 3, "SLOAN, 4TH FLOOR",
      { "THE DA IS SMILING. DON'T LET UP.",
        "TWO MORE NIGHTS AND WE CAN INDICT",
        "THE WHOLE MIDDLE OF THE FIRM." }, 0, 0 },
    /* --- after M08, thin case: the file is bleeding out ------------------- */
    { MAIL_MEMO, 8, VERDICT_DISMISSED, VERDICT_WEAK, "SLOAN, 4TH FLOOR",
      { "THE FILE IS THINNING. HALF OF IT",
        "WON'T SURVIVE A GOOD LAWYER.",
        "WE NEED VALE ON TAPE, OR WE FOLD." }, 0, 0 },
    /* --- after M09, Lower Wacker: the 1968 reel is logged ----------------- */
    { MAIL_INTERCEPT, 9, 0, 3, "EVIDENCE LOCKER",
      { "REEL, 1968, MAGNETIC, DEGRADED.",
        "CHAIN LOGGED. NOBODY WILL SAY",
        "WHOSE VOICE IS THE FIRST MINUTE." }, 0, 0 },
    /* --- after M09: the eve of the finale -------------------------------- */
    { MAIL_MEMO, 9, 0, 3, "SLOAN, 4TH FLOOR",
      { "TOMORROW IS THE QUIET ROOMS.",
        "WHATEVER VALE OFFERS IN THERE -",
        "AND HE WILL - THE CHOICE IS YOURS." }, 0, 0 }
};
#define MAIL_TOTAL ((u8)(sizeof(k_mail) / sizeof(k_mail[0])))

/* Delivered set, newest first (indices into k_mail, reversed). */
static u8 s_deliv[MAIL_TOTAL];
static u8 s_deliv_n;

void mail_refresh(void)
{
    u8 completed = 0, i, v, cf = g_campaign.cflags;
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        if (g_campaign.results[i] != 0) completed++;   /* played -> completed */
    v = counts_campaign_verdict();
    s_deliv_n = 0;
    /* Walk newest-to-oldest so the drawer reads latest on top. */
    for (i = MAIL_TOTAL; i > 0; --i) {
        const MailItem *m = &k_mail[i - 1];
        if (m->after <= completed && v >= m->vmin && v <= m->vmax &&
            (cf & m->need) == m->need && (cf & m->deny) == 0)
            s_deliv[s_deliv_n++] = (u8)(i - 1);
    }
}

u8 mail_count(void) { return s_deliv_n; }

const MailItem *mail_get(u8 i)
{
    return i < s_deliv_n ? &k_mail[s_deliv[i]] : 0;
}

const char *mail_kind_label(u8 kind)
{
    return kind == MAIL_CLIPPING ? "CLIPPING" :
           kind == MAIL_MEMO     ? "MEMO"     : "INTERCEPT";
}
