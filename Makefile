# =============================================================================
# BLACK WIRE: The Cicero Tapes - build orchestration
#
#   make host      native test build of the portable engine (default)
#   make test      build host + run the deterministic self-test
#   make amiga      cross-build the Amiga hunk executable (vbcc/vasm/vlink)
#   make adf       build + pack build/blackwire.adf (amitools xdftool)
#   make missions  compile data/missions/*.mission -> BWAD (tools/bwmission)
#   make clean
#
# The host target works without a cross toolchain. An explicit disk build
# must report missing tools or assets before touching release/.
# =============================================================================

# --- Layout ------------------------------------------------------------------
SRC_DIR   := src
INC_DIR   := include
BUILD_DIR := build
DATA_DIR  := data
TOOLS_DIR := tools

SOURCES   := $(wildcard $(SRC_DIR)/*.c)
HEADERS   := $(wildcard $(INC_DIR)/*.h)

# --- Host (native) toolchain -------------------------------------------------
HOST_CC      ?= cc
HOST_CFLAGS  ?= -std=c89 -O2 -Wall -Wextra -DTARGET_HOST -I$(INC_DIR)
HOST_BIN     := $(BUILD_DIR)/blackwire_host

# --- Amiga cross toolchain (vbcc) --------------------------------------------
# Override on the command line, e.g.:  make amiga VC=/opt/vbcc/bin/vc
VC           ?= vc
VC_CONFIG    ?= +aos68k
AMIGA_CFLAGS ?= -cpu=68000 -O2 -c99 -I$(INC_DIR) -DTARGET_AMIGA -dontwarn=153
AMIGA_BIN    := $(BUILD_DIR)/blackwire

# ptplayer (ProTracker replay) is an external, public-domain work by Frank
# Wille (aminet / github).  Drop ptplayer.asm here to get music/SFX; without it
# the Amiga build still links (silent).  See docs/01_TECHNICAL_DESIGN.md s14.
VASM         ?= vasmm68k_mot
PTPLAYER_ASM ?= tools/ptplayer/ptplayer.asm
PTPLAYER_O   := $(BUILD_DIR)/ptplayer.o

# --- Packaging / tools -------------------------------------------------------
XDFTOOL  ?= xdftool
BWMISSION ?= python3 $(TOOLS_DIR)/bwmission.py
GENTILES    ?= python3 $(TOOLS_DIR)/gentiles.py
GENSPRITES  ?= python3 $(TOOLS_DIR)/gensprites.py
GENPORTRAIT ?= python3 $(TOOLS_DIR)/packart.py cast
GENSFX      ?= python3 $(TOOLS_DIR)/gensfx.py
GENICONS    ?= python3 $(TOOLS_DIR)/genicons.py
GENMOD      ?= python3 $(TOOLS_DIR)/genmod.py
GENSPLASH   ?= python3 $(TOOLS_DIR)/packart.py splash
GENBRIEF    ?= python3 $(TOOLS_DIR)/packart.py brief
GENENDING   ?= python3 $(TOOLS_DIR)/packart.py ending
GENDEFEAT   ?= python3 $(TOOLS_DIR)/packart.py defeat
TILESET     := $(BUILD_DIR)/industrial_a.bwtiles
TILESET2    := $(BUILD_DIR)/office_a.bwtiles
SPRITEBANK  := $(BUILD_DIR)/actors.bwsprites
PORTRAITS   := $(BUILD_DIR)/portraits.bwport
SFXBANK     := $(BUILD_DIR)/sfx.bank
ICONBANK    := $(BUILD_DIR)/icons.bank
MODFILE     := $(BUILD_DIR)/bw_tension_01.mod
MENUMOD     := $(BUILD_DIR)/bw_menu_01.mod
SPLASH      := $(BUILD_DIR)/splash.bwimg
BRIEFIMG    := $(BUILD_DIR)/brief.bwimg
ENDINGIMG   := $(BUILD_DIR)/ending.bwimg
DEFEATIMG   := $(BUILD_DIR)/defeat.bwimg

# =============================================================================
.PHONY: all host test smoke campaign screenshot screenshot-action screenshot-club screenshot-records screenshot-union screenshot-kedzie screenshot-carini screenshot-packinghouse screenshot-fundraiser screenshot-wacker screenshot-quiet screenshot-gunfire screenshot-vanmade screenshot-blackout screenshot-bench screenshot-caseboard screenshot-wireroom screenshot-dossier screenshot-skill screenshot-debrief screenshot-campaign screenshot-title screenshot-brief screenshot-ending screenshot-finalchoice screenshot-defeat screenshot-controls screenshot-splash video amiga adf release missions tiles sprites portraits icons sfx mod splash brief ending defeat clean help
all: host

help:
	@echo "targets: host (default), test, amiga, adf, missions, clean"

# --- Host build --------------------------------------------------------------
host: $(HOST_BIN)

$(HOST_BIN): $(SOURCES) $(HEADERS) | $(BUILD_DIR)
	$(HOST_CC) $(HOST_CFLAGS) $(SOURCES) -o $@
	@echo "built $@"

# --- Tests -------------------------------------------------------------------
# `test` depends on `missions` because the self-test LOADS one.  The bake-parity
# and malformed-container checks drive a real compiled BWAD through the real
# loader, so without the data they either fail for the wrong reason or skip and
# report green - both worse than being slow.  This target used to depend on the
# binary alone and passed locally only because build/ happened to be warm; on a
# clean checkout (and in CI) it failed with "BWAD not found".
$(BUILD_DIR)/replay: $(SOURCES) $(HEADERS) tools/playthrough.h | $(BUILD_DIR)
	$(HOST_CC) $(HOST_CFLAGS) -DBW_REPLAY $(SOURCES) -o $@

test: $(HOST_BIN) $(BUILD_DIR)/replay missions splash brief ending defeat
	@echo "== host self-test =="
	@$(HOST_BIN) selftest
	@$(BUILD_DIR)/replay
	@$(MAKE) --no-print-directory smoke

# Winnability smoke-test: every mission must be solvable - the rookie can reach
# each required objective and the exit, and the clock is not impossibly tight.
# A failure (ERR) here fails the build.  Also runs as part of `make test`.
smoke:
	@echo "== winnability smoke-test (all missions) =="
	@python3 $(TOOLS_DIR)/bwmission.py $(DATA_DIR)/missions/*.mission \
		--maps $(DATA_DIR)/maps --validate

# --- Screenshot (host renderer verification) ---------------------------------
# Runs the real sim for a while, composes the van screen, dumps a PPM, and (if
# python3 is present) converts it to a viewable PNG.  This verifies the same
# portable render path that drives the Amiga blitter (renderer.c).
screenshot: $(HOST_BIN) missions
	@$(HOST_BIN) screenshot
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/van.ppm $(BUILD_DIR)/van.png && \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/hold.ppm $(BUILD_DIR)/hold.png; \
	else \
		echo "wrote $(BUILD_DIR)/van.ppm (install python3 to get a PNG)"; \
	fi

# Direct-control (GS_ACTION) emergency frame: the DIRECT CONTROL banner + chase.
screenshot-action: $(HOST_BIN) missions
	@$(HOST_BIN) action
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/action.ppm $(BUILD_DIR)/action.png; \
	else \
		echo "wrote $(BUILD_DIR)/action.ppm (install python3 to get a PNG)"; \
	fi

# M02 "The Social Club": the hand-authored second op, played end to end.
screenshot-club: $(HOST_BIN) missions
	@$(HOST_BIN) club
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/club.ppm $(BUILD_DIR)/club.png; \
	else echo "wrote $(BUILD_DIR)/club.ppm"; fi

# M03 "Municipal Records": the paper op - a document lifted, the phone TAP, no trace.
screenshot-records: $(HOST_BIN) missions
	@$(HOST_BIN) records
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/records.ppm $(BUILD_DIR)/records.png; \
	else echo "wrote $(BUILD_DIR)/records.ppm"; fi

# M04 "The Union Man": DEACON's body wire, live off the relay, the payoff on tape.
screenshot-union: $(HOST_BIN) missions
	@$(HOST_BIN) union
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/union.ppm $(BUILD_DIR)/union.png; \
	else echo "wrote $(BUILD_DIR)/union.ppm"; fi

# M05 "The Kedzie Exchange": four channels, the summit split, and the RF sweep.
screenshot-kedzie: $(HOST_BIN) missions
	@$(HOST_BIN) kedzie
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/kedzie.ppm $(BUILD_DIR)/kedzie.png; \
	else echo "wrote $(BUILD_DIR)/kedzie.ppm"; fi

# M06 "Carini's Basement": the legality window - a legal seizure, the warrant ticking.
screenshot-carini: $(HOST_BIN) missions
	@$(HOST_BIN) carini
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/carini.ppm $(BUILD_DIR)/carini.png; \
	else echo "wrote $(BUILD_DIR)/carini.ppm"; fi

# M07 "The Packinghouse": the rescue - free DEACON and lead him out a step behind.
screenshot-packinghouse: $(HOST_BIN) missions
	@$(HOST_BIN) packinghouse
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/packinghouse.ppm $(BUILD_DIR)/packinghouse.png; \
	else echo "wrote $(BUILD_DIR)/packinghouse.ppm"; fi

# M08 "The Fundraiser": the camera grid - an agent caught working on camera.
screenshot-fundraiser: $(HOST_BIN) missions
	@$(HOST_BIN) fundraiser
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/fundraiser.ppm $(BUILD_DIR)/fundraiser.png; \
	else echo "wrote $(BUILD_DIR)/fundraiser.ppm"; fi

# M09 "Lower Wacker": object exfiltration - haul the 1968 box out on your back.
screenshot-wacker: $(HOST_BIN) missions
	@$(HOST_BIN) wacker
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/wacker.ppm $(BUILD_DIR)/wacker.png; \
	else echo "wrote $(BUILD_DIR)/wacker.ppm"; fi

# M10 "The Quiet Rooms": the finale - four channels, the warrant, Vale's sentence.
screenshot-quiet: $(HOST_BIN) missions
	@$(HOST_BIN) quiet
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/quiet.ppm $(BUILD_DIR)/quiet.png; \
	else echo "wrote $(BUILD_DIR)/quiet.ppm"; fi

# The One Gun rule: a guard fires, the agent is wounded, the case is tainted.
screenshot-gunfire: $(HOST_BIN) missions
	@$(HOST_BIN) gunfire
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/gunfire.ppm $(BUILD_DIR)/gunfire.png; \
	else echo "wrote $(BUILD_DIR)/gunfire.ppm"; fi

# Van heat: the VAN MADE modal (HOLD/RELOCATE).
screenshot-vanmade: $(HOST_BIN) missions
	@$(HOST_BIN) vanmade
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/vanmade.ppm $(BUILD_DIR)/vanmade.png; \
	else echo "wrote $(BUILD_DIR)/vanmade.ppm"; fi

# Van heat: the relocation blackout (dark console + countdown).
screenshot-blackout: $(HOST_BIN) missions
	@$(HOST_BIN) blackout
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/blackout.ppm $(BUILD_DIR)/blackout.png; \
	else echo "wrote $(BUILD_DIR)/blackout.ppm"; fi

# The Wire Bench (GS_BENCH): tape cleaning + word certification minigame.
screenshot-bench: $(HOST_BIN) missions
	@$(HOST_BIN) bench
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/bench.ppm $(BUILD_DIR)/bench.png; \
	else \
		echo "wrote $(BUILD_DIR)/bench.ppm (install python3 to get a PNG)"; \
	fi

# Post-mission evidence board (GS_DEBRIEF): outcome, verdict, chain of custody.
screenshot-debrief: $(HOST_BIN) missions
	@$(HOST_BIN) debrief
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/debrief.ppm $(BUILD_DIR)/debrief.png; \
	else \
		echo "wrote $(BUILD_DIR)/debrief.ppm (install python3 to get a PNG)"; \
	fi

# The Case Board (GS_CASEBOARD): the counts-based indictment.
screenshot-caseboard: $(HOST_BIN)
	@$(HOST_BIN) caseboard
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/caseboard.ppm $(BUILD_DIR)/caseboard.png; \
	else echo "wrote $(BUILD_DIR)/caseboard.ppm"; fi

# The Board's wire-room face (GS_CASEBOARD, TAB): between-op intercepts + mail.
screenshot-wireroom: $(HOST_BIN)
	@$(HOST_BIN) wireroom $(TOP)
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/wireroom.ppm $(BUILD_DIR)/wireroom.png; \
	else echo "wrote $(BUILD_DIR)/wireroom.ppm"; fi

# OPERATION PARAMETERS (GS_CAMPAIGN, F1): the four clearance levels explained.
screenshot-skill: $(HOST_BIN)
	@$(HOST_BIN) skill $(MODE)
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/skill.ppm $(BUILD_DIR)/skill.png; \
	else echo "wrote $(BUILD_DIR)/skill.ppm"; fi

# The Board's dossier face (GS_CASEBOARD, TAB x2): the case memory at a glance.
screenshot-dossier: $(HOST_BIN)
	@$(HOST_BIN) dossier
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/dossier.ppm $(BUILD_DIR)/dossier.png; \
	else echo "wrote $(BUILD_DIR)/dossier.ppm"; fi

# Mission-select / case-files screen (GS_CAMPAIGN): progress, verdicts, rookie.
screenshot-campaign: $(HOST_BIN)
	@$(HOST_BIN) campaign
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/campaign.ppm $(BUILD_DIR)/campaign.png; \
	else \
		echo "wrote $(BUILD_DIR)/campaign.ppm (install python3 to get a PNG)"; \
	fi

# 32-colour noir title screen (SCREEN_TITLE): the 5-bitplane static-screen path.
screenshot-title: $(HOST_BIN) splash
	@$(HOST_BIN) title
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/title.ppm $(BUILD_DIR)/title.png; \
	else \
		echo "wrote $(BUILD_DIR)/title.ppm (install python3 to get a PNG)"; \
	fi

# 32-colour briefing / dossier screen (SCREEN_BRIEF) for M01.
screenshot-brief: $(HOST_BIN) missions brief
	@$(HOST_BIN) brief
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/brief.ppm $(BUILD_DIR)/brief.png; \
	else \
		echo "wrote $(BUILD_DIR)/brief.ppm (install python3 to get a PNG)"; \
	fi

# 32-colour campaign epilogue (SCREEN_ENDING): the Cicero case's final verdict.
screenshot-ending: $(HOST_BIN) ending
	@$(HOST_BIN) ending $(ENDING)
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/ending.ppm $(BUILD_DIR)/ending.png; \
	else \
		echo "wrote $(BUILD_DIR)/ending.ppm (install python3 to get a PNG)"; \
	fi

# The M10 endgame branch (GS_FINALCHOICE): the three roads out of the case.
screenshot-finalchoice: $(HOST_BIN)
	@$(HOST_BIN) finalchoice $(ROAD)
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/finalchoice.ppm $(BUILD_DIR)/finalchoice.png; \
	else \
		echo "wrote $(BUILD_DIR)/finalchoice.ppm (install python3 to get a PNG)"; \
	fi

# 32-colour defeat screen (SCREEN_DEFEAT): the op collapsed.
screenshot-defeat: $(HOST_BIN) missions defeat
	@$(HOST_BIN) defeat
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/defeat.ppm $(BUILD_DIR)/defeat.png; \
	else \
		echo "wrote $(BUILD_DIR)/defeat.ppm (install python3 to get a PNG)"; \
	fi

# 32-colour controls / how-to-play card (SCREEN_CONTROLS), reached from the title.
screenshot-controls: $(HOST_BIN)
	@$(HOST_BIN) controls
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/controls.ppm $(BUILD_DIR)/controls.png; \
	else \
		echo "wrote $(BUILD_DIR)/controls.ppm (install python3 to get a PNG)"; \
	fi

# --- Marketing video --------------------------------------------------------
# Record three scenes frame-by-frame from the REAL engine (pixel-exact with
# the Amiga) and encode each to an MP4 (3x nearest) + a looping GIF (2x), plus
# a back-to-back sizzle reel.  Deliverables land in presskit/video/.  Needs
# ffmpeg; the recorder itself is built into the host binary.
VIDEO_DIR := presskit/video
REC_DIR   := $(BUILD_DIR)/rec
video: $(HOST_BIN) missions
	@command -v ffmpeg >/dev/null 2>&1 || { echo "ffmpeg not found (apt-get install ffmpeg)"; exit 1; }
	@mkdir -p $(REC_DIR) $(VIDEO_DIR)
	@for s in title casefiles mission; do \
		rm -f $(REC_DIR)/$${s}_*.ppm; \
		echo "recording $$s..."; \
		$(HOST_BIN) record $$s $(REC_DIR) >/dev/null; \
		ffmpeg -y -framerate 25 -i $(REC_DIR)/$$s'_%04d.ppm' \
		  -vf "scale=960:768:flags=neighbor" -c:v libx264 -pix_fmt yuv420p \
		  -crf 18 -movflags +faststart $(VIDEO_DIR)/$$s.mp4 -loglevel error; \
		ffmpeg -y -framerate 25 -i $(REC_DIR)/$$s'_%04d.ppm' \
		  -vf "scale=640:512:flags=neighbor,split[a][b];[a]palettegen=max_colors=64[p];[b][p]paletteuse=dither=bayer:bayer_scale=3" \
		  -loop 0 $(VIDEO_DIR)/$$s.gif -loglevel error; \
		echo "  -> $(VIDEO_DIR)/$$s.mp4 + .gif"; \
	done
	@printf "file '%s'\n" "$(CURDIR)/$(VIDEO_DIR)/title.mp4" "$(CURDIR)/$(VIDEO_DIR)/casefiles.mp4" "$(CURDIR)/$(VIDEO_DIR)/mission.mp4" > $(REC_DIR)/concat.txt
	@ffmpeg -y -f concat -safe 0 -i $(REC_DIR)/concat.txt -c:v libx264 -pix_fmt yuv420p -crf 18 -movflags +faststart $(VIDEO_DIR)/sizzle_reel.mp4 -loglevel error
	@echo "built $(VIDEO_DIR)/ (title, casefiles, mission, sizzle_reel)"

# --- Amiga cross build -------------------------------------------------------
amiga: | $(BUILD_DIR)
	@if ! command -v $(VC) >/dev/null 2>&1; then \
		echo "vbcc ('$(VC)') not found."; \
		echo "Build the whole cross toolchain (vbcc+vasm+vlink+config+NDK) with:"; \
		echo "  ./tools/setup-amiga-toolchain.sh   # then export VBCC / PATH as printed"; \
		echo "or install vbcc yourself and:  make amiga VC=/path/to/vc"; \
		echo "See docs/BUILD_AMIGA.md and docs/01_TECHNICAL_DESIGN.md s17."; \
		exit 1; \
	elif [ -f "$(PTPLAYER_ASM)" ] && command -v $(VASM) >/dev/null 2>&1; then \
		echo "assembling ptplayer ($(PTPLAYER_ASM))..."; \
		$(VASM) -Fhunk -m68000 -o $(PTPLAYER_O) $(PTPLAYER_ASM) && \
		echo "cross-building with music (HAVE_PTPLAYER)..." && \
		$(VC) $(VC_CONFIG) $(AMIGA_CFLAGS) -DHAVE_PTPLAYER $(SOURCES) $(PTPLAYER_O) -o $(AMIGA_BIN) && \
		echo "built $(AMIGA_BIN) (with ptplayer)"; \
	else \
		echo "cross-building Amiga executable with vbcc (no ptplayer; music silent)..."; \
		echo "  drop ptplayer.asm at $(PTPLAYER_ASM) for MOD/SFX."; \
		$(VC) $(VC_CONFIG) $(AMIGA_CFLAGS) $(SOURCES) -o $(AMIGA_BIN) && \
		echo "built $(AMIGA_BIN)"; \
	fi
# NOTE the && chains above: a vc/vasm failure must FAIL this recipe.  The old
# ';' chain printed "built ..." even when the compile errored, so 'make adf'
# silently packed a STALE binary - a debugging session was lost to an ADF
# that did not contain the source being edited.

# --- ADF packaging -----------------------------------------------------------
# Build a real bootable 880 KB ADF: standard AmigaDOS bootblock, an
# S/startup-sequence that runs the game, the hunk executable, and the compiled
# mission BWADs at the disk root (the loader's "" search path finds them).
# Boot it on an A500 in FS-UAE/WinUAE with a Kickstart ROM (user-supplied).
DISK_MISSIONS := $(patsubst $(DATA_DIR)/missions/%.mission,$(BUILD_DIR)/%.bwad,$(wildcard $(DATA_DIR)/missions/*.mission))
DISK_ASSETS := $(SFXBANK) $(SPRITEBANK) $(PORTRAITS) $(ICONBANK) $(MODFILE) $(MENUMOD) \
               $(SPLASH) $(BRIEFIMG) $(ENDINGIMG) $(DEFEATIMG)
adf: amiga missions splash brief ending defeat
	@if ! command -v $(XDFTOOL) >/dev/null 2>&1; then \
		echo "xdftool (amitools) not found; install with: pip install amitools"; \
		exit 1; \
	fi
	@echo "packing bootable $(BUILD_DIR)/blackwire.adf ..."
	@printf 'blackwire\n' > $(BUILD_DIR)/startup-sequence
	@rm -f $(BUILD_DIR)/blackwire.adf
	@$(XDFTOOL) $(BUILD_DIR)/blackwire.adf format "BlackWire" ffs + boot install
	@$(XDFTOOL) $(BUILD_DIR)/blackwire.adf makedir s
	@$(XDFTOOL) $(BUILD_DIR)/blackwire.adf write $(BUILD_DIR)/startup-sequence s/startup-sequence
	@$(XDFTOOL) $(BUILD_DIR)/blackwire.adf write $(AMIGA_BIN) blackwire
	@set -e; for asset in $(DISK_MISSIONS) $(DISK_ASSETS); do \
		$(XDFTOOL) $(BUILD_DIR)/blackwire.adf write "$$asset" "$$(basename "$$asset")"; \
	done
	@echo "built $(BUILD_DIR)/blackwire.adf (boot on A500 with a Kickstart ROM)"

# --- Release disk ------------------------------------------------------------
# Build the ADF and copy it to release/ (committed, so it can be downloaded and
# tested).  See release/README.md.
release: adf
	@mkdir -p release
	@cp $(BUILD_DIR)/blackwire.adf release/blackwire.adf
	@echo "release/blackwire.adf ready ($$(wc -c < release/blackwire.adf) bytes)"

# --- Asset generation --------------------------------------------------------
$(BUILD_DIR)/%.bwtiles: $(TOOLS_DIR)/gentiles.py | $(BUILD_DIR)
	$(GENTILES) --set $* --out $@

# Generate the planar noir tileset (real 16x16 4bpp tiles) into build/.
LOCATIONS := club hall exchange basement packing hotel wacker rooms
tiles: $(LOCATIONS:%=$(BUILD_DIR)/%.bwtiles) | $(BUILD_DIR)
	@if [ -f $(TOOLS_DIR)/gentiles.py ]; then \
		$(GENTILES) --out $(TILESET) && \
		$(GENTILES) --set office_a --out $(TILESET2); \
	else \
		echo "tools/gentiles.py not present."; \
	fi

# Generate the actor BOB sprite bank (real 16x16 4bpp figures + masks) into build/.
sprites: | $(BUILD_DIR)
	@if [ -f $(TOOLS_DIR)/gensprites.py ]; then \
		$(GENSPRITES) --out $(SPRITEBANK); \
	else \
		echo "tools/gensprites.py not present."; \
	fi

portraits: data/art/cast.png $(TOOLS_DIR)/packart.py | $(BUILD_DIR)
	@$(GENPORTRAIT) --out $(PORTRAITS)

# Generate the HUD icon bank (8x8 noir glyphs: clock/tape/heat/eye/folder) into build/.
icons: | $(BUILD_DIR)
	@if [ -f $(TOOLS_DIR)/genicons.py ]; then \
		$(GENICONS) --out $(ICONBANK); \
	else \
		echo "tools/genicons.py not present."; \
	fi

# Synthesize the 8-bit SFX sample bank into build/.
sfx: | $(BUILD_DIR)
	@if [ -f $(TOOLS_DIR)/gensfx.py ]; then \
		$(GENSFX) --out $(SFXBANK); \
	else \
		echo "tools/gensfx.py not present."; \
	fi

# Hero-art pipeline: bake a hand-drawn PNG/PPM into the native .bwimg format.
#   make image IMG=art/title.png OUT=build/title.bwimg
# (round-trip the format with: python3 tools/genimage.py --selftest)
IMG ?=
OUT ?= build/image.bwimg
image: | $(BUILD_DIR)
	@if [ -z "$(IMG)" ]; then \
		echo "usage: make image IMG=path/to/art.png [OUT=build/art.bwimg]"; \
		python3 $(TOOLS_DIR)/genimage.py --selftest; \
	else \
		python3 $(TOOLS_DIR)/genimage.py $(IMG) --out $(OUT); \
	fi

splash: data/art/splash.png $(TOOLS_DIR)/packart.py | $(BUILD_DIR)
	@$(GENSPLASH) --out $(SPLASH)

# The baked boot splash (SCREEN_SPLASH) rendered through the host path.
screenshot-splash: $(HOST_BIN) splash brief
	@$(HOST_BIN) splash
	@if command -v python3 >/dev/null 2>&1; then \
		python3 $(TOOLS_DIR)/ppm2png.py $(BUILD_DIR)/splash.ppm $(BUILD_DIR)/splash.png; \
	else \
		echo "wrote $(BUILD_DIR)/splash.ppm (install python3 to get a PNG)"; \
	fi

brief: data/art/brief.png data/art/street.png $(TOOLS_DIR)/packart.py | $(BUILD_DIR)
	@$(GENBRIEF) --out $(BRIEFIMG)

ending: data/art/ending.png data/art/recorder.png $(TOOLS_DIR)/packart.py | $(BUILD_DIR)
	@$(GENENDING) --out $(ENDINGIMG)

defeat: data/art/defeat.png data/art/disk.png $(TOOLS_DIR)/packart.py | $(BUILD_DIR)
	@$(GENDEFEAT) --out $(DEFEATIMG)

# Generate the ProTracker music beds (mission tension + menu noir) into build/.
mod: | $(BUILD_DIR)
	@if [ -f $(TOOLS_DIR)/genmod.py ]; then \
		$(GENMOD) --song tension --out $(MODFILE) && \
		$(GENMOD) --song menu --out $(MENUMOD); \
	else \
		echo "tools/genmod.py not present."; \
	fi

# (Re)generate the M02-M12 campaign map+mission pairs into data/.
campaign:
	@python3 $(TOOLS_DIR)/gencampaign.py --maps $(DATA_DIR)/maps --missions $(DATA_DIR)/missions

# --- Mission compilation -----------------------------------------------------
# SHARED disk assets are written to the disk root ONCE and loaded once, not
# embedded per-mission: the SFX bank (sfx.bank), the actor sprite bank
# (actors.bwsprites) and the portrait bank (portraits.bwport) are identical for
# every mission.  Embedding them duplicated ~53 KB into all ten BWADs (~530 KB),
# which filled the 880 KB disk and left no room for hero art - and made every
# floppy load haul 53 KB it already had.  Dropping the embed shrinks each BWAD
# from ~70 KB to ~17 KB (much faster loads), frees the disk for baked art, and
# saves chip RAM (one shared copy, not ten).  The loader binds the shared banks
# in mission_load / frontend_assets_ensure; a BWAD that carried its own chunk
# would still override.  See docs/FILE_FORMATS.md.
missions: tiles sprites portraits icons sfx mod
	@if [ -f $(TOOLS_DIR)/bwmission.py ]; then \
		echo "compiling missions -> BWAD (tiles)..."; \
		$(BWMISSION) $(DATA_DIR)/missions/*.mission --maps $(DATA_DIR)/maps \
			--tiles $(TILESET) --tileset office_a=$(TILESET2) \
			$(foreach loc,$(LOCATIONS),--tileset $(loc)=$(BUILD_DIR)/$(loc).bwtiles) \
			--out $(BUILD_DIR); \
	else \
		echo "tools/bwmission.py not present yet (milestone M2)."; \
		echo "Mission sources live in $(DATA_DIR)/missions; see docs/FILE_FORMATS.md."; \
	fi

# --- Housekeeping ------------------------------------------------------------
$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

clean:
	@rm -rf $(BUILD_DIR)
	@echo "cleaned."
