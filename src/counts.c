/*
 * counts.c - The indictment: counts, elements, campaign case (PORTABLE).
 *
 * The counts model (Director's Cut doc 07).  Deterministic and data-driven:
 * a static table of count definitions says what evidence satisfies each WHO /
 * ACT / CORROBORATION slot, and ingest slots the night's captures in.  No RNG,
 * no hot path - it runs once per debrief and once per Case Board draw.
 */
#include "counts.h"

/* --- The indictment definition -------------------------------------------- *
 * Eight counts drawn from the Cicero case (docs/directors-cut/04_STORY_BIBLE).
 * Each role names the evidence that satisfies it: an EvidenceType and a tag
 * that must be present.  ETAG 0 means "any tag".  These are the matchers the
 * ingest walks; the actual evidence comes from whatever missions the player
 * runs, so a count fills combinatorially across the campaign.               */
typedef struct {
    u8 type;            /* required EvidenceType                             */
    u16 tag;            /* required ETAG_* (0 = any)                         */
} Matcher;

typedef struct {
    const char *title;
    Matcher role[COUNT_ROLES];   /* WHO, ACT, CORROBORATION                  */
} CountDef;

static const CountDef k_counts[NUM_COUNTS] = {
    { "BRIBERY / MALEC", {
        { EV_PHOTO,         ETAG_CORRUPTION },   /* a face at the meet       */
        { EV_BUG_RECORDING, ETAG_CORRUPTION },   /* the words on tape        */
        { EV_CASH_LEDGER,   ETAG_FINANCIAL  } }, /* the money, independently */
    },
    { "LAUNDERING", {
        { EV_CASH_LEDGER,   ETAG_FINANCIAL  },
        { EV_DOCUMENT,      0               },
        { EV_BUG_RECORDING, ETAG_FINANCIAL  } },
    },
    { "CONSPIRACY", {
        { EV_PHOTO,         0               },
        { EV_BUG_RECORDING, ETAG_CORRUPTION },
        { EV_WITNESS,       0               } },
    },
    { "OBSTRUCTION", {
        { EV_WITNESS,       0               },
        { EV_BUG_RECORDING, 0               },
        { EV_DOCUMENT,      0               } },
    },
    { "EXTORTION / SCAFIDI", {
        { EV_PHOTO,         0               },
        { EV_BUG_RECORDING, ETAG_VIOLENT    },
        { EV_WEAPON,        ETAG_VIOLENT    } },
    },
    { "CORRUPT POLICE", {
        { EV_PHOTO,         0               },
        { EV_BUG_RECORDING, 0               },
        { EV_PHONE_NUMBER,  0               } },
    },
    { "PATRONAGE / ROAN", {
        { EV_BUG_RECORDING, ETAG_CORRUPTION },
        { EV_DOCUMENT,      0               },
        { EV_WITNESS,       0               } },
    },
    { "RACKETEERING", {
        { EV_DOCUMENT,      ETAG_KEY        },
        { EV_BUG_RECORDING, ETAG_CORRUPTION },
        { EV_CASH_LEDGER,   ETAG_KEY        } },
    },
};

/* --- Ingest ---------------------------------------------------------------- */

/* Does evidence e satisfy matcher m? */
static int matches(const Evidence *e, const Matcher *m)
{
    if (e->type != m->type) {
        return FALSE;
    }
    if (m->tag != 0 && !(e->tags & m->tag)) {
        return FALSE;
    }
    return TRUE;
}

/* Try to place one captured evidence item into every slot it satisfies.
 * A better (higher-reliability, or truthful-over-poisoned) source displaces a
 * weaker one; CORROBORATION additionally must differ in type from the ACT. */
