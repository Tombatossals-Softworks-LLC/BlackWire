#!/usr/bin/env bash
# =============================================================================
# setup-amiga-toolchain.sh - build the vbcc m68k-amigaos cross toolchain and
# assemble a ready-to-use install (vbcc + vasm + vlink + config + NDK3.2).
#
# This is the exact, reproducible recipe used to cross-compile BLACK WIRE for
# the Amiga.  It downloads and builds from source, so it needs: a C compiler
# (gcc), make, tar, curl, and lha (Ubuntu: apt-get install lhasa).
#
#   ./tools/setup-amiga-toolchain.sh [PREFIX]     # default PREFIX=$HOME/amiga
#
# On success it prints the two env vars to set (VBCC, PATH); source them, then:
#   make amiga VC=vc            # build the AmigaOS hunk executable
#   make adf                    # package a bootable ADF (needs amitools/xdftool)
#
# Running the result needs a Kickstart ROM (user-supplied, copyrighted) in
# FS-UAE / WinUAE - that part is not automated here.
# =============================================================================
set -euo pipefail

PREFIX="${1:-$HOME/amiga}"
VB="$PREFIX/vbcc"                       # final VBCC install dir
WORK="$PREFIX/build"                    # scratch for sources
mkdir -p "$VB/bin" "$WORK"

# --- URLs (the ones verified working) ---------------------------------------
U_VASM="http://sun.hasenbraten.de/vasm/release/vasm.tar.gz"
U_VLINK="http://sun.hasenbraten.de/vlink/release/vlink.tar.gz"
U_VBCC="http://www.ibaug.de/vbcc/vbcc.tar.gz"
U_TARGET="http://phoenix.owl.de/vbcc/current/vbcc_target_m68k-amigaos.lha"
U_NDK="http://aminet.net/dev/misc/NDK3.2.lha"

need() { command -v "$1" >/dev/null 2>&1 || { echo "missing tool: $1"; exit 1; }; }
need gcc; need make; need tar; need curl; need lha

echo "==> downloading sources into $WORK"
cd "$WORK"
curl -fsSL -o vasm.tar.gz  "$U_VASM"
curl -fsSL -o vlink.tar.gz "$U_VLINK"
curl -fsSL -o vbcc.tar.gz  "$U_VBCC"
curl -fsSL -o target.lha   "$U_TARGET"
curl -fsSL -o ndk.lha      "$U_NDK"

echo "==> building vasm (m68k / Motorola syntax)"
rm -rf vasm && mkdir vasm && tar xzf vasm.tar.gz -C vasm --strip-components=1
make -C vasm CPU=m68k SYNTAX=mot >/dev/null
cp vasm/vasmm68k_mot "$VB/bin/"

echo "==> building vlink"
rm -rf vlink && mkdir vlink && tar xzf vlink.tar.gz -C vlink --strip-components=1
make -C vlink >/dev/null
cp vlink/vlink "$VB/bin/"

echo "==> building vbcc (non-interactive dtgen defaults)"
rm -rf vbcc && mkdir vbcc && tar xzf vbcc.tar.gz -C vbcc --strip-components=1
mkdir -p vbcc/bin
( cd vbcc && yes '' | make TARGET=m68k >/dev/null 2>&1 )
cp vbcc/bin/vbccm68k vbcc/bin/vc vbcc/bin/vprof "$VB/bin/"

echo "==> unpacking the vbcc aos68k target (config + libs + vbcc includes)"
rm -rf target && mkdir target && ( cd target && lha xq ../target.lha )
cp -r target/vbcc_target_m68k-amigaos/config  "$VB/"
cp -r target/vbcc_target_m68k-amigaos/targets "$VB/"

echo "==> unpacking the NDK3.2 base includes"
rm -rf ndk && mkdir ndk && ( cd ndk && lha xq ../ndk.lha )
NDKINC="$(dirname "$(find "$WORK/ndk" -type f -path '*exec/types.h' | head -1)")"
NDKINC="$(dirname "$NDKINC")"                 # -> .../Include_H
cp -r "$NDKINC" "$VB/ndk-include"

# --- write a unix-path vc config (replaces Amiga assigns with real -I/-L) ----
VBINC="$VB/targets/m68k-amigaos/include"
VBLIB="$VB/targets/m68k-amigaos/lib"
cat > "$VB/config/aos68k" <<EOF
-cc=vbccm68k -quiet %s -o= %s %s -O=%ld -I$VBINC -I$VB/ndk-include
-ccv=vbccm68k %s -o= %s %s -O=%ld -I$VBINC -I$VB/ndk-include
-as=vasmm68k_mot -quiet -Fhunk -nowarn=62 %s -o %s
-asv=vasmm68k_mot -Fhunk -nowarn=62 %s -o %s
-rm=rm %s
-rmv=rm %s
-ld=vlink -bamigahunk -x -Bstatic -Cvbcc -nostdlib -mrel $VBLIB/startup.o %s %s -L$VBLIB -lvc -o %s
-l2=vlink -bamigahunk -x -Bstatic -Cvbcc -nostdlib -mrel %s %s -L$VBLIB -o %s
-ldv=vlink -bamigahunk -t -x -Bstatic -Cvbcc -nostdlib -mrel $VBLIB/startup.o %s %s -L$VBLIB -lvc -o %s
-l2v=vlink -bamigahunk -t -x -Bstatic -Cvbcc -nostdlib -mrel %s %s -L$VBLIB -o %s
-ldnodb=-s -Rshort
-ul=-l%s
-cf=-F%s
-ml=500
EOF

echo ""
echo "==> DONE.  vbcc m68k-amigaos toolchain installed at: $VB"
echo "Set your environment (add to ~/.bashrc to persist):"
echo ""
echo "    export VBCC=\"$VB\""
echo "    export PATH=\"$VB/bin:\$PATH\""
echo ""
echo "Then from the repo root:"
echo "    make amiga        # -> build/blackwire (AmigaOS hunk executable)"
echo "    make adf          # -> build/blackwire.adf (bootable, needs xdftool)"
