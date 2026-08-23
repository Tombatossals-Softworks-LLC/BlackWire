/*
 * exfil.c - Object exfiltration (PORTABLE).
 *
 * The 1968 box (doc 05, M09): an EV_REEL evidence item the agent must carry out,
 * not photograph.  Picking it up sets RKF_CARRYING (slow, no cover); carrying it
 * onto the exit captures it and completes its COLLECT.  Command-driven - the
 * SEARCH verb picks it up, the RETREAT-to-exit delivers it.
 */
#include "exfil.h"
#include "actors.h"
#include "evidence.h"
#include "mission.h"    /* objective_complete */

static u8 s_box_id;     /* evidence id of the carried object, ID_NONE = none */

void exfil_reset(void)
{
    s_box_id = ID_NONE;
    g_game.rookie.flags &= (u16)~RKF_CARRYING;
}

int exfil_carrying(void)
{
    return (g_game.rookie.flags & RKF_CARRYING) != 0;
}

/* An uncollected reel/box sitting in a given room. */
static Evidence *find_reel(u8 room)
{
    u8 i;
    for (i = 0; i < g_game.hdr.evidence_count; ++i) {
        Evidence *e = &g_game.evidence[i];
        if (e->type == EV_REEL && e->collected == COLL_HIDDEN &&
            e->source_room == room) {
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
    box = find_reel(rk->room);
    if (box == NULL) {
        return FALSE;
    }
    s_box_id = box->evidence_id;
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
        box->collected = COLL_CAPTURED;        /* out of the building = ours */
        box->chain_valid = 1;
        objective_complete(OBJ_COLLECT, box->evidence_id);
    }
    g_game.rookie.flags &= (u16)~RKF_CARRYING;
    s_box_id = ID_NONE;
    bw_radio("THE BOX IS OUT OF THE BUILDING. WE HAVE IT.");
    return TRUE;
}