static void place(u8 mission_id, const Evidence *e)
{
    u8 c, role;
    u8 is_false = (u8)((e->tags & ETAG_FALSE) != 0);
    /* A contaminated (broken-chain) true item is worthless to a count, but a
     * fabricated one still poisons - the defense has to find it first. */
    if (!e->chain_valid && !is_false) {
        return;
    }
    for (c = 0; c < NUM_COUNTS; ++c) {
        Count *ct = &g_campaign.counts[c];
        for (role = 0; role < COUNT_ROLES; ++role) {
            CountElement *slot = &ct->elem[role];
            if (!matches(e, &k_counts[c].role[role])) {
                continue;
            }
            /* Independence: corroboration cannot be the same evidence type as
             * the act it is meant to confirm. */
            if (role == ROLE_CORROB &&
                ct->elem[ROLE_ACT].state == ELEM_FILLED &&
                ct->elem[ROLE_ACT].src_type == e->type) {
                continue;
            }
            /* Decide whether this source takes the slot:
             *  - an empty slot always takes it;
             *  - a truthful source cleans up a poisoned slot, or beats a
             *    weaker truthful one;
             *  - a fabricated source only lands on an empty slot (or a
             *    weaker fabricated one) - a true source already there wins. */
            {
                int take;
                if (slot->state == ELEM_EMPTY) {
                    take = TRUE;
                } else if (is_false) {
                    take = (slot->state == ELEM_FALSE &&
                            e->reliability > slot->reliability);
                } else {
                    take = (slot->state == ELEM_FALSE) ||
                           (slot->state == ELEM_FILLED &&
                            e->reliability > slot->reliability);
                }
                if (take) {
                    slot->state = (u8)(is_false ? ELEM_FALSE : ELEM_FILLED);
                    slot->reliability = e->reliability;
                    slot->src_type = e->type;
                    slot->src_mission = mission_id;
                }
            }
        }
    }
}

void counts_reset(void)
{
    u8 c, r;
    for (c = 0; c < NUM_COUNTS; ++c) {
        for (r = 0; r < COUNT_ROLES; ++r) {
            g_campaign.counts[c].elem[r].state = ELEM_EMPTY;
            g_campaign.counts[c].elem[r].reliability = 0;
            g_campaign.counts[c].elem[r].src_type = 0;
            g_campaign.counts[c].elem[r].src_mission = ID_NONE;
        }
    }
}

void counts_ingest_mission(u8 mission_id)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count && i < MAX_EVIDENCE; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->collected == COLL_CAPTURED || e->collected == COLL_LOGGED) {
            place(mission_id, e);
        }
    }
}

/* --- Status ---------------------------------------------------------------- */

u8 count_status(u8 i)
{
    const Count *ct;
    u8 filled = 0, r, has_false = 0;
    int sumrel = 0, avg, who, act;
    if (i >= NUM_COUNTS) {
        return VERDICT_DISMISSED;
    }
    ct = &g_campaign.counts[i];
    for (r = 0; r < COUNT_ROLES; ++r) {
        if (ct->elem[r].state == ELEM_FALSE) {
            has_false = 1;
        } else if (ct->elem[r].state == ELEM_FILLED) {
            filled++;
            sumrel += ct->elem[r].reliability;
        }
    }
    /* A poisoned element sinks the whole count - fabricated testimony is fatal.
     * So does the accumulation of misconduct (legal heat). */
    if (has_false || g_game.legal_heat >= 160) {
        return VERDICT_DISMISSED;
    }
    who = (ct->elem[ROLE_WHO].state == ELEM_FILLED);
    act = (ct->elem[ROLE_ACT].state == ELEM_FILLED);
    if (!who || !act) {
        return VERDICT_DISMISSED;          /* no charge without a who and an act */
    }
    avg = filled ? sumrel / filled : 0;
    if (filled >= 3 && avg >= 180) {
        return VERDICT_AIRTIGHT;           /* corroborated and clean            */
    }
    if (filled >= 3) {
        return VERDICT_SOLID;              /* corroborated, but not pristine     */
    }
    return VERDICT_WEAK;                    /* chargeable but uncorroborated       */
}

