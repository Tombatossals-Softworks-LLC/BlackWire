/*
 * evidence.c - Evidence capture, chain of custody, scoring, verdict (PORTABLE).
 *
 * "Win the mission, lose the case" lives here.  Records are loaded per mission;
 * captures mark them collected and compute chain validity from the legal
 * context; the debrief verdict is valid legal weight minus accumulated legal
 * heat (TDD section 11).  All integer; no per-frame cost beyond a short scan.
 */
#include "evidence.h"
#include "tilemap.h"
#include "renderer.h"
#include "combat.h"
#include "mission.h"    /* warrant_valid - the legality window (doc 05 M06) */

/* --- Tuning (verdict thresholds, on a 0..255-ish scaled score) ------------ */
#define VERDICT_WEAK_AT      40
#define VERDICT_SOLID_AT    110
#define VERDICT_AIRTIGHT_AT 200
#define HEAT_INVALIDATES    160   /* legal_heat above this can void evidence  */
#define ILLEGAL_HEAT         45   /* a seizure outside the warrant burns hot  */

void evidence_init(void)
{
    u8 i;
    /* Records themselves are filled by the mission loader; here we just ensure
     * each carries its own index as an id and clear transient timestamps for
     * items that start hidden. */
    for (i = 0; i < MAX_EVIDENCE; ++i) {
        Evidence *e = &g_game.evidence[i];
        e->evidence_id = i;
        if (e->collected == COLL_HIDDEN) {
            e->collected_tick_hi = 0;
            e->collected_tick_lo = 0;
        }
    }
}

Evidence *evidence_get(u8 id)
{
    if (id >= MAX_EVIDENCE || id >= g_game.hdr.evidence_count) {
        return NULL;
    }
    return &g_game.evidence[id];
}

Evidence *evidence_find_in_room(u8 room)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->source_room == room && e->collected == COLL_HIDDEN &&
            !(e->tags & ETAG_LOCKED)) {          /* sealed until unlocked */
            return e;
        }
    }
    return NULL;
}

Evidence *evidence_at(int tx, int ty)
{
    MapCell *c = tilemap_cell(tx, ty);
    u8 i;
    if (c == NULL || !(c->flags & TF_EVIDENCE)) return NULL;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->source_room != c->room || e->collected != COLL_HIDDEN ||
            (e->tags & ETAG_LOCKED)) continue;
        if (e->anchored) {
            if (e->tx == tx && e->ty == ty) return e;
        } else if (e->type != EV_PHOTO && e->type != EV_BUG_RECORDING &&
                   e->type != EV_WITNESS && e->type != EV_AUDIO) {
            return e;  /* room-only physical items in pre-V16 BWADs */
        }
    }
    return NULL;
}

void evidence_clear_tile(int tx, int ty)
{
    MapCell *c = tilemap_cell(tx, ty);
    if (c != NULL && (c->flags & TF_EVIDENCE)) {
        c->flags &= (u8)~(TF_EVIDENCE | TF_INTERACT);
        c->tile = 4;
        render_radar_invalidate();
    }
}

Evidence *evidence_capture(u8 type, u8 source_actor, u8 room, u8 chain_valid)
{
    Evidence *e = NULL;
    u8 i;

    /* Prefer an authored hidden record of this type in this room. */
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *cand = &g_game.evidence[i];
        if (cand->collected == COLL_HIDDEN && cand->type == type &&
            !(cand->tags & ETAG_LOCKED) &&       /* sealed until unlocked */
            (cand->source_room == room || cand->source_room == ID_NONE)) {
            e = cand;
            break;
        }
    }
    /* Otherwise append a generated record (e.g. an opportunistic photo) if the
     * table has room. */
    if (e == NULL && g_game.hdr.evidence_count < MAX_EVIDENCE) {
        e = &g_game.evidence[g_game.hdr.evidence_count];
        e->evidence_id = g_game.hdr.evidence_count;
        e->type = type;
        e->anchored = 0;
        e->collected = COLL_HIDDEN;
        e->mission_id = (u8)g_game.hdr.rng_seed; /* cheap mission tag */
        e->source_room = room;
        e->tags = 0;
        /* Default legal weight by type; designers override via authored data. */
        switch (type) {
            case EV_PHOTO:        e->legal_value = 150; e->reliability = 200; break;
            case EV_BUG_RECORDING:e->legal_value = 170; e->reliability = 170;
                                  e->tags = ETAG_CORRUPTION; break;
            case EV_CASH_LEDGER:  e->legal_value = 200; e->reliability = 180;
                                  e->tags = ETAG_KEY | ETAG_FINANCIAL; break;
            default:              e->legal_value = 120; e->reliability = 150; break;
        }
        e->risk = (u8)(g_game.alarm);
        g_game.hdr.evidence_count++;
    }
    return evidence_take(e, source_actor, chain_valid);
}

