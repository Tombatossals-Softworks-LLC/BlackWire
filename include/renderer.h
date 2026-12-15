/*
 * renderer.h - Low-level rendering: copper, bitplanes, blitter BOBs, font.
 *
 * PLATFORM FILE.  renderer.c owns all blitter/copper/sprite hardware.  The
 * strategy is dirty-region + BOB on a double-buffered 320x256x4 display with a
 * separate clean background buffer used to restore BOB rectangles (TDD
 * section 13).  Higher layers (ui_van, tilemap) call these primitives; they
 * never poke hardware themselves.
 */
#ifndef BW_RENDERER_H
#define BW_RENDERER_H

#include "blackwire.h"

/* Identifiers for the richer static screens (up to 32 colours).             */
typedef enum {
    SCREEN_TITLE = 0,
    SCREEN_BRIEF,
    SCREEN_DEBRIEF,
    SCREEN_ENDING,       /* campaign epilogue: the Cicero case's final verdict */
    SCREEN_DEFEAT,       /* the op collapsed - agent down / evidence / time    */
    SCREEN_CONTROLS,     /* how-to-play / controls reference, reached from title*/
    SCREEN_CODE,         /* case-code (password) entry, reached from the title  */
    SCREEN_INTRO,        /* boot teletype: the Cicero brief types itself out    */
    SCREEN_SPLASH        /* boot hero card: a baked .bwimg (hand-art pipeline)  */
} StaticScreen;

/*
 * CopperBand - one per-scanline palette override: from screen row 'y' down,
 * palette entry 'index' reads as 'rgb' ($0RGB).  On the Amiga each band is a
 * copper WAIT + MOVE (zero CPU/blitter cost); on the host the screenshot
 * decoder applies the same table row by row, so the effect is verifiable.
 * Bands must be sorted by ascending y and stay in rows 0..199.
 */
typedef struct {
    u8  y;
    u8  index;
    u16 rgb;
} CopperBand;

/*
 * render_set_code_line - feed the case-code entry screen its live state: the
 * 18-character buffer, the cursor slot, and a status (0 = entering, 1 = code
 * rejected, 2 = code accepted).  SCREEN_CODE redraws from this every frame.
 */
void render_set_code_line(const char *code, u8 cursor, u8 status);

/*
 * render_set_copper_bands - install up to 8 scanline bands for the game
 * screens (cleared automatically at render_begin_frame, so callers re-arm
 * them each frame).  Pass count 0 / NULL to clear.
 */
void render_set_copper_bands(const CopperBand *bands, u8 count);

/*
 * render_clear - fill the whole game screen with one palette colour.  This is
 * a BLITTER fill on the Amiga (one op per plane), so it is the right way to
 * lay a screen's ground: the CPU rect path costs ~40 K plane read-modify-
 * writes for the same pixels.
 */
void render_clear(u8 color);

/*
 * render_campaign_select - the case-files selection fast path: repaint ONLY
 * the dossier rows named in 'rowmask' (bit i = row i), straight into the
 * displayed buffer.  A cursor move costs two rows instead of a full page.
 */
void render_campaign_select(u16 rowmask);

/* --- Lifecycle ----------------------------------------------------------- */

/*
 * render_init - allocate chip-RAM buffers, build the copper list, install the
 * display, set the 16-colour in-game palette.  Call once at boot.
 */
void render_init(void);

/*
 * render_shutdown - free chip buffers and restore the OS display.
 */
void render_shutdown(void);

/* --- Frame flow ---------------------------------------------------------- */

/*
 * render_load_chrome - paint the static surveillance-van chrome (bezels, CRT
 * surrounds, labels) into the clean background buffer once per mission load.
 */
void render_load_chrome(void);

/*
 * render_begin_frame - prepare the back buffer for a new frame (restore dirty
 * BOB rects from the clean buffer).  Pair with render_end_frame.
 */
void render_begin_frame(void);

/*
 * render_end_frame - wait for vertical blank and flip the double buffer so the
 * copper displays the freshly drawn frame.
 */
void render_end_frame(void);

/*
 * render_idle_frame - a menu frame where nothing on screen changed: keep the
 * 50 Hz pacing and keep the display ours, but touch no buffer.  A menu page
 * is a full screen of CPU text; repainting one on a 7 MHz 68000 costs a
 * sizeable slice of a second, so idle frames are what make menus feel
 * instant on real hardware.  Host: no-op.
 */
