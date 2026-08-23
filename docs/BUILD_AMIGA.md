# Building BLACK WIRE for the Amiga (verified)

This is the **verified, reproducible** cross-build recipe. Following it produces
a real AmigaOS hunk executable and a bootable ADF from a plain Linux host — no
Amiga hardware required to *build*.

> **Status:** the Amiga target **compiles (0 errors), links to a valid hunk
> executable, and packages into a bootable 880 KB ADF.** The **renderer is
> real** — a shared portable *planar* rasterizer (4-bitplane draws) with a real
> copper display, double buffering, and OS view takeover on Amiga; the same
> code runs on the host and is verified pixel-for-pixel via PNG. What this
> repo's CI host cannot do is *run* the disk: that needs a Kickstart ROM
> (copyrighted, user-supplied) in FS-UAE/WinUAE. Remaining Amiga-only work:
> drop in ptplayer for audio, and swap the CPU planar fills for blitter ops
> (an optimisation — the tile path is already word-copy fast).

---

## 1. One-shot toolchain setup

```sh
sudo apt-get install -y gcc make curl lhasa      # build deps (Debian/Ubuntu)
./tools/setup-amiga-toolchain.sh                 # builds vbcc+vasm+vlink, fetches config+NDK
```

The script downloads and builds from source, then prints the environment to
set. It assembles, under `$HOME/amiga/vbcc` by default:

- **vbcc** (`vbccm68k`, `vc` driver) — built from `www.ibaug.de/vbcc`.
- **vasm** (`vasmm68k_mot`) and **vlink** — built from `sun.hasenbraten.de`.
- the **aos68k** target config + vbcc libraries (`vc.lib`, `startup.o`) and
  vbcc's `proto/`, `inline/`, std-C headers — from `phoenix.owl.de`.
- the **NDK 3.2** base includes (`exec/`, `hardware/`, `dos/`, `graphics/`, …)
  — from Aminet (`dev/misc/NDK3.2.lha`).
- a unix-path `config/aos68k` that replaces the Amiga `vincludeos3:` /
  `vlibos3:` assigns with real `-I`/`-L` paths (including the NDK).

Then, as the script instructs:

```sh
export VBCC="$HOME/amiga/vbcc"
export PATH="$VBCC/bin:$PATH"
```

## 2. Build

```sh
make amiga        # -> build/blackwire   (AmigaOS hunk executable, ~29 KB)
make adf          # -> build/blackwire.adf (bootable; needs: pip install amitools)
```

`make amiga` runs `vc +aos68k -cpu=68000 -O2 -c99 -Iinclude -DTARGET_AMIGA` over
all of `src/`. `make adf` writes a standard AmigaDOS bootblock, an
`S/startup-sequence` that runs `blackwire`, the executable, and the compiled
mission BWADs at the disk root (the loader's `""` search path finds them).

Verify:

```sh
file build/blackwire       # AmigaOS loadseg()ble executable/binary
file build/blackwire.adf   # Amiga FFS disk (DD 880 KiB) ... bootable AmigaDOS 3.0
xdftool build/blackwire.adf list
```

## 3. Run (needs your own Kickstart)

1. Install **FS-UAE** (or WinUAE).
2. Provide a **Kickstart 1.3/2.0/3.x ROM** — this is copyrighted; dump it from
   your own machine or buy Amiga Forever. It is *not* included here.
3. Configure an **A500, 1 MB (512 chip + 512 slow)**, and mount
   `build/blackwire.adf` in DF0:.
4. Boot. AmigaDOS runs the startup-sequence and launches the game.

## 4. ptplayer (bundled — music/SFX)

ptplayer 6.4 (Frank Wille, public domain) is **bundled** at
`tools/ptplayer/ptplayer.asm`, so `make amiga` automatically assembles it with
vasm and links it with `-DHAVE_PTPLAYER` — audio builds out of the box. The
`src/audio.c` bindings are verified against the real API (the game links against
`ptplayer.o` with no undefined symbols). The loader copies the MOD and SFX bank
to CHIP RAM so Paula can play them (§`chip_bind` in `src/mission.c`). See
`tools/ptplayer/README.md`.

## 5. What real compilation already caught

Cross-compiling flushed out bugs that no amount of host testing could —
e.g. `extern struct Custom far custom;` (SAS/C's `far` keyword, which vbcc
rejects) in `input.c`/`renderer.c`/`audio.c`, now a memory-mapped
`(*(volatile struct Custom *)0xDFF000)` macro. This is why "it compiles for the
target" is a milestone, not a formality.

## 6. Toolchain provenance

| Component | Source |
|-----------|--------|
| vbcc | http://www.ibaug.de/vbcc/vbcc.tar.gz |
| vasm | http://sun.hasenbraten.de/vasm/release/vasm.tar.gz |
| vlink | http://sun.hasenbraten.de/vlink/release/vlink.tar.gz |
| vbcc aos68k target | http://phoenix.owl.de/vbcc/current/vbcc_target_m68k-amigaos.lha |
| NDK 3.2 | http://aminet.net/dev/misc/NDK3.2.lha |

All are freely downloadable. The NDK and Kickstart are the property of their
respective owners; this project bundles neither.
