# BLACK WIRE · The Cicero Tapes · V18

[Bootable Amiga disk](blackwire.adf) · [Field manual](../docs/screenshots/controls.png) · [Guía en español](../docs/AUDIT_V18.md)

The 880 KiB disk contains all ten missions, the game, graphics, music and
effects. Use a copy for play so the original stays clean.

## Start a case

1. Choose the Amiga 500 PAL profile with 1 MiB of RAM in your emulator.
2. Select your own Kickstart ROM. The tested setup used Kickstart 3.1.
3. Insert [blackwire.adf](blackwire.adf) in DF0 and boot. Look for **V18** beside the subtitle.
4. Use Return, left click or joystick fire to continue. At Case Files, use
   left and right to choose difficulty. **Patrol** gives more tape and
   reduces guard vision. Select Cermak and confirm to read the dossier.

Use a writable copy to save. Modes with saves also accept a case code.
Keep your existing saves and case codes when changing disks.

## Work the van

| To do this | Use these controls |
|---|---|
| Plan a route | Click a floor tile or a point on the radar. |
| Give a local order | Click Sparrow for a file or bug, or click a locked door from the next tile. |
| Get a photograph | Click a visible suspect in range or the camera feed. |
| Leave | Click the exit on the map or radar. |
| Use the panel | Click an order, or press Tab, then use arrows and Return. |
| Review objectives | F1 or the OBJECTIVES heading holds and resumes the watch. |
| Skip a quiet stretch | F2, the clock or the X4 button. A live voice or danger interrupts it. |
| Select a wire | Click C1 through C4, or press 1 through 4. |
| Record | Click REC or press Space. Wait for FILED, then stop to conserve tape. |
| Flag a phrase | M while recording the line. One bonus per phrase. |
| Survive a sweep | Select the threatened channel, press D promptly and restore it after the countdown. |
| When the van is spotted | Click HOLD or RELOCATE. Down or right mouse holds. Return or fire moves the van. |

The mouse uses port 1. Joystick users should press fire in port 2 once
before moving the stick. Button two toggles the order panel. In a chase,
use arrows, a stick or the mouse to steer Sparrow directly.

On Patrol and Detective, **C2 -00:15** means that a required intercept
starts on channel 2 in fifteen seconds. Fast watch drops out five seconds
before the cue at the latest. Switch channels and check the signal before
rolling. If the order drops when Sparrow dives for cover, send it again once
the guard clears. Finish the assignment before leaving. On the rescue, stay
on the exit until Deacon is through.

## Rebuild

Run `make test` and `make release` with the [Amiga toolchain](../docs/BUILD_AMIGA.md).