void render_idle_frame(void);

/*
 * render_vblanks - monotonically increasing count of REAL elapsed display
 * frames.  Amiga: a VERTB interrupt server that keeps counting while the
 * game loop is busy (or blocked in a floppy read), so main.c can run game
 * logic at true 25 Hz no matter how long rendering takes.  Host: each call
 * counts one frame (the loop free-runs).
 */
u32 render_vblanks(void);

/*
 * render_loading_card - synchronously present a full-brightness "reading
 * from disk" card.  Call IMMEDIATELY BEFORE a floppy load: a real drive
 * takes long seconds, the engine blocks inside the read, and without this
 * the player stares at a frozen, half-faded screen ("the machine hung").
 * The next render_static_screen() recomposes over it normally.
 */
void render_loading_card(void);

/*
 * render_pointer_update - position the hardware-sprite mouse pointer (sprite
 * 0) at screen pixel (x, y); called once per frame from the main loop.  Also
 * flips the pointer back from the "loading" reel to the arrow: a live frame
 * means the floppy is done.  render_pointer_busy(1) is what swaps in the
 * spinning-reel badge (render_loading_card does it before a disk read - the
 * Defender-of-the-Crown touch).  Host builds: no-ops (SDL owns the pointer).
 */
void render_pointer_update(int x, int y);
void render_pointer_busy(u8 on);

/* --- Gameplay layers (composed by ui_van) -------------------------------- */

void render_map_viewport(void);   /* MON 1: dirty tiles + fog               */
void render_vision_cones(void);   /* guard vision cones, under the actors   */
void render_map_ambience(void);   /* pulsing glow on evidence / extraction  */
void render_bobs(void);           /* actors within the viewport (Y-sorted)  */
void render_radar(void);
/* 0 outside, -1 bezel or unknown space, 1 a valid map destination. */
int render_radar_pick(int x, int y, int *tx, int *ty);          /* scaled whole-level radar (HUD overlay) */

/*
 * render_radar_invalidate - mark the radar's cached plaque (bezel + explored
 * map layer) stale.  Called by the fog system when ground is first revealed
 * and on mission (re)start; the next render_radar recomposes it once.
 */
void render_radar_invalidate(void);

/*
 * render_order_marker - animated crosshair on the active order's target tile
 * (white for movement, amber for fieldwork); hidden for self-targeted verbs,
 * reached targets, and unexplored ground.
 */
void render_order_marker(void);
void render_panel_camera(void);   /* MON 2: camera / audio feed             */
void render_panel_wire(void);     /* MON: wire console - channels/tape/text */
void render_panel_vitals(void);   /* MON 3: rookie vitals & current order   */
void render_panel_objectives(void);/* MON 4 top: live objective checklist   */
void render_panel_log(void);      /* MON 4 bottom: scrolling event log      */
void render_status_bar(void);     /* top bar: timer/tape/heat/suspicion/ev  */
void render_warrant_hud(void);    /* the legality-window countdown overlay  */
void render_van_blackout(void);   /* relocation blackout: dark console       */
void render_van_made(void);       /* "van made" HOLD/RELOCATE banner         */

/*
 * render_debrief - the post-mission evidence board (GS_DEBRIEF): outcome, the
 * case verdict, each evidence item with its chain-of-custody status, and the
 * legal/civilian tallies.  Portable, built on render_rect/render_text.
 */
void render_debrief(void);

/*
 * render_campaign - the mission-select / case-files screen (GS_CAMPAIGN): the
 * twelve missions with lock/played status and verdict, the selection cursor,
 * and the carried-over rookie's stats.  Portable, built on render_rect/text.
 */
void render_campaign(void);
void render_skill(void);         /* OPERATION PARAMETERS: the four clearance levels */
void render_caseboard(u8 sel);  /* the indictment: counts + elements */
void render_wireroom(u8 scroll); /* the Board's second face: between-op mail */
void render_dossier(void);       /* the Board's third face: the case at a glance */
void render_final_choice(u8 sel);/* the endgame branch: the 1968 reel (GS_FINALCHOICE) */

/* --- Primitives ---------------------------------------------------------- */

/*
 * render_text - draw a NUL-terminated string with the 8x8 UI font at pixel
 * (x,y) in palette colour 'color'.  Clipped to the screen.
 */
void render_text(int x, int y, const char *s, u8 color);

/*
 * render_rect - fill an axis-aligned rectangle in a palette colour.  Used for
 * gauges and panel clears.
 */
