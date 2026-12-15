/*
 * commands.h - Player command issue and execution.
 *
 * PORTABLE.  Bridges the van UI (which arms a command + target) and the rookie
 * AI (which may obey/hesitate/refuse).  An issued command becomes the rookie's
 * active order; command_step advances it each tick until completion or abort.
 * The 10 commands match the brief's menu and TDD section A.
 */
#ifndef BW_COMMANDS_H
#define BW_COMMANDS_H

#include "blackwire.h"

/*
 * command_issue - the player commits command 'cmd' targeting tile (tx,ty).
 * Routes through the rookie's legality/sanity gate and obedience roll; on
 * acceptance it becomes the active order, on hesitation it is delayed, on
 * refusal it is dropped (with feedback).  For target-less commands (WAIT,
 * HIDE) the tile is ignored.
 */
void command_issue(u8 cmd, int tx, int ty);

/*
 * command_step - advance the rookie's active command by one tick (movement
 * progress, plant/photo timing, search rolls), completing or failing it and
 * producing evidence/log side effects.
 */
void command_step(void);

/*
 * command_route_reset - forget the current MOVE route (the doorway waypoint
 * and the no-progress timer).  Called when a new order is issued and when a
 * mission starts.
 */
void command_route_reset(void);

/*
 * command_available - TRUE if 'cmd' is selectable in the current context (e.g.
 * PLANT_BUG only with a bug in hand and inside an office; PHOTO only with LOS
 * to a subject).  Drives menu greying.
 */
int command_available(u8 cmd);
/* Pass a filed flag to include a previously photographed face in the viewfinder. */
Actor *command_photo_subject(int tx, int ty, int *filed);
u8 command_quick(int tx, int ty);
u8 command_progress(void);   /* 0..48 pixels, no division for untimed orders */

/*
 * command_name - short display label for a command (for the menu and log).
 */
const char *command_name(u8 cmd);

/*
 * command_risk - estimate the danger (0..255) of issuing 'cmd' at (tx,ty),
 * used by the obedience roll and by the rookie's refusal logic.
 */
u8 command_risk(u8 cmd, int tx, int ty);

/*
 * action_step - one tick of the direct-control emergency mode (GS_ACTION): the
 * joystick drives the rookie a tile at a time, fire dives to cover or grabs the
 * exit, and the world keeps simulating.  Clears GF_ACTION_MODE when the threat
 * breaks (steadying the rookie).  Entered on panic or CMD_RETREAT under fire
 * (TDD section 3).
 */
void action_step(const InputIntent *in);

#endif /* BW_COMMANDS_H */
