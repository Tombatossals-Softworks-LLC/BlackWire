/*
 * exfil.c - Object exfiltration (PORTABLE).
 *
 * The 1968 box (doc 05, M09): an EV_REEL evidence item the agent must carry out,
 * not photograph.  Picking it up sets RKF_CARRYING (slow, no cover); carrying it
 * onto the exit captures it and completes its COLLECT.  Command-driven - the
 * SEARCH verb picks it up, the RETREAT-to-exit delivers it.
 */
#include "exfil.h"
#include "escort.h"
#include "tilemap.h"
#include "actors.h"
#include "evidence.h"
#include "mission.h"    /* objective_complete */

static u8 s_box_id;     /* evidence id of the carried object, ID_NONE = none */

static u8 s_waiting;

void exfil_reset(void)
{
    s_waiting = 0;
    s_box_id = ID_NONE;
    g_game.rookie.flags &= (u16)~RKF_CARRYING;
}

int exfil_carrying(void)
{
    return (g_game.rookie.flags & RKF_CARRYING) != 0;
}

/* An uncollected reel/box sitting in a given room. */
static Evidence *find_reel(const Actor *rk)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->type == EV_REEL && e->collected == COLL_HIDDEN &&
            e->source_room == rk->room && !(e->tags & ETAG_LOCKED) &&
            (!e->anchored || (e->tx == rk->tx && e->ty == rk->ty))) {
            return e;
        }
    }
    return NULL;
}

int exfil_try_pickup(void)
{
    Actor *rk = actor_rookie();
    Evidence *box;
    if (rk == NULL || exfil_carrying()) {
        return FALSE;
    }
    box = find_reel(rk);
    if (box == NULL) {
        return FALSE;
    }
    s_box_id = box->evidence_id;
    evidence_clear_tile(rk->tx, rk->ty);
    g_game.rookie.flags |= RKF_CARRYING;
    g_game.rookie.flags &= (u16)~RKF_HIDDEN;   /* no tucking in cover with it */
    bw_log("Got the box. It's heavy - and you can't hide with it.");
    return TRUE;
}

int exfil_try_deliver(void)
{
    Evidence *box;
    if (!exfil_carrying() || s_box_id == ID_NONE) {
        return FALSE;
    }
    box = evidence_get(s_box_id);
    if (box != NULL) {
        evidence_take(box, ID_NONE, 1);
        objective_complete(OBJ_COLLECT, box->evidence_id);
    }
    g_game.rookie.flags &= (u16)~RKF_CARRYING;
    s_box_id = ID_NONE;
    bw_radio("THE BOX IS OUT OF THE BUILDING. WE HAVE IT.");
    return TRUE;
}

/* Both the radio and direct control use the same exit gate. Deliver the
 * reel first, as delivery itself satisfies the collection order on M09. */
void exfil_request(void)
{
    u8 i;
    s_waiting = 0;
    exfil_try_deliver();
    for (i = 0; i < g_game.hdr.objective_count; ++i) {
        const Objective *o = &g_game.objectives[i];
        if (!(o->flags & OF_REQUIRED) || o->state == 1 ||
            o->type == OBJ_AVOID_ALARM) continue;
        if (o->type == OBJ_EXTRACT &&
            (o->param_a == g_game.rookie_id || o->param_a == ID_NONE)) continue;
        if (o->type == OBJ_EXTRACT && escort_freed()) {
            s_waiting = 1;
            bw_radio("WAITING FOR DEACON.");
        } else {
            bw_radio(o->type == OBJ_EXTRACT ? "BRING DEACON TO X." :
                                             "JOB OPEN. RETURN TO X.");
        }
        return;
    }
    objective_complete(OBJ_EXTRACT, g_game.rookie_id);
    bw_log("Rookie is out. Good work.");
}

/* The escort can reach the threshold a few strides later. Leaving X
 * cancels the request, even when the two are still close together. */
void exfil_step(void)
{
    Actor *r;
    MapCell *c;
    if (!s_waiting) return;
    r = actor_rookie();
    c = r ? tilemap_cell(r->tx, r->ty) : NULL;
    if (!c || !(c->flags & TF_EXIT) || r->state == ST_DEAD)
        s_waiting = 0;
    else if (!escort_active())
        exfil_request();
}