u8 counts_sustained(void)
{
    u8 i, n = 0;
    for (i = 0; i < NUM_COUNTS; ++i) {
        if (count_status(i) >= VERDICT_SOLID) {
            n++;
        }
    }
    return n;
}

int count_contradiction(u8 i)
{
    const Count *ct;
    u8 r, has_false = 0, has_true = 0;
    if (i >= NUM_COUNTS) {
        return FALSE;
    }
    ct = &g_campaign.counts[i];
    for (r = 0; r < COUNT_ROLES; ++r) {
        if (ct->elem[r].state == ELEM_FALSE) has_false = 1;
        else if (ct->elem[r].state == ELEM_FILLED) has_true = 1;
    }
    /* A forgery only "contradicts" when there is genuine evidence for it to
     * fight; a count that is nothing but a forgery is merely empty. */
    return has_false && has_true;
}

int counts_any_contradiction(void)
{
    u8 i;
    for (i = 0; i < NUM_COUNTS; ++i) {
        if (count_contradiction(i)) {
            return TRUE;
        }
    }
    return FALSE;
}

int count_withdraw_false(u8 i)
{
    Count *ct;
    u8 r, withdrew = 0;
    if (i >= NUM_COUNTS) {
        return FALSE;
    }
    ct = &g_campaign.counts[i];
    for (r = 0; r < COUNT_ROLES; ++r) {
        if (ct->elem[r].state == ELEM_FALSE) {
            ct->elem[r].state = ELEM_EMPTY;
            ct->elem[r].reliability = 0;
            ct->elem[r].src_type = 0;
            ct->elem[r].src_mission = ID_NONE;
            withdrew = 1;
        }
    }
    return withdrew;
}

u8 counts_campaign_verdict(void)
{
    u8 i, air = 0, solid = 0, weak = 0;
    for (i = 0; i < NUM_COUNTS; ++i) {
        u8 s = count_status(i);
        if (s == VERDICT_AIRTIGHT) air++;
        else if (s == VERDICT_SOLID) solid++;
        else if (s == VERDICT_WEAK) weak++;
    }
    if (air >= 3) return VERDICT_AIRTIGHT;
    if (air + solid >= 2) return VERDICT_SOLID;
    if (air + solid + weak >= 1) return VERDICT_WEAK;
    return VERDICT_DISMISSED;
}

/* --- Display --------------------------------------------------------------- */

const char *count_title(u8 i)
{
    return i < NUM_COUNTS ? k_counts[i].title : "?";
}

const char *count_role_name(u8 role)
{
    static const char *k[COUNT_ROLES] = { "WHO", "ACT", "CORROB" };
    return role < COUNT_ROLES ? k[role] : "?";
}

const char *count_elem_note(u8 i, u8 role)
{
    const CountElement *s;
    if (i >= NUM_COUNTS || role >= COUNT_ROLES) {
        return "--";
    }
    s = &g_campaign.counts[i].elem[role];
    switch (s->state) {
        case ELEM_FALSE:  return "(FABRICATED)";
        case ELEM_FILLED:
            if (s->reliability >= 200) return "(clear)";
            if (s->reliability >= 150) return "(solid)";
            if (s->reliability >= 100) return "(muffled)";
            return "(disputed)";
        default:          return "--";
    }
}

const char *counts_clerk_line(void)
{
    static char line[sizeof "THE STATE CAN SUSTAIN 0 COUNTS."];
    u8 n = counts_sustained();
    const char *tail;
    int p = 0;
    const char *pre = "THE STATE CAN SUSTAIN ";
    while (pre[p]) { line[p] = pre[p]; p++; }
    line[p++] = (char)('0' + (n % 10));
    tail = (n == 1) ? " COUNT." : " COUNTS.";
    { int q = 0; while (tail[q]) line[p++] = tail[q++]; }
    line[p] = 0;
    return line;
}