void render_rect(int x, int y, int w, int h, u8 color);

/*
 * render_set_palette - load 'count' Amiga colour words ($0RGB) into the
 * copper colour list.  count <= 32 for static screens, <= 16 in-game.
 */
void render_set_palette(const u16 *pal, u8 count);

/*
 * render_set_tiles - bind the mission's planar tile graphics (a TILE payload
 * body: count, pad, then count*128 bytes of 4-plane 16x16 tiles).  The map
 * viewport then draws real tile art instead of flat colour blocks.  Pass NULL
 * to fall back to flat colours.  On the Amiga the data must be in CHIP RAM.
 */
void render_set_tiles(const void *tiles, u8 count);

/*
 * render_set_sprites - bind the actor BOB sprite bank (a SPGR payload body:
 * count, pad, then count*160 bytes of 16x16 4-plane sprites each followed by a
 * 1-plane cookie-cut mask, in ActorType order).  render_bobs then draws real
 * figures instead of colour-block markers.  Pass NULL to fall back to markers.
 * On the Amiga the data must be in CHIP RAM.
 */
void render_set_sprites(const void *sprites, u8 count);

/*
 * render_set_portraits - bind the rookie portrait bank (a PORT payload body:
 * count, pad, then count*1024 chunky bytes, colour 0 transparent).  The vitals
 * panel then shows the agent's face reacting to stress/panic.  Pass NULL to
 * hide it.  Chunky + CPU-composited, so it needs no chip RAM.
 */
void render_set_portraits(const void *portraits, u8 count);

/*
 * render_set_icons - bind the HUD icon bank (an ICON payload body: count, pad,
 * then count*64 chunky bytes, 8x8, colour 0 transparent).  The status strip
 * then leads its readouts with icons instead of two-letter tags.  NULL hides
 * them (values still show).  Shared, CPU-composited, no chip RAM.
 * render_icon - composite icon 'which' at (x,y).
 */
void render_set_icons(const void *icons, u8 count);
void render_icon(int x, int y, u8 which);

/* Text that draws into the chrome background as well as the back buffer, and
 * does nothing at all on a tick where the string and colour have not changed.
 * `w` is the slot width in pixels and `bgcol` what it sits on, so a changed
 * string erases its own predecessor.  Use it for anything that holds still
 * for more than a frame or two - labels, menu verbs, objective and log rows.
 * Keyed internally on (x,y); see the note in renderer.c. */
void render_text_baked(int x, int y, int w, u8 bgcol, const char *s, u8 col);

#ifdef TARGET_HOST
/* Per-tick draw census - see the BwPerf note in renderer.c.  render_perf_get
 * fills SIX counters: glyphs, unaligned glyphs, glyph rows, chunky pixels,
 * plane-byte read-modify-writes, and glyphs clipped by the screen edge.
 * Host only; the Amiga build has neither. */
void render_perf_reset(void);
void render_perf_get(u32 *out6);
/* Intersecting text boxes on the last composed static screen - two labels
 * drawn on top of each other, which the edge counter above cannot see. */
int  render_text_overlaps(void);
/* Baked-text/portrait parity harness: with baking off every baked primitive
 * draws live into the back buffer and leaves the chrome alone, which is the
 * reference the cached path must reproduce exactly. */
void render_bake_set_enabled(int on);
u32  render_frame_size(void);
const void *render_frame_ptr(void);
#endif

/*
 * render_set_game_fade - set the screen-transition fade for the 4-plane game
 * screens (van/action/debrief/case-files): 0 = black, 16 = full brightness.
 * The main loop drives this so a newly entered game screen fades up from black.
 * The 32-colour static screens fade through their own path.
 */
void render_set_game_fade(u8 level);

/*
 * render_anim_reset - sync the actor walk-cycle animation to the current tile
 * positions so no spurious movement is shown.  Call on mission start and before
 * a staged screenshot to get deterministic STAND poses.
 */
void render_anim_reset(void);

/*
 * render_static_screen - switch to a richer copper list and present one of the
 * full-screen static images (title/brief/debrief).
 */
void render_static_screen(StaticScreen which);

