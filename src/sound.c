/*
 * sound.c - Noise propagation (PORTABLE).
 *
 * Cheap and deterministic: no RNG, no per-frame cost beyond a scan of the
 * actor table when a noise actually fires.  Loudness falls with distance, is
 * halved for a room boundary, and is docked by the listener room's ambient
 * mask; what survives is how much suspicion the hearer gains.
 */
#include "sound.h"
#include "actors.h"
#include "ai_guard.h"   /* guard_investigate */
#include "wire.h"       /* the van hears what the wire hears */
#include "tilemap.h"    /* tilemap_cell / MapCell */

void sound_reset(void)
{
    /* No decaying state yet; noise events resolve instantly. */
}

/* Room ambient mask: a loud room swallows quiet noises.  ambient_noise is a
 * 0..255 room field; scale it down to a few points of masking. */
static int room_mask(u8 room)
{
    if (room < MAX_ROOMS) {
        return g_game.rooms[room].ambient_noise / 48;   /* 0..~5 */
    }
    return 0;
}

int sound_heard_at(int sx, int sy, int lx, int ly, u8 loudness)
{
    int dx = sx - lx, dy = sy - ly;
    int dist = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);   /* manhattan */
    MapCell *sc = tilemap_cell(sx, sy);
    MapCell *lc = tilemap_cell(lx, ly);
    int heard = (int)loudness - dist / 2;
    if (sc != NULL && lc != NULL && sc->room != lc->room) {
        heard -= (heard + 1) / 2;                          /* a wall halves it */
    }
    if (lc != NULL) {
        heard -= room_mask(lc->room);                      /* the room hides it */
    }
    return heard;
}

void sound_emit(int tx, int ty, u8 loudness)
{
    Actor *best = NULL;
    int best_heard = 0;
    u8 i;

    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        int heard;
        if ((a->type != ACTOR_GUARD && a->type != ACTOR_CORRUPT_COP) ||
            a->state == ST_DEAD) {
            continue;
        }
        if (a->state == ST_CHASING || a->state == ST_ALERT) {
            continue;                       /* already hunting; nothing to add */
        }
        heard = sound_heard_at(tx, ty, a->tx, a->ty, loudness);
        if (heard <= 0) {
            continue;
        }
        /* Suspicion scales with how loud it reached him. */
        a->suspicion = (u8)BW_MIN(255, (int)a->suspicion + heard * 6);
        if (heard > best_heard) {
            best_heard = heard;
            best = a;
        }
    }

    /* A genuinely loud event (or one that pushed a guard over the edge) sends
     * the closest hearer to look at where it came from. */
    if (best != NULL &&
        (best_heard >= 4 || best->suspicion >= SEARCH_TRIGGER)) {
        guard_investigate(best, tx, ty);
    }

    /* The van hears what the wire hears: a noise made in a room with a live bug
     * reaches the handler even when the eye is elsewhere. */
    {
        MapCell *c = tilemap_cell(tx, ty);
        u8 ch;
        if (c != NULL) {
            for (ch = 0; ch < wire_channel_count(); ++ch) {
                const WireChannel *w = wire_channel(ch);
                if (w != NULL && w->state == WS_LIVE && w->room == c->room &&
                    loudness >= SND_CRATE) {
                    bw_log("Something moved near the wire.");
                    break;
                }
            }
        }
    }
}
