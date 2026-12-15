/*
 * ui_van.h - The surveillance van: command UI, monitor composition, event log.
 *
 * PARTLY PLATFORM.  ui_van.c composes the four monitor zones and the command
 * menu by calling renderer primitives, and owns the MON 4 event-log ring
 * buffer.  Selection/menu logic is portable; only the calls into renderer.c
 * touch hardware indirectly.  Screen layout matches TDD section 4.
 */
#ifndef BW_UI_VAN_H
#define BW_UI_VAN_H

#include "blackwire.h"

/* --- Lifecycle ----------------------------------------------------------- */

/*
 * van_init - reset the van UI: clear the log ring buffer, default the menu
 * cursor and map selection.  Called at mission start.
 */
void van_init(void);

/*
 * van_enter - (re)paint the static van chrome and full panels when entering
 * GS_VAN (e.g. from briefing or returning from action mode).
 */
void van_enter(void);

/* --- Per-tick & render --------------------------------------------------- */

/*
 * van_update - consume one InputIntent: move the map selection cursor, move the
 * command-menu cursor, arm/confirm a command (issuing it via commands.c), cycle
 * monitor focus, and accept/dismiss rookie suggestions.
 */
void van_update(const InputIntent *in);

/*
 * van_render - compose the whole van screen for this frame by invoking the
 * renderer's per-zone draws (map viewport, BOBs, camera, vitals, log, status,
 * menu).  Only dirty zones actually touch the framebuffer.
 */
void van_render(void);

/* --- Event log (MON 4) --------------------------------------------------- */

/*
 * van_log - push a line into the MON 4 ring buffer (scrolls up).  bw_log()
 * forwards here; call either.  Lines are clipped to LOG_LINE_CHARS.
 */
void van_log(const char *line);

/*
 * van_log_line - read back log row 'row' (0 = oldest visible) for the renderer.
 * Returns "" for empty rows.
 */
const char *van_log_line(u8 row);

/*
 * van_radio - feed a line to the wire ticker: it types out character by
 * character over the map viewport with soft blips, holds, then clears.
 * (The caller is expected to have logged it too - see bw_radio.)
 */
void van_radio(const char *line);

/*
 * van_ticker_step - advance the ticker one animation step (called per logic
 * frame).  Exposed so the host self-test can drive the typing determinist-
 * ically.
 */
void van_ticker_step(void);

/*
 * van_ticker_line - the currently visible (typed) prefix, or "" when idle.
 */
const char *van_ticker_line(void);

/*
 * van_wrap_take - how many characters of 's' fit in 'width', broken on a word
 * boundary where one exists.  '*skip' receives how far to advance afterwards
 * (the take plus a consumed break space).  Shared by the event log and the
 * radio ticker so neither ever truncates a sentence mid-word.
 */
u8 van_wrap_take(const char *s, u8 width, u8 *skip);

#endif /* BW_UI_VAN_H */