/*
 * render_set_static_image - bind a baked .bwimg backdrop (tools/genimage.py
 * output) to a static screen: a full-screen 5-bitplane picture with its own
 * 12-bit palette, the hand-art pipeline's display path.  SCREEN_SPLASH shows it
 * alone; SCREEN_BRIEF composites the live mission text over it (the backdrop is
 * palette-locked to the engine palette so the text colours match).  Pass NULL
 * to clear it and fall back to the procedural paint.  CPU-read only, so the
 * blob may live in slow RAM.
 */
void render_set_static_image(StaticScreen which, const void *blob);

/*
 * render_has_static_image - non-zero once a backdrop is bound to 'which' (e.g.
 * so boot only enters SCREEN_SPLASH when there is a picture to show).
 */
int render_has_static_image(StaticScreen which);

/* Boot-splash convenience wrappers over the generic image binding. */
void render_set_splash(const void *blob);
int  render_has_splash(void);

/* render_intro_typing - non-zero while the boot teletype is still typing out;
 * the intro clatter SFX is gated on it so the beep stops when the text does. */
int render_intro_typing(void);

/*
 * render_screenshot - dump the current back buffer to a binary PPM (P6) image
 * at 'path'.  On the host this realises the indexed framebuffer through the
 * active palette; on Amiga it is a no-op (kept so callers are portable).  Used
 * by the host "screenshot" mode to verify layout/rendering without an emulator.
 */
void render_screenshot(const char *path);

#ifdef TARGET_HOST
/*
 * render_blit_verify - host-only self-check that the software blitter model
 * (blt_copy / blt_fill, which program the real blitter on the Amiga) drives the
 * frame-restore and screen-clear paths byte-for-byte correctly.  Returns the
 * number of mismatches (0 = pass).  Called from the host self-test.
 */
int render_blit_verify(void);

/*
 * render_bob_verify - host-only self-check that the masked BOB compositor
 * (pl_bob) cookie-cuts a sprite correctly: opaque pixels take the sprite
 * colour, transparent pixels keep the background, and nothing spills into the
 * neighbouring word.  Returns the number of mismatches (0 = pass).
 */
int render_bob_verify(void);

/*
 * render_anim_verify - host-only self-check that the BOB walk-cycle selects the
 * STAND/WALK frames correctly and that the per-frame sprite indexing draws the
 * right frame.  Returns mismatch count (0 = pass).
 */
int render_anim_verify(void);

/*
 * render_facing_verify - host-only self-check that the 8-way heading folds to
 * the 4 sprite facings correctly and that the (type,facing,frame) index formula
 * reaches the right sprite.  Returns mismatch count (0 = pass).
 */
int render_facing_verify(void);

/*
 * render_portrait_verify - host-only self-check that the rookie portrait
 * expression selector maps state correctly and that pl_portrait composites
 * (transparent colour 0 kept, opaque drawn).  Returns mismatch count.
 */
int render_portrait_verify(void);

/*
 * render_crt_verify - host-only self-check for the camera CRT look: scanlines
 * darken alternate rows and the video static stays inside the feed rectangle.
 * Returns mismatch count (0 = pass).
 */
int render_crt_verify(void);

/*
 * render_cone_verify - host-only self-check that the guard vision cone paints
 * exactly the tiles actor_can_see() covers, and that the tile tint is a clean
 * checkerboard.  Returns mismatch count (0 = pass).
 */
int render_cone_verify(void);

/*
 * render_radar_verify - host-only self-check that the radar draws its bezel and
 * places the rookie blip at the scaled tile position.  Returns mismatch count.
 */
int render_radar_verify(void);

/*
 * render_ambience_verify - host-only self-check that the map ambience draws a
 * pulse-ring on evidence/extraction tiles and leaves plain floor untouched.
 * Returns mismatch count (0 = pass).
 */
int render_ambience_verify(void);

/*
 * render_tileblit_verify - host-only self-check that the blitter map-tile path
 * (pl_tile_blit) draws a tile byte-for-byte identically to the CPU planar copy.
 * Returns mismatch count (0 = pass).
 */
int render_tileblit_verify(void);

/*
 * render_teletype_verify - host-only self-check for the boot intro: the brief
 * is typing after ~60 frames, the stamp is absent until the text lands, and
 * present after.  Returns mismatch count (0 = pass).
 */
int render_teletype_verify(void);

/*
 * render_marker_verify - host-only self-check for the order-target crosshair:
 * drawn (in the right colour) on an active targeted order, hidden for
 * self-targeted verbs and reached targets.  Returns mismatch count.
 */
int render_marker_verify(void);

