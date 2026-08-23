/*
 * door.c - Doors as gameplay (PORTABLE).
 *
 * A tiny per-mission table of doors with state.  Locked doors block until the
 * agent picks them (noisy, and slower the greener he is); wedged doors hold a
 * few seconds against a pursuer, who then routes around via the room graph.
 */
#include "door.h"
#include "sound.h"
#include "audio.h"      /* the player-facing lock/wedge/door sounds */

static Door s_door[MAX_DOORS];
static u8   s_count;

#define WEDGE_TICKS (10 * TICKS_PER_SEC)

void door_reset(void)
{
    s_count = 0;
}

void door_add(u8 tx, u8 ty, u8 state)
{
    if (s_count < MAX_DOORS) {
        s_door[s_count].tx = tx;
        s_door[s_count].ty = ty;
        s_door[s_count].state = state;
        s_door[s_count].pick = 0;
        s_door[s_count].timer = 0;
        s_count++;
    }
}

int door_load(const u8 *p, u32 len)
{
    u8 n, i;
    door_reset();
    if (p == NULL || len < 2) {
        return FALSE;
    }
    n = p[0];
    for (i = 0; i < n; ++i) {
        u32 off = (u32)(2 + i * 3);
        if (off + 3 > len) {
            break;
        }
        door_add(p[off], p[off + 1], p[off + 2]);
    }
    return TRUE;
}

Door *door_at(int tx, int ty)
{
    u8 i;
    for (i = 0; i < s_count; ++i) {
        if (s_door[i].tx == tx && s_door[i].ty == ty) {
            return &s_door[i];
        }
    }
    return NULL;
}

int door_blocks(int tx, int ty)
{
    Door *d = door_at(tx, ty);
    return d != NULL && (d->state == DOOR_LOCKED || d->state == DOOR_WEDGED);
}

int door_pick_step(int tx, int ty, u8 search)
{
    Door *d = door_at(tx, ty);
    int step;
    if (d == NULL || d->state != DOOR_LOCKED) {
        return FALSE;
    }
    /* A veteran springs it fast; a green hand rattles at it.  8..40/ tick. */
    step = 8 + (int)search / 8;
    d->pick = (u8)BW_MIN(255, (int)d->pick + step);
    if ((d->pick & 31) < step) {
        sound_emit(tx, ty, SND_PICK);          /* rattling the lock carries */
        audio_sfx(SFX_LOCKPICK);               /* the player hears the scrape */
    }
    if (d->pick >= 255) {
        d->state = DOOR_OPEN;
        sound_emit(tx, ty, SND_DOOR);          /* it gives with a clack */
        audio_sfx(SFX_DOOR_OPEN);
        return TRUE;
    }
    return FALSE;
}

int door_wedge_adjacent(int tx, int ty)
{
    static const s8 dx4[4] = { 0, 0, -1, 1 };
    static const s8 dy4[4] = { -1, 1, 0, 0 };
    int i;
    for (i = 0; i < 4; ++i) {
        Door *d = door_at(tx + dx4[i], ty + dy4[i]);
        if (d != NULL && d->state == DOOR_OPEN) {
            d->state = DOOR_WEDGED;
            d->timer = WEDGE_TICKS;
            sound_emit(d->tx, d->ty, SND_DOOR);
            audio_sfx(SFX_WEDGE);              /* the dull knock of the wedge */
            return TRUE;
        }
    }
    return FALSE;
}

void door_step(void)
{
    u8 i;
    for (i = 0; i < s_count; ++i) {
        if (s_door[i].state == DOOR_WEDGED && s_door[i].timer > 0) {
            s_door[i].timer--;
            if (s_door[i].timer == 0) {
                s_door[i].state = DOOR_OPEN;   /* the wedge pops out */
            }
        }
    }
}

u8 door_count(void)
{
    return s_count;
}
