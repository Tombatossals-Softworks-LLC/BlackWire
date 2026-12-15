/*
 * escort.c - The rescue objective (PORTABLE).
 *
 * One actor per mission can be an ESCORTEE (Actor.inv_flags & ESCF_ESCORTEE):
 * held captive and safe until the agent reaches him, then freed to trail a step
 * behind.  On the exit tile his EXTRACT completes; caught in the open by a
 * hunter once loose, he dies and the rescue is lost.  No RNG - the mover and
 * the room threat are the only inputs.
 */
#include "escort.h"
#include "actors.h"
#include "tilemap.h"
#include "mission.h"    /* objective_complete */

static u8 s_lost;       /* the escortee was killed after being freed */

void escort_reset(void)
{
    s_lost = 0;
}

Actor *escort_find(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if (a->type != ACTOR_NONE && a->state != ST_DEAD &&
            (a->inv_flags & ESCF_ESCORTEE)) {
            return a;
        }
    }
    return NULL;
}

int escort_active(void) { return escort_find() != NULL; }
int escort_lost(void)   { return s_lost; }

int escort_freed(void)
{
    Actor *e = escort_find();
    return e != NULL && (e->inv_flags & ESCF_FREED);
}

/* An exit tile at (tx,ty) or one step off it (the door and its threshold). */
static int near_exit(int tx, int ty)
{
    static const s8 dx[5] = { 0, 0, 0, -1, 1 };
    static const s8 dy[5] = { 0, -1, 1, 0, 0 };
    int i;
    for (i = 0; i < 5; ++i) {
        MapCell *c = tilemap_cell(tx + dx[i], ty + dy[i]);
        if (c != NULL && (c->flags & TF_EXIT)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* A hunter (a guard or cop actively looking) on top of the loose informant. */
static int hunter_on(Actor *e)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        if ((a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP) &&
            (a->state == ST_CHASING || a->state == ST_ALERT) &&
            bw_dist2(a->tx, a->ty, e->tx, e->ty) <= 1) {
            return TRUE;
        }
    }
    return FALSE;
}

void escort_step(void)
{
    Actor *e = escort_find();
    Actor *rk = actor_rookie();
    int d;
    if (e == NULL || rk == NULL || rk->state == ST_DEAD) {
        return;
    }

    /* Captive: freed the moment the agent reaches him (and isn't tucked away). */
    if (!(e->inv_flags & ESCF_FREED)) {
        if (!(g_game.rookie.flags & RKF_HIDDEN) &&
            bw_dist2(rk->tx, rk->ty, e->tx, e->ty) <= 2) {
            e->inv_flags |= ESCF_FREED;
            actor_set_state(e, ST_IDLE);
            bw_radio("HE'S LOOSE. LEAD HIM TO THE DOOR.");
        }
        return;
    }

    /* Freed and brought to the door - his own step or a stride behind the agent
     * on the threshold: he's out. */
    if (near_exit(e->tx, e->ty) ||
        (near_exit(rk->tx, rk->ty) && bw_dist2(rk->tx, rk->ty, e->tx, e->ty) <= 4)) {
        objective_complete(OBJ_EXTRACT, e->id);
        e->inv_flags &= (u16)~ESCF_ESCORTEE;       /* out of play, safe */
        bw_log("He's out. DEACON's clear.");
        return;
    }

    /* Freed and a hunter has him: the rescue is lost. */
    if (hunter_on(e)) {
        actor_kill(e);
        s_lost = 1;
        bw_log("They got to him. DEACON's down.");
        return;
    }

    /* Otherwise trail the agent a step behind (never crowd his tile). */
    d = (rk->tx > e->tx ? rk->tx - e->tx : e->tx - rk->tx) +
        (rk->ty > e->ty ? rk->ty - e->ty : e->ty - rk->ty);
    if (d > 1) {
        actor_walk_toward(e, rk->tx, rk->ty);
    }
}