/*
 * render_bands_verify - host-only self-check for the copper scanline bands:
 * overrides land on their rows and snap back, the game set clears per frame
 * and re-arms as the alarm pulse, and the title composes its gradient sky.
 * Returns mismatch count (0 = pass).
 */
int render_bands_verify(void);

/*
 * render_text_verify - host-only self-check that the byte-wise fast text path
 * is pixel-identical to the per-pixel reference at every horizontal shift and
 * at the screen edge.  Returns mismatch count (0 = pass).
 */
int render_text_verify(void);

/*
 * render_dither_verify - host-only self-check that the byte-wise ordered dither
 * is pixel-identical to the per-pixel reference across aligned/odd/clipped
 * rects and solid (ca==cb) fills.  Returns mismatch count (0 = pass).
 */
int render_dither_verify(void);

/*
 * render_campaign_fast_verify - host-only self-check that the selection fast
 * path (render_campaign_select) is pixel-identical to a full page repaint.
 * Returns mismatch count (0 = pass).
 */
int render_campaign_fast_verify(void);

/*
 * render_rect_verify - host-only self-check that the BLITTER rect path is
 * pixel-identical to the CPU one across word-aligned, odd-offset, narrow and
 * full-width rects.  Returns mismatch count (0 = pass).
 */
int render_rect_verify(void);

/*
 * render_objectives_verify - host-only self-check for the van's live objective
 * tracker: the status box is green when done, red when failed and hollow when
 * pending, hidden objectives are skipped, and the list stops at four rows.
 * Returns mismatch count (0 = pass).
 */
int render_objectives_verify(void);

/*
 * render_static_verify - host-only self-check that the 32-colour (5-bitplane)
 * static-screen path composes and engages: static mode turns on, the 32-colour
 * palette loads, the 5th bitplane is actually exercised (colours >= 16 used),
 * and returning to the game drops static mode.  Returns mismatch count.
 */
int render_static_verify(void);

/*
 * render_splash_verify - host-only self-check for the hero-art (.bwimg) display
 * path: a baked picture loads into the 5-bitplane static buffer, its own
 * palette reaches the copper, and the screen toggles cleanly.  Returns mismatch
 * count (0 = pass).
 */
int render_splash_verify(void);

/*
 * render_ending_verify - host-only self-check that the campaign epilogue's
 * aggregate verdict is computed correctly and that the screen composes on the
 * 5-bitplane path and toggles cleanly.  Returns mismatch count.
 */
int render_ending_verify(void);

/*
 * render_defeat_verify - host-only self-check that the defeat screen composes
 * on the 5-bitplane path and toggles cleanly.  Returns mismatch count.
 */
int render_defeat_verify(void);

/*
 * render_finalchoice_verify - host-only self-check that every road on the
 * endgame branch composes on the 4-plane path, the previewed ending title
 * matches the committed one, and the trust band flips the coda at the
 * threshold (Ending C stays trust-independent).  Returns mismatch count.
 */
int render_finalchoice_verify(void);

/*
 * render_dossier_verify - host-only self-check that the Board's dossier composes
 * across flag states and its reachable-roads readout agrees with the finale's
 * gating.  Returns mismatch count.
 */
int render_dossier_verify(void);

/*
 * render_controls_verify - host-only self-check that the controls/how-to-play
 * screen composes on the 5-bitplane path and toggles cleanly.  Returns mismatch
 * count (0 = pass).
 */
int render_controls_verify(void);

/*
 * render_intro_verify - host-only self-check for the live title: the palette
 * fade-in starts dim and ramps to full, and leaving the screen drops static
 * mode.  Returns mismatch count (0 = pass).
 */
int render_intro_verify(void);

/*
 * render_transition_verify - host-only self-check for the game-screen fade:
 * the fade maths (black at 0, unchanged at full) and the clamp.  Returns
 * mismatch count (0 = pass).
 */
int render_transition_verify(void);
#endif

#ifdef BW_DIAG
/*
 * render_diag_mark / render_diag_count - instrumented-build overlay: stamp a
 * phase marker byte / a 16-bit counter as fat pixel blocks into the bottom
 * rows of both game buffers, via plain CPU pokes (no blitter, no waits).
 * Reading the blocks off a frozen screen names the wedged phase.
 */
void render_diag_mark(u8 marker);
void render_diag_count(u16 counter);
void render_diag_kb(u8 code);
void render_diag_intent(u8 bits);
#endif

#endif /* BW_RENDERER_H */
