/*
 * camera.c - The camera grid (PORTABLE).
 *
 * Fixed cameras are TF_SENSOR tiles.  Each tick, if the agent is operating in
 * the open (a photo, a plant, a search - or panicking) within a camera's range
 * and line of sight, and he was not already on that camera, it is an INCIDENT:
 * the alarm jumps, legal heat spikes, and the case is on the record.  A waiter
 * simply walking the service corridor is invisible to the mechanic.
 */
#include "camera.h"
#include "actors.h"
#include "tilemap.h"
#include "ai_guard.h"   /* alarm_raise */

#define CAMERA_RANGE  4     /* coverage radius, in tiles                       */
#define CAMERA_ALARM  70    /* an incident turns the room                      */
#define CAMERA_HEAT   25    /* ...and stains the case                          */

static u8 s_on_cam;         /* latched while in a camera's view, operating     */

void camera_reset(void)  { s_on_cam = 0; }
int  camera_on_cam(void) { return s_on_cam; }

/* Doing something a camera would flag as more than a waiter passing through. */
static int operating_openly(void)
{
    RookieState *rk = &g_game.rookie;
    u8 c = rk->active_cmd;
    if (rk->flags & RKF_HIDDEN) {
        return FALSE;                    /* tucked away: nothing to shoot */
    }
    if (rk->flags & RKF_PANIC) {
        return TRUE;                     /* a man losing it is on every camera */
    }
    return c == CMD_PHOTO || c == CMD_PLANT_BUG || c == CMD_SEARCH ||
           c == CMD_INTERROGATE || c == CMD_ARREST || c == CMD_USE_ITEM;
}

static void camera_incident(void)
{
    alarm_raise(CAMERA_ALARM);
    g_game.legal_heat =
        (u8)BW_MIN(METER_MAX, (int)g_game.legal_heat + CAMERA_HEAT);
    g_game.flags |= GF_TRACE_LEFT;       /* an incident is on the record */
    bw_radio("YOU'RE ON CAMERA. THAT'S AN INCIDENT.");
}

void camera_step(void)
{
    Actor *rk = actor_rookie();
    int seen = 0, dx, dy;

    if (rk != NULL && rk->state != ST_DEAD && operating_openly()) {
        for (dy = -CAMERA_RANGE; dy <= CAMERA_RANGE && !seen; ++dy) {
            for (dx = -CAMERA_RANGE; dx <= CAMERA_RANGE && !seen; ++dx) {
                int cx = rk->tx + dx, cy = rk->ty + dy;
                MapCell *c = tilemap_cell(cx, cy);
                if (c != NULL && (c->flags & TF_SENSOR) &&
                    tilemap_los(cx, cy, rk->tx, rk->ty)) {
                    seen = 1;
                }
            }
        }
    }

    if (seen && !s_on_cam) {
        camera_incident();               /* fire once on entry into view */
    }
    s_on_cam = (u8)seen;
}
