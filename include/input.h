/*
 * input.h - Input subsystem: mouse (port 1) + keyboard.
 *
 * PLATFORM FILE.  input.c is one of the four files permitted to touch Amiga
 * hardware (CIA registers, keymap).  Raw state is latched once per frame by
 * input_sample(); the 25 Hz game tick consumes one resolved InputIntent via
 * input_resolve().  Edge detection and one-shot key pulses live here so a
 * held, resent or half-lost key never auto-repeats or wedges a command.
 * See TDD section 12.
 */
#ifndef BW_INPUT_H
#define BW_INPUT_H

#include "blackwire.h"

/*
 * input_init - one-time setup: configure CIA port directions (Amiga) or open
 * the host event source (host build).  Call once at boot.
 */
void input_init(void);

/*
 * input_shutdown - release any input hardware/handles at exit.
 */
void input_shutdown(void);

/*
 * input_sample - latch raw device state and compute press edges.  Called once
 * per display frame. VBlank supplies the button edge latches.
 */
void input_sample(void);

/*
 * input_resolve - fold the latched raw state into a single InputIntent for
 * this game tick, clearing consumed edges.  Called at 25 Hz from the tick.
 */
void input_resolve(InputIntent *out);

/*
 * input_inject - queue one InputIntent to be returned by the next
 * input_resolve().  Host-only (used by the test harness and screenshot mode to
 * drive direct control without hardware); a no-op on the Amiga build.
 */
void input_inject(const InputIntent *in);

#ifdef TARGET_AMIGA
/* Keep a key pressed during a floppy read from skipping the next screen. */
void input_disk_busy(int busy);
#endif

/*
 * input_pointer_x/y - the on-screen pointer position in pixels (0..319 /
 * 0..255), accumulated 1:1 from the mouse counters.  Drives the hardware-
 * sprite pointer and the menus' hover selection (both targets; the host
 * build parks it centre-screen).
 */
int input_pointer_x(void);
int input_pointer_y(void);

#endif /* BW_INPUT_H */