Evidence *evidence_take(Evidence *e, u8 source_actor, u8 chain_valid)
{
    if (e == NULL || e->collected != COLL_HIDDEN || (e->tags & ETAG_LOCKED))
        return NULL;

    /* An illegal seizure: the warrant has lapsed, or the item was never under it
     * (fruit of the poisoned tree, doc 05 M06).  It still lands - and it is
     * still usable at the board - but its chain is void and it burns hot. */
    {
        int unwarranted = (e->tags & ETAG_UNWARRANTED) != 0;
        int illegal = unwarranted || !warrant_valid();

        /* Chain validity = caller's legality AND no legal-heat override AND no
         * gunfire has tainted the scene AND the seizure was lawful. */
        e->source_actor = source_actor;
        e->chain_valid = (u8)(chain_valid && g_game.legal_heat < HEAT_INVALIDATES &&
                              !combat_case_poisoned() && !illegal);
        e->collected = COLL_CAPTURED;
        e->collected_tick_hi = (u8)(g_game.mission_clock >> 8);
        e->collected_tick_lo = (u8)(g_game.mission_clock & 0xFF);

        /* A messy capture (watched) or an illegal one raises legal heat - the
         * illegal grab far more, and it burns Carini's future warrants too. */
        if (illegal) {
            g_game.legal_heat =
                (u8)BW_MIN(METER_MAX, (int)g_game.legal_heat + ILLEGAL_HEAT);
            bw_log(unwarranted ? "Fruit of the poisoned tree. It'll cost us."
                               : "Past the warrant. That's a burglary now.");
        } else if (!chain_valid && g_game.legal_heat < METER_MAX) {
            g_game.legal_heat += BW_MIN(METER_MAX - g_game.legal_heat, (u8)20);
        }
    }
    return e;
}

void evidence_spoil_at(int tx, int ty)
{
    Evidence *e = evidence_at(tx, ty);
    if (e != NULL) {
        e->collected = COLL_SPOILED;
        evidence_clear_tile(tx, ty);
        bw_log("Records destroyed. That's gone for good.");
    }
}

void evidence_recompute_chain(void)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->collected == COLL_CAPTURED || e->collected == COLL_LOGGED) {
            if (g_game.legal_heat >= HEAT_INVALIDATES) {
                e->chain_valid = 0;             /* tainted by misconduct */
            }
        }
    }
}

u16 evidence_total_score(void)
{
    u32 sum = 0;
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if ((e->collected == COLL_CAPTURED || e->collected == COLL_LOGGED) &&
            e->chain_valid) {
            sum += ((u32)e->legal_value * (u32)e->reliability) / 255u;
        }
    }
    /* Mirror a clamped version into the status-bar meter. */
    g_game.evidence_score = (u8)BW_MIN(sum, (u32)METER_MAX);
    return (u16)BW_MIN(sum, (u32)0xFFFF);
}

int evidence_key_lost(void)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if ((e->tags & ETAG_KEY) && e->collected == COLL_SPOILED) {
            return TRUE;
        }
    }
    return FALSE;
}

const char *evidence_type_name(u8 type)
{
    static const char *k[EV_TYPE_COUNT] = {
        "PHOTO", "AUDIO", "DOCUMENT", "BUG TAPE", "WITNESS",
        "SERIAL", "PHONE", "LEDGER", "WEAPON"
    };
    return type < EV_TYPE_COUNT ? k[type] : "?";
}

const char *verdict_name(u8 verdict)
{
    static const char *k[4] = { "DISMISSED", "WEAK", "SOLID", "AIRTIGHT" };
    return verdict < 4 ? k[verdict] : "?";
}

u8 evidence_verdict(void)
{
    /* Valid evidence weight, then dock accumulated legal heat. */
    int score = (int)evidence_total_score();
    score -= g_game.legal_heat;
    if (score < 0) {
        score = 0;
    }
    if (score >= VERDICT_AIRTIGHT_AT) {
        return VERDICT_AIRTIGHT;
    }
    if (score >= VERDICT_SOLID_AT) {
        return VERDICT_SOLID;
    }
    if (score >= VERDICT_WEAK_AT) {
        return VERDICT_WEAK;
    }
    return VERDICT_DISMISSED;
}
