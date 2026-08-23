# ptplayer (bundled)

BLACK WIRE plays its ProTracker MOD music and 8-bit SFX through **ptplayer**,
Frank Wille's ProTracker replay routine. Version 6.4 is **bundled here** — the
author released it into the **public domain worldwide** (see [`license`](license)
and the header of [`ptplayer.asm`](ptplayer.asm)), so it ships with the repo and
audio builds out of the box.

```
ptplayer.asm      the replayer (assembled by vasm)
ptplayer.h        the C interface reference (register-arg calling convention)
ptplayer.readme   Frank Wille's documentation
license           the public-domain dedication
```

## How it's wired

`make amiga` detects `ptplayer.asm`, assembles it with vasm, and links it with
`-DHAVE_PTPLAYER`. Without those defines the Amiga build still links (audio
silent); the host build never needs ptplayer.

`src/audio.c` binds ptplayer's register-argument entry points with vbcc `__reg()`
prototypes verified against `ptplayer.h` 6.4 — `mt_install` / `mt_remove` /
`mt_init` / `mt_end` / `mt_mastervol` / `mt_playfx` and the `mt_Enable` flag.
Music runs from ptplayer's CIA-B interrupt (channels 0–2); one-shot SFX play via
`mt_playfx` on a best-available channel, read from the mission's SFX bank (which
the loader copies to CHIP RAM). See `docs/01_TECHNICAL_DESIGN.md` §14 and
`docs/04_ASSETS.md` §§7–8.

## Licensing note

ptplayer is public domain and independent of this project's MIT licence; keep
the `license` file alongside these sources.
