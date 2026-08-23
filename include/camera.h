/*
 * camera.h - The camera grid (Director's Cut doc 05, M08).
 *
 * PORTABLE.  TF_SENSOR tiles are fixed cameras.  In a no-force op a camera that
 * catches the agent OPERATING (a photo, a plant, a search - not a waiter simply
 * walking through) is an INCIDENT: the alarm jumps, legal heat spikes, and the
 * night is on the record (GF_TRACE_LEFT - it fails a silent-op / no-trace
 * objective).  Just passing a camera in staff blend costs nothing.  No RNG.
 */
#ifndef BW_CAMERA_H
#define BW_CAMERA_H

#include "blackwire.h"

/* camera_reset - clear the on-camera latch (call at mission start). */
void camera_reset(void);

/*
 * camera_step - one tick: if the agent is operating openly within a camera's
 * coverage (range + line of sight), and he was not already in view, log an
 * incident.  Cheap: only scans a small window around the agent, and only while
 * he is doing something a camera would flag.
 */
void camera_step(void);

/* camera_on_cam - non-zero while the agent is currently caught operating on a
 * camera (UI / tests). */
int camera_on_cam(void);

#endif /* BW_CAMERA_H */
