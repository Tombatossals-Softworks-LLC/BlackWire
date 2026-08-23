# BLACK WIRE — test disk

`blackwire.adf` here is a **bootable 880 KB Amiga disk image**, rebuilt on every
commit so you can try the latest build. It contains the game executable, all 12
compiled mission BWADs, the menu SFX bank + music module, and an
`S/startup-sequence` that launches the game.

## Run it

You need an emulator and a **Kickstart ROM you own** (not distributed here —
it's Commodore's copyright).

**FS-UAE**
1. New configuration → Amiga model **A500** (or A500+), **1 MB** (512 KB chip +
   512 KB slow).
2. Kickstart: your own 1.3 (or 2.0+) ROM.
3. Floppy drive DF0: → `release/blackwire.adf`.
4. Start. It boots straight into the game.

**WinUAE**: Quickstart → A500, 1 MB; set the Kickstart ROM; insert
`blackwire.adf` in DF0:; Start.

## Controls

- **Joystick in port 2** + keyboard.
- Title / case-files / briefing: **fire** confirms, **up/down** move the cursor.
- In the van: move the selection, issue orders from the menu; the direct-control
  emergency mode takes the joystick when the rookie panics.

## Rebuild it yourself

```sh
make release      # cross-compile (vbcc) + pack -> release/blackwire.adf
```

See [`../docs/BUILD_AMIGA.md`](../docs/BUILD_AMIGA.md) for the toolchain.
