/*
 * renderer.c - Rendering implementation (PLATFORM FILE), milestone M2.
 *
 * Architecture (M2 bring-up): the drawing is a SHARED PORTABLE PLANAR
 * rasterizer.  render_rect / render_text / the tile blit all write into the
 * Amiga's native 4-bitplane format (u8 *s_planes[4]) with CPU bit operations -
 * the *same* code on both targets:
 *
 *   TARGET_HOST  : the bitplanes are plain memory; render_screenshot() decodes
 *                  them (planar -> chunky) to a PPM, so the exact planar
 *                  pipeline the Amiga runs is verifiable without an emulator.
 *   TARGET_AMIGA : the bitplanes live in CHIP RAM; a copper list displays them,
 *                  double-buffered, with the OS view taken over and restored.
 *
 * Tiles are stored planar (see tools/gentiles.py) so a tile draw is a
 * word-aligned planar copy - fast even by CPU.  The two hot whole-frame paths -
 * the per-frame chrome restore (render_begin_frame) and the full-screen clears
 * (render_clear) - run on the blitter (blt_copy / blt_fill: real $DFF0xx pokes
 * on the Amiga, a byte-exact software model on the host).  General rect/text
 * remain small CPU planar fills.  The high-level zone composition (status bar,
 * map, panels, debrief) is unchanged and target-blind.
 */
#include "renderer.h"
#include "version.h"
#include "wire.h"
#include "vanheat.h"
#include "counts.h"
#include "sparrow.h"
#include "combat.h"
#include "difficulty.h"
#include "tilemap.h"
#include "actors.h"
#include "ui_van.h"
#include "commands.h"
#include "evidence.h"
#include "mission.h"
#include "endings.h"
#include "mail.h"
#include "font8x8.h"

/* The in-game 16-colour noir palette ($0RGB).  Mirrors docs/04_ASSETS.md and
 * the bwmission PALETTE table. */
static const u16 s_palette_ingame[NUM_COLORS] = {
    0x0000, 0x0111, 0x0222, 0x0344, 0x0566, 0x0788, 0x0120, 0x0250,
    0x0481, 0x0530, 0x0a72, 0x0700, 0x0b20, 0x0320, 0x0556, 0x0abc
};

static u16 s_pal[32];
static u8  s_pal_count;

/* Screen-transition fade for the 4-plane game screens (van/action/debrief/
 * case-files): 0 = black, 16 = full.  Driven by the main loop so a new game
 * screen fades up from black; the 32-colour static screens fade via their own
 * path.  Applied at palette-delivery time (host PPM decode / Amiga game copper),
 * so it never disturbs the stored palette. */
static u8 s_game_fade = 16;

/* Scale one $0RGB colour by the fade level (level/16 per channel). */
static u16 fade_rgb(u16 rgb, u8 level)
{
    u16 r = (u16)((((rgb >> 8) & 0xF) * level) / 16);
    u16 g = (u16)((((rgb >> 4) & 0xF) * level) / 16);
    u16 b = (u16)((((rgb)      & 0xF) * level) / 16);
    return (u16)((r << 8) | (g << 4) | b);
}

void render_set_game_fade(u8 level)
{
    s_game_fade = (u8)(level > 16 ? 16 : level);
}

/* Mission tile graphics (planar TILE payload body), or NULL for flat colour. */
static const u8 *s_tiles;
static u8         s_tile_count;

void render_set_tiles(const void *tiles, u8 count)
{
    s_tiles = (const u8 *)tiles;
    s_tile_count = count;
}

/* Actor BOB sprites (SPGR payload body: n_types, n_frames, then 160 bytes per
 * sprite), or NULL for the old flat colour-block markers.  Laid out as a short
 * walk cycle per archetype - sprite index = type * SPRITE_FRAMES + frame. */
static const u8 *s_sprites;
static u8         s_sprite_count;       /* number of archetypes (n_types) */

void render_set_sprites(const void *sprites, u8 count)
{
    s_sprites = (const u8 *)sprites;
    s_sprite_count = count;
}

/* Rookie portrait bank (PORT payload: count, pad, then 1024 chunky bytes each),
 * or NULL.  Chunky (colour 0 transparent), CPU-composited into the vitals panel;
 * needs no chip RAM, so the loader binds it straight from the mission buffer. */
static const u8 *s_portraits;
static u8         s_portrait_count;

void render_set_portraits(const void *portraits, u8 count)
{
    s_portraits = (const u8 *)portraits;
    s_portrait_count = count;
}

/* HUD icon bank (tools/genicons.py): 8x8 chunky glyphs, colour 0 transparent,
 * the same in-game palette - the status strip's readouts as icons instead of
 * cryptic two-letter tags.  Shared, CPU-composited, no chip RAM. */
#define ICON_DIM 8
/* Icon order in the bank (tools/genicons.py). */
enum { ICON_CLOCK, ICON_REEL, ICON_FLAME, ICON_EYE, ICON_FOLDER, ICON_EAR };
static const u8 *s_icons;
static u8         s_icon_count;

void render_set_icons(const void *icons, u8 count)
{
    s_icons = (const u8 *)icons;
    s_icon_count = count;
}

#define PORTRAIT_W 32
#define PORTRAIT_H 32
#define PORTRAIT_SUSPECT_BASE 5         /* portraits 0..4 rookie, 5.. suspects */

#define SPRITE_BYTES  160               /* 128 planar colour + 32 mask */
#define SPRITE_DIRS   4                 /* facing: S, N, E, W          */
#define SPRITE_FRAMES 3                 /* STAND, WALK1, WALK2         */
#define SPRITE_BASE_TYPES 7             /* NONE..WITNESS; extra slots = suspect variants */

/* Fold the 8-way actor heading into the 4 sprite facings (bank order S,N,E,W);
 * diagonals read best as a side profile, so they map to E/W. */
static u8 bob_facing(u8 dir)
{
    switch (dir) {
        case DIR_N:                        return 1;   /* N (back)  */
        case DIR_E: case DIR_NE: case DIR_SE: return 2;   /* E (right) */
        case DIR_W: case DIR_NW: case DIR_SW: return 3;   /* W (left)  */
        default:                           return 0;   /* S (front) */
    }
}

/* Per-actor walk animation: remember each actor's last tile and keep a small
 * "still moving" countdown, so the legs keep swinging between discrete tile
 * steps and settle to STAND when the actor stops. */
static u8  s_anim_ptx[MAX_ACTORS];
static u8  s_anim_pty[MAX_ACTORS];
static u8  s_anim_move[MAX_ACTORS];
static u16 s_anim_tick;

/* Pick the walk frame: STAND (0) when still, else WALK1/WALK2 alternating on
 * the animation phase, offset per actor so they don't march in lockstep. */
static u8 bob_walk_frame(u8 moving, u16 phase, u8 idx)
{
    if (!moving) return 0;
    return (u8)(1 + (((phase >> 2) + idx) & 1));
}

/* Bumped when a mission (re)starts so per-tick render caches invalidate. */
static u16 s_world_gen;

/* Sync the animation trackers to the actors' current tiles (no false motion).
 * Called on mission start and before staged screenshots. */
void render_anim_reset(void)
{
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        s_anim_ptx[i] = g_game.actors[i].tx;
        s_anim_pty[i] = g_game.actors[i].ty;
        s_anim_move[i] = 0;
    }
    s_anim_tick = 0;
    s_world_gen++;
    render_radar_invalidate();       /* new mission/map: recompose the plaque */
}

/* ========================================================================= *
 * PLANAR BACKEND (portable): draws into the 4-bitplane back buffer.
 * s_planes / s_bg_planes are bound per target (host memory vs chip RAM).
 *
 * The game buffers are ROW-INTERLEAVED: the four planes' copies of screen row
 * y sit back to back (row0.p0, row0.p1, .. row0.p3, row1.p0, ..), so plane p's
 * base pointer is buffer + p*ROWB and every row stride is GROWB.  That makes a
 * 16x16 tile ONE blit (64 consecutive 1-word lines at a constant modulo)
 * instead of four - the layout every commercial Amiga game shipped.  The
 * 5-plane static screens keep the simple plane-major layout (composed once,
 * never blitted per frame).
 * ========================================================================= */
#define ROWB  BYTES_PER_ROW             /* 40 bytes per single-plane row  */
#define GROWB (BYTES_PER_ROW * BPLANES) /* interleaved row stride (160)   */

static u8 *s_planes[BPLANES];           /* current back buffer planes   */
static u8 *s_bg_planes[BPLANES];        /* clean chrome background planes*/

/* CPU barrier against an in-flight blit; see the blitter notes further down. */
static void blit_sync(void);

/* Set one pixel to palette index 'c' across all four planes. */
static void pl_pset(u8 *const *pl, int x, int y, u8 c)
{
    int off = y * GROWB + (x >> 3);
    u8 bit = (u8)(0x80 >> (x & 7));
    int p;
    for (p = 0; p < BPLANES; ++p) {
        if ((c >> p) & 1) pl[p][off] |= bit;
        else              pl[p][off] &= (u8)~bit;
    }
}

/* Fill a rectangle in colour 'c'; full interior bytes are written directly and
 * only the left/right edge bytes are masked, so this is cheap enough by CPU. */
static void pl_rect(u8 *const *pl, int x, int y, int w, int h, u8 c)
{
    int yy, p;
    u8 setb[BPLANES];
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    for (p = 0; p < BPLANES; ++p) setb[p] = ((c >> p) & 1) ? 0xFF : 0x00;

    for (yy = 0; yy < h; ++yy) {
        int dy = y + yy;
        int xl = x, xr = x + w - 1;
        int bl = xl >> 3, br = xr >> 3;
        int off = dy * GROWB;
        int b;
        if (bl == br) {
            u8 mask = 0;
            for (b = xl; b <= xr; ++b) mask |= (u8)(0x80 >> (b & 7));
            for (p = 0; p < BPLANES; ++p)
                pl[p][off + bl] = (u8)((pl[p][off + bl] & ~mask) | (setb[p] & mask));
        } else {
            u8 lmask = 0, rmask = 0;
            for (b = xl; b < (bl + 1) * 8; ++b) lmask |= (u8)(0x80 >> (b & 7));
            for (b = (br << 3); b <= xr; ++b)   rmask |= (u8)(0x80 >> (b & 7));
            for (p = 0; p < BPLANES; ++p) {
                int bb;
                pl[p][off + bl] = (u8)((pl[p][off + bl] & ~lmask) | (setb[p] & lmask));
                for (bb = bl + 1; bb < br; ++bb) pl[p][off + bb] = setb[p];
                pl[p][off + br] = (u8)((pl[p][off + br] & ~rmask) | (setb[p] & rmask));
            }
        }
    }
}

/* Per-pixel glyph draw - the exact-clipping reference path, kept for glyphs
 * that straddle the screen edge (and as the oracle for render_text_verify). */
static void pl_glyph_slow(u8 *const *pl, int cx, int y,
                          const unsigned char *gly, u8 c)
{
    int row, bit;
    for (row = 0; row < 8; ++row) {
        int dy = y + row;
        if (dy < 0 || dy >= SCREEN_H) continue;
        for (bit = 0; bit < 8; ++bit) {
            if (gly[row] & (0x80 >> bit)) {
                int dx = cx + bit;
                if (dx >= 0 && dx < SCREEN_W) pl_pset(pl, dx, dy, c);
            }
        }
    }
}

/* Draw a NUL-terminated string with the 8x8 font.  Glyph pixels land as
 * colour 'c', background pixels stay untouched (transparent font).  The hot
 * path works a whole glyph row per plane in one or two byte ops: OR the row
 * pattern into planes whose colour bit is set, AND it out of the others -
 * roughly ten times cheaper on a 68000 than the old per-pixel loop, and this
 * text is most of what the van redraws every frame. */
static void pl_text(u8 *const *pl, int x, int y, const char *s, u8 c)
{
    int cx = x;
    for (; s != NULL && *s; ++s, cx += 8) {
        unsigned char ch = (unsigned char)*s;
        const unsigned char *gly;
        int row, sh, bytep;
        if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) ch = '?';
        gly = font8x8[ch - FONT_FIRST];
        if (cx < 0 || cx + 8 > SCREEN_W) {         /* edge glyph: exact clip */
            pl_glyph_slow(pl, cx, y, gly, c);
            continue;
        }
        bytep = cx >> 3;
        sh = cx & 7;
        for (row = 0; row < 8; ++row) {
            int dy = y + row, off, p;
            u8 g = gly[row];
            if (g == 0 || dy < 0 || dy >= SCREEN_H) continue;
            off = dy * GROWB + bytep;
            if (sh == 0) {                          /* byte-aligned glyph */
                for (p = 0; p < BPLANES; ++p) {
                    if ((c >> p) & 1) pl[p][off] |= g;
                    else              pl[p][off] &= (u8)~g;
                }
            } else {                                /* split across two bytes */
                u8 gl = (u8)(g >> sh), gr = (u8)(g << (8 - sh));
                for (p = 0; p < BPLANES; ++p) {
                    if ((c >> p) & 1) {
                        pl[p][off]     |= gl;
                        pl[p][off + 1] |= gr;
                    } else {
                        pl[p][off]     &= (u8)~gl;
                        pl[p][off + 1] &= (u8)~gr;
                    }
                }
            }
        }
    }
}

/* Copy one 16x16 planar tile at (px,py) by CPU.  px is tile-aligned (multiple
 * of 16), hence word-aligned, so each row is a straight 2-byte copy.  Tile
 * data is row-interleaved exactly like the screen (16 rows x 4 planes x 1
 * word), so the fast path below is one straight 64-word run.  'dim' checker-
 * darkens remembered (fog) tiles. */
static void pl_tile(u8 *const *pl, int px, int py, u8 tile, int dim)
{
    const u8 *src = s_tiles + 2 + (u16)tile * 128;
    int p, row;
    int colb = px >> 3;
    for (row = 0; row < 16; ++row) {
        int dy = py + row, off;
        u8 m = 0xFF;
        if (dy < 0 || dy >= SCREEN_H) { src += 2 * BPLANES; continue; }
        if (dim) m = (u8)((row & 1) ? 0xAA : 0x55);   /* darken dither */
        off = dy * GROWB + colb;
        for (p = 0; p < BPLANES; ++p, src += 2) {
            pl[p][off]     = (u8)(src[0] & m);
            pl[p][off + 1] = (u8)(src[1] & m);
        }
    }
}

/* Cookie-cut BOB: composite one 16x16 masked sprite at (px,py).  px is tile-
 * aligned (multiple of 16 -> word-aligned), so each plane row is one 16-bit
 * word: dst = (dst & ~mask) | (src & mask).  This is exactly the Amiga BOB
 * blit's minterm 0x0FCA (D=(A&B)|(~A&C), A=mask B=src C=dst) done by CPU - fast
 * for a 16x16 area, and identical on host and Amiga so it verifies on the host.
 * Rows off-screen are clipped. */
static void pl_bob(u8 *const *pl, int px, int py, u8 sprite)
{
    const u8 *src  = s_sprites + 2 + (u16)sprite * SPRITE_BYTES;
    const u8 *mask = src + 128;         /* colour data is row-interleaved */
    int p, row;
    int colb = px >> 3;
    blit_sync();                    /* composites onto freshly-blitted tiles */
    for (row = 0; row < 16; ++row) {
        int dy = py + row, off;
        u8 mhi, mlo;
        if (dy < 0 || dy >= SCREEN_H) { src += 2 * BPLANES; continue; }
        mhi = mask[row * 2];
        mlo = mask[row * 2 + 1];
        off = dy * GROWB + colb;
        for (p = 0; p < BPLANES; ++p, src += 2) {
            pl[p][off]     = (u8)((pl[p][off]     & ~mhi) | (src[0] & mhi));
            pl[p][off + 1] = (u8)((pl[p][off + 1] & ~mlo) | (src[1] & mlo));
        }
    }
}

/* Composite a 32x32 chunky rookie portrait at (px,py), colour 0 transparent.
 * The row offset is computed once per row (not per pixel); the bit mask just
 * rotates as x walks the row. */
static void pl_portrait(int px, int py, u8 which)
{
    const u8 *img = s_portraits + 2 + (u16)which * (PORTRAIT_W * PORTRAIT_H);
    int y, x, p;
    blit_sync();
    for (y = 0; y < PORTRAIT_H; ++y) {
        const u8 *row = img + y * PORTRAIT_W;
        int dy = py + y, rowoff;
        if (dy < 0 || dy >= SCREEN_H) continue;
        rowoff = dy * GROWB;
        for (x = 0; x < PORTRAIT_W; ++x) {
            u8 c = row[x];
            int dx = px + x, off;
            u8 bit;
            if (!c || dx < 0 || dx >= SCREEN_W) continue;
            off = rowoff + (dx >> 3);
            bit = (u8)(0x80 >> (dx & 7));
            for (p = 0; p < BPLANES; ++p) {
                if ((c >> p) & 1) s_planes[p][off] |= bit;
                else              s_planes[p][off] &= (u8)~bit;
            }
        }
    }
}

/* Composite one 8x8 HUD icon (colour 0 keyed transparent) into the game planes.
 * Same chunky path as the portrait, just 8x8 - a handful of these per frame in
 * the status strip is negligible. */
void render_icon(int px, int py, u8 which)
{
    const u8 *img;
    int y, x, p;
    if (s_icons == NULL || which >= s_icon_count) return;
    img = s_icons + 2 + (u16)which * (ICON_DIM * ICON_DIM);
    blit_sync();
    for (y = 0; y < ICON_DIM; ++y) {
        const u8 *row = img + y * ICON_DIM;
        int dy = py + y, rowoff;
        if (dy < 0 || dy >= SCREEN_H) continue;
        rowoff = dy * GROWB;
        for (x = 0; x < ICON_DIM; ++x) {
            u8 c = row[x];
            int dx = px + x, off;
            u8 bit;
            if (!c || dx < 0 || dx >= SCREEN_W) continue;
            off = rowoff + (dx >> 3);
            bit = (u8)(0x80 >> (dx & 7));
            for (p = 0; p < BPLANES; ++p) {
                if ((c >> p) & 1) s_planes[p][off] |= bit;
                else              s_planes[p][off] &= (u8)~bit;
            }
        }
    }
}

/* Public primitives + the tile wrapper the map viewport calls.  Both are CPU
 * read-modify-writes into plane memory, so they wait out any in-flight blit. */
void render_rect(int x, int y, int w, int h, u8 color) { blit_sync(); pl_rect(s_planes, x, y, w, h, color); }
void render_text(int x, int y, const char *s, u8 color) { blit_sync(); pl_text(s_planes, x, y, s, color); }

/* Ordered 50% dither into the 4-plane game buffer - background texture and
 * soft panels the 16-colour ramp can't hold otherwise (matches spl_dither on
 * the static screens).  A menu-only cost; the dirty-flag gate keeps it off
 * the per-frame path. */
void render_dither(int x, int y, int w, int h, u8 ca, u8 cb)
{
    int yy, xx;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    blit_sync();
    for (yy = 0; yy < h; ++yy)
        for (xx = 0; xx < w; ++xx)
            pl_pset(s_planes, x + xx, y + yy,
                    (u8)(((x + xx + y + yy) & 1) ? ca : cb));
}

/* A bevelled panel: fill, a lit top-left edge and a dark bottom-right edge -
 * the raised-console look the menus use for depth. */
void render_frame(int x, int y, int w, int h, u8 fill, u8 light, u8 dark)
{
    render_rect(x, y, w, h, fill);
    render_rect(x, y, w, 1, light);
    render_rect(x, y, 1, h, light);
    render_rect(x, y + h - 1, w, 1, dark);
    render_rect(x + w - 1, y, 1, h, dark);
}

/* The hot map path: a fully-visible, undimmed tile draws through the blitter
 * (one 1-word x 16-line copy per plane); dimmed (fog) or edge-clipped tiles
 * fall back to the CPU planar copy that can mask/clip per row. */
static void pl_tile_blit(int px, int py, u8 tile);
static void render_tile(int px, int py, u8 tile, int dim)
{
    if (!dim && px >= 0 && px + TILE_SIZE <= SCREEN_W &&
        py >= 0 && py + TILE_SIZE <= SCREEN_H)
        pl_tile_blit(px, py, tile);
    else
        pl_tile(s_planes, px, py, tile, dim);
}

/* Blitter primitives (defined per target below): a rectangular word-copy and a
 * rectangular word-fill.  On Amiga they program the blitter; on host they are a
 * faithful software model, so the same descriptors are verified byte-for-byte
 * (see the blitter self-tests in main.c).  'words' is width in 16-bit words,
 * 'lines' the height, mods are per-line byte strides added after each line.
 *
 * Asynchronous discipline: a blt_* call returns as soon as the blitter is
 * programmed (it only waits for the PREVIOUS blit to finish).  Before the CPU
 * reads or read-modify-writes plane memory it must call blit_sync(), which
 * waits out any blit still in flight.  Blit-to-blit needs no sync (each call
 * WaitBlits before touching the registers), and the per-tile CPU fallback
 * (pl_tile) is exempt by construction: every tile cell owns disjoint words, so
 * it can never race a queued tile blit.  On the host the model is synchronous
 * and blit_sync is a no-op - same call sites, same semantics. */
static void blt_copy(u8 *dst, const u8 *src, int words, int lines, int dmod, int smod);
static void blt_fill(u8 *dst, u16 value, int words, int lines, int dmod);

/* Set when render_end_frame already kicked the next frame's chrome restore
 * (it runs on the blitter while the CPU executes the logic tick). */
static u8 s_restored;

/* Blit one 16x16 planar tile via the blitter - as ONE blit.  px is tile-
 * aligned (word-aligned) and both the tile data and the screen are row-
 * interleaved, so all four planes are 64 consecutive 1-word lines: 64
 * contiguous source words (smod 0) landing one word per interleaved row
 * (dmod ROWB-2).  Same descriptor on host (software model) and Amiga. */
static void pl_tile_blit(int px, int py, u8 tile)
{
    const u8 *src = s_tiles + 2 + (u16)tile * 128;
    blt_copy(s_planes[0] + py * GROWB + (px >> 3), src,
             1, 16 * BPLANES, ROWB - 2, 0);
}

/* A 32-colour (5-bitplane) static screen may be showing; leaving it (returning
 * to the 4-plane game) restores the game display.  Defined per target. */
static int         s_static_active;
static StaticScreen s_static_shown;
static void static_leave(void);

/* --- Copper scanline bands ----------------------------------------------- *
 * Per-scanline palette overrides (see CopperBand in renderer.h).  The game
 * keeps its own small set (re-armed per frame, e.g. the alarm pulse on the
 * status bar) and each static screen composes one (the gradient skies).  On
 * the Amiga they become WAIT/MOVE pairs in the matching copper list; on the
 * host render_screenshot applies them row by row through band_step(). */
#define GAME_BANDS_MAX   8
#define STATIC_BANDS_MAX 28
static CopperBand s_gbands[GAME_BANDS_MAX];
static u8         s_gband_count;
static CopperBand s_sbands[STATIC_BANDS_MAX];
static u8         s_sband_count;

void render_set_copper_bands(const CopperBand *bands, u8 count)
{
    u8 i;
    if (count > GAME_BANDS_MAX) count = GAME_BANDS_MAX;
    for (i = 0; i < count; ++i) s_gbands[i] = bands[i];
    s_gband_count = (u8)(bands != NULL ? count : 0);
}

/* Install a static screen's band table (called from the compose functions). */
static void static_set_bands(const CopperBand *bands, u8 count)
{
    u8 i;
    if (count > STATIC_BANDS_MAX) count = STATIC_BANDS_MAX;
    for (i = 0; i < count; ++i) s_sbands[i] = bands[i];
    s_sband_count = (u8)(bands != NULL ? count : 0);
}

/* Advance the band cursor *bi to row y, applying due overrides to pal[].
 * 'faded' pre-fades the override (static path; the game path fades whole
 * pixels later so its overrides stay raw). */
static void band_step(u16 *pal, const CopperBand *bands, u8 nb, int *bi,
                      int y, int fade_level)
{
    while (*bi < nb && bands[*bi].y <= y) {
        u16 rgb = bands[*bi].rgb;
        if (fade_level >= 0) rgb = fade_rgb(rgb, (u8)fade_level);
        pal[bands[*bi].index] = rgb;
        (*bi)++;
    }
}

/* Live-intro animation state: a palette fade-in, a blinking prompt, and a spark
 * running along the title's wire.  static_pal_load delivers a (faded) palette
 * per target - to s_pal on the host, to the static copper on the Amiga. */
static u8  s_fade;                       /* 0..16 fade level                  */
static u16 s_sframe;                     /* static-screen frame counter        */
static int s_spark_prev;                 /* last spark x on the wire (-1 none)  */
#define RAIN_DROPS 26
static u8  s_rain_py[RAIN_DROPS];        /* last y of each raindrop            */
static u8  s_rain_bg[RAIN_DROPS][3];     /* background it covered (to restore) */
static void static_pal_load(const u16 *pal);

/* Restore the back buffer from the clean chrome each frame.  The back and
 * background buffers are each one contiguous FRAME_SIZE block (the four planes
 * sit BPL_SIZE apart inside it), so the whole 4-plane restore is a SINGLE
 * 20-word x 1024-line blit - one setup instead of four, and on the Amiga
 * render_end_frame usually kicked it during the previous logic tick, making
 * the restore effectively free by the time drawing starts. */
void render_begin_frame(void)
{
    static_leave();                     /* back to the 4-plane game display */
    s_gband_count = 0;                  /* bands re-arm per frame (or stay off) */
    if (s_restored) {                   /* already restored off-frame */
        s_restored = 0;
        return;                         /* first CPU primitive blit_syncs */
    }
    blt_copy(s_planes[0], s_bg_planes[0], ROWB / 2, SCREEN_H * BPLANES, 0, 0);
}

/* Clear the whole screen to a palette colour via a blitter fill per plane.
 * With the interleaved layout a plane's rows sit GROWB apart, so each fill
 * skips the other three planes' rows via the destination modulo. */
static void render_clear(u8 color)
{
    int p;
    for (p = 0; p < BPLANES; ++p) {
        blt_fill(s_planes[p], (u16)(((color >> p) & 1) ? 0xFFFF : 0x0000),
                 ROWB / 2, SCREEN_H, GROWB - ROWB);
    }
}

/* ========================================================================= *
 * Zone rectangles (TDD section 4)
 * ========================================================================= */
#define ZSB_X 0
#define ZSB_Y 0
#define ZSB_W SCREEN_W
#define ZSB_H 8
#define ZM2_X 192
#define ZM2_Y 8
#define ZM2_W 128
#define ZM2_H 48
#define ZWIRE_X 192
#define ZWIRE_Y 56
#define ZWIRE_W 128
#define ZWIRE_H 60
#define ZM3_X 192
#define ZM3_Y 116
#define ZM3_W 128
#define ZM3_H 52
#define ZM4_X 0
#define ZM4_Y 168
#define ZM4_W 192
#define ZM4_H 88

/* Forward decls for CRT effects used by the blackout overlay (defined below). */
static void render_crt_noise(int x, int y, int w, int h, int specks);

/* ========================================================================= *
 * SMALL PORTABLE FORMAT HELPERS
 * ========================================================================= */
static void fmt_uint(char *buf, u16 v)
{
    char tmp[6];
    int n = 0, i = 0;
    if (v == 0) { buf[0] = '0'; buf[1] = 0; return; }
    while (v > 0 && n < 6) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) buf[i++] = tmp[--n];
    buf[i] = 0;
}

static void fmt_time(char *buf, u16 secs)
{
    u16 m = secs / 60, s = secs % 60;
    buf[0] = (char)('0' + (m / 10) % 10);
    buf[1] = (char)('0' + m % 10);
    buf[2] = ':';
    buf[3] = (char)('0' + s / 10);
    buf[4] = (char)('0' + s % 10);
    buf[5] = 0;
}

/* ========================================================================= *
 * PORTABLE COMPOSITION  (built on render_rect / render_text / render_tile)
 * ========================================================================= */
static u8 tile_color(const MapCell *c, int live)
{
    if (c->flags & TF_EXIT)     return 8;
    if (c->flags & TF_EVIDENCE) return 10;
    if (c->flags & TF_DOOR)     return 9;
    if (c->flags & TF_COVER)    return 6;
    if (c->flags & TF_SOLID)    return (u8)(live ? 3 : 2);
    if (c->flags & TF_SHADOW)   return 1;
    return (u8)(live ? 4 : 2);
}

static void gauge(int x, int y, int w, int h, int val, int maxv, u8 frame, u8 fill)
{
    int fw;
    render_rect(x, y, w, h, frame);
    render_rect(x + 1, y + 1, w - 2, h - 2, 0);
    if (maxv <= 0) return;
    fw = ((w - 2) * val) / maxv;
    if (fw < 0) fw = 0;
    if (fw > w - 2) fw = w - 2;
    if (fw > 0) render_rect(x + 1, y + 1, fw, h - 2, fill);
}

void render_status_bar(void)
{
    char buf[8];
    u16 secs = (u16)(g_game.mission_clock / TICKS_PER_SEC);

    /* Hot building: the status-bar strip pulses red via two copper bands -
     * colour 2 turns a breathing red at row 0 and snaps back at row 8, so
     * every other colour-2 surface on screen is untouched.  Zero draw cost. */
    if (g_game.alarm >= 120) {
        static const u16 k_pulse[8] = { 0x300, 0x500, 0x800, 0xA00,
                                        0xC11, 0xA00, 0x800, 0x500 };
        static u8 ph;
        CopperBand b[2];
        b[0].y = 0;      b[0].index = 2; b[0].rgb = k_pulse[(ph >> 2) & 7];
        b[1].y = ZSB_H;  b[1].index = 2; b[1].rgb = s_palette_ingame[2];
        ph++;
        render_set_copper_bands(b, 2);
    }

    render_rect(ZSB_X, ZSB_Y, ZSB_W, ZSB_H, 2);
    /* Icon-led readouts: a clock, tape reel, heat flame, watching eye and
     * evidence folder replace the old cryptic TIME/TAPE/HT/SU/EV tags, so the
     * strip reads at a glance.  A missing icon bank falls back to nothing (the
     * value still shows), so the HUD degrades gracefully. */
    render_icon(2, 0, ICON_CLOCK);
    fmt_time(buf, secs);
    render_text(14, 0, buf, 15);
    /* The reel: the number that matters.  White while roomy, amber under a
     * minute, alarm red under fifteen seconds; a red dot while recording. */
    render_icon(66, 0, ICON_REEL);
    if (wire_tape_total() > 0) {
        u16 tl = wire_tape_left();
        fmt_time(buf, tl);
        render_text(78, 0, buf,
                    (u8)(tl < 15 ? 12 : tl < 60 ? 10 : 15));
        if (wire_recording() && ((g_game.mission_clock >> 3) & 1u)) {
            render_rect(120, 1, 4, 6, 12);
        }
    } else {
        render_text(78, 0, "--:--", 3);
    }
    /* HEAT: the van's own exposure - amber climbing, red once it can be made
     * (stress moved to the AGENT panel to make room for the van's own risk). */
    render_icon(160, 0, ICON_FLAME);
    gauge(172, 1, 36, 6, vanheat_level(), METER_MAX, 5,
          (u8)(vanheat_level() >= VANHEAT_MADE_AT ? 12 : 10));
    render_icon(216, 0, ICON_EYE);
    gauge(228, 1, 36, 6, g_game.alarm, METER_MAX, 5,
          (u8)(g_game.alarm >= SUSPICION_ALARM ? 12 : 10));
    render_icon(280, 0, ICON_FOLDER);
    fmt_uint(buf, g_game.evidence_score);
    render_text(292, 0, buf, 8);
    if (g_game.flags & GF_ACTION_MODE) {
        render_rect(84, 0, 152, 8, 12);
        render_text(92, 0, "* DIRECT CONTROL *", 15);
    }
}

/* The legality window (doc 05 M06): a boxed countdown at the viewport's top-
 * left while a warrant is live - white, amber under a minute, then a red VOID
 * blink once seizures turn to burglary.  Only drawn on warrant ops. */
void render_warrant_hud(void)
{
    char buf[8];
    u16 ws;
    int valid, blink;
    u8 tcol;
    if (!warrant_active()) {
        return;
    }
    ws = warrant_secs_left();
    valid = ws > 0;
    blink = (int)((g_game.mission_clock >> 3) & 1u);
    tcol = (u8)(!valid ? 12 : ws < 60 ? 10 : 15);
    render_rect(VIEW_X + 2, VIEW_Y + 2, 62, 11, 0);
    render_rect(VIEW_X + 2, VIEW_Y + 2, 62, 1, (u8)(valid ? 6 : 12));
    render_text(VIEW_X + 5, VIEW_Y + 4, "WRT", 7);
    if (valid) {
        fmt_time(buf, ws);
        render_text(VIEW_X + 28, VIEW_Y + 4, buf, tcol);
    } else if (blink) {
        render_text(VIEW_X + 28, VIEW_Y + 4, "VOID", 12);
    }
}

/* The relocation blackout: the whole console goes dark while the van moves.
 * The map viewport and the three right-column monitors fill with static; a
 * countdown says how long the handler stays blind.  Drawn instead of the
 * live map + panels (see ui_van.c). */
void render_van_blackout(void)
{
    char buf[8];
    u16 secs = vanheat_blackout_left();
    int cy = VIEW_Y + VIEW_H / 2;

    /* Map viewport: black + heavy snow. */
    render_rect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, 0);
    render_crt_noise(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, 140);
    render_rect(VIEW_X + 20, cy - 16, VIEW_W - 40, 32, 0);
    render_rect(VIEW_X + 20, cy - 16, VIEW_W - 40, 1, 12);
    render_rect(VIEW_X + 20, cy + 15, VIEW_W - 40, 1, 12);
    render_text(VIEW_X + 46, cy - 10, "RELOCATING", 12);
    buf[0] = '0'; buf[1] = ':';
    buf[2] = (char)('0' + (secs / 10) % 10);
    buf[3] = (char)('0' + secs % 10);
    buf[4] = 0;
    render_text(VIEW_X + 58, cy + 2, "DARK  ", 7);
    render_text(VIEW_X + 106, cy + 2, buf, 15);

    /* Right-column monitors: dead static, "SIGNAL DARK". */
    render_rect(ZM2_X + 2, ZM2_Y + 10, ZM2_W - 4, ZM2_H - 12, 0);
    render_crt_noise(ZM2_X + 2, ZM2_Y + 10, ZM2_W - 4, ZM2_H - 12, 40);
    render_text(ZM2_X + 4, ZM2_Y + 1, "CAM 2", 3);
    render_text(ZM2_X + 20, ZM2_Y + 22, "NO FEED", 3);
    render_rect(ZWIRE_X + 2, ZWIRE_Y + 10, ZWIRE_W - 4, ZWIRE_H - 12, 0);
    render_crt_noise(ZWIRE_X + 2, ZWIRE_Y + 10, ZWIRE_W - 4, ZWIRE_H - 12, 40);
    render_text(ZWIRE_X + 4, ZWIRE_Y + 1, "WIRE", 3);
    render_text(ZWIRE_X + 16, ZWIRE_Y + 28, "SIGNAL DARK", 3);
    render_rect(ZM3_X + 2, ZM3_Y + 10, ZM3_W - 4, ZM3_H - 12, 0);
    render_crt_noise(ZM3_X + 2, ZM3_Y + 10, ZM3_W - 4, ZM3_H - 12, 30);
    render_text(ZM3_X + 4, ZM3_Y + 1, "AGENT", 3);
    render_text(ZM3_X + 20, ZM3_Y + 26, "OFF COMMS", 3);
}

/* The "van made" modal banner over the map: the one hard choice. */
void render_van_made(void)
{
    int by = VIEW_Y + VIEW_H / 2 - 14;
    render_rect(VIEW_X + 8, by, VIEW_W - 16, 30, 0);
    render_rect(VIEW_X + 8, by, VIEW_W - 16, 1, 12);
    render_rect(VIEW_X + 8, by + 29, VIEW_W - 16, 1, 12);
    render_text(VIEW_X + 62, by + 4, "VAN MADE", 12);
    render_text(VIEW_X + 18, by + 16, "FIRE RELOCATE  ESC HOLD",
                (u8)(((g_game.mission_clock >> 2) & 1u) ? 15 : 10));
}

/* Bumped whenever the map cache below repaints; the vision-cone cache keys
 * on it so cones rebuild exactly when the ground they sit on changed. */
static u16 s_view_gen;

/* The map viewport is CACHED IN THE BACKGROUND BUFFER.  The chrome restore
 * blit already rewrites the whole screen from that buffer every frame, so
 * tiles that live there cost NOTHING per frame - repainting all 120 visible
 * 16x16 tiles at render rate (the old way) was the single biggest CPU load
 * on a real 68000, and it painted over pixels the restore blit had just
 * delivered.  A cheap hash walk of the visible cells (tile + fog + camera)
 * detects actual change; only then does the cache repaint, and a single
 * rectangle blit brings the fresh tiles into the CURRENT back buffer so the
 * change shows this frame, not next. */
void render_map_viewport(void)
{
    static u32 s_map_key = 0xFFFFFFFFu;
    u32 key = 0x811C9DC5u ^ ((u32)g_game.cam_tx << 24)
                          ^ ((u32)g_game.cam_ty << 16)
                          ^ ((u32)s_world_gen << 1);
    int vx, vy;
    for (vy = 0; vy < VIEW_TILES_H; ++vy) {
        for (vx = 0; vx < VIEW_TILES_W; ++vx) {
            MapCell *c = tilemap_cell(g_game.cam_tx + vx, g_game.cam_ty + vy);
            key = key * 33u + (c != NULL ? ((u32)c->tile << 2) | c->fog : 7u);
        }
    }
    if (key == s_map_key) {
        return;                 /* the restore blit carries the tiles */
    }
    s_map_key = key;
    s_view_gen++;
    for (vy = 0; vy < VIEW_TILES_H; ++vy) {
        for (vx = 0; vx < VIEW_TILES_W; ++vx) {
            int tx = g_game.cam_tx + vx;
            int ty = g_game.cam_ty + vy;
            int px = VIEW_X + vx * TILE_SIZE;
            int py = VIEW_Y + vy * TILE_SIZE;
            MapCell *c = tilemap_cell(tx, ty);
            if (c == NULL || c->fog == FOG_UNSEEN) {
                pl_rect(s_bg_planes, px, py, TILE_SIZE, TILE_SIZE, 0);
                continue;
            }
            if (s_tiles != NULL && c->tile < s_tile_count) {
                if (c->fog == FOG_LIVE) {
                    /* full tile, no dim: one blit straight into the cache */
                    const u8 *src = s_tiles + 2 + (u16)c->tile * 128;
                    blt_copy(s_bg_planes[0] + py * GROWB + (px >> 3), src,
                             1, 16 * BPLANES, ROWB - 2, 0);
                } else {
                    pl_tile(s_bg_planes, px, py, c->tile, 1);
                }
            } else {
                pl_rect(s_bg_planes, px, py, TILE_SIZE, TILE_SIZE,
                        tile_color(c, c->fog == FOG_LIVE));
                pl_rect(s_bg_planes, px + TILE_SIZE - 1, py, 1, TILE_SIZE, 1);
                pl_rect(s_bg_planes, px, py + TILE_SIZE - 1, TILE_SIZE, 1, 1);
            }
        }
    }
    /* Bring the fresh cache into the back buffer being drawn right now (the
     * frame's restore already ran with the OLD background). */
    blt_copy(s_planes[0]    + VIEW_Y * GROWB + (VIEW_X >> 3),
             s_bg_planes[0] + VIEW_Y * GROWB + (VIEW_X >> 3),
             VIEW_W / 16, VIEW_H * BPLANES,
             ROWB - VIEW_W / 8, ROWB - VIEW_W / 8);
}

/* Dither-tint a tile-aligned 16x16 cell with 'color' at 50% (a checkerboard),
 * so the map tile shows through - used to paint a guard's vision cone. */
static void tint_tile(int px, int py, u8 color)
{
    int colb = px >> 3, row, p;
    u8 setb[BPLANES];
    blit_sync();                    /* RMWs tiles the blitter may still be on */
    for (p = 0; p < BPLANES; ++p) setb[p] = (u8)(((color >> p) & 1) ? 0xFF : 0x00);
    for (row = 0; row < TILE_SIZE; ++row) {
        int dy = py + row, off;
        u8 m = (u8)((row & 1) ? 0x55 : 0xAA);
        if (dy < 0 || dy >= SCREEN_H) continue;
        off = dy * GROWB + colb;
        for (p = 0; p < BPLANES; ++p) {
            s_planes[p][off]     = (u8)((s_planes[p][off]     & ~m) | (setb[p] & m));
            s_planes[p][off + 1] = (u8)((s_planes[p][off + 1] & ~m) | (setb[p] & m));
        }
    }
}

/* Paint each visible guard's vision cone onto the map (under the actors): the
 * exact tiles actor_can_see() covers, tinted by alertness (dim while patrolling,
 * amber while searching, red while alert/chasing).  Only guards and cone tiles
 * the player can currently see are shown, so it reveals no hidden ground. */
void render_vision_cones(void)
{
    /* The tile list - a line-of-sight raycast per candidate tile per guard -
     * is CACHED, and rebuilt only when something it depends on actually
     * changed: an actor moved or changed state (folded into the key below),
     * the ground/fog/camera changed (s_view_gen, bumped by the map cache),
     * or a mission (re)started (s_world_gen).  The old key included the
     * mission clock, which forced the full raycast rebuild EVERY logic tick
     * even with nobody moving - pure waste at 7 MHz. */
    static u32 s_key = 0xFFFFFFFFu;
    static u8  s_n;
    static u8  s_px[VIEW_TILES_W * VIEW_TILES_H];
    static u8  s_py[VIEW_TILES_W * VIEW_TILES_H];
    static u8  s_col[VIEW_TILES_W * VIEW_TILES_H];
    u32 key = ((u32)s_world_gen << 20) ^ ((u32)s_view_gen << 8)
              ^ ((u32)g_game.cam_tx << 4) ^ g_game.cam_ty;
    u8 i;
    for (i = 0; i < MAX_ACTORS; ++i) {
        const Actor *a = &g_game.actors[i];
        key = key * 31u + (((u32)a->tx << 10) ^ ((u32)a->ty << 4)
                           ^ ((u32)a->state << 1) ^ a->vision_range);
    }

    if (key != s_key) {
        s_key = key;
        s_n = 0;
        for (i = 0; i < MAX_ACTORS; ++i) {
            Actor *g = &g_game.actors[i];
            MapCell *gc;
            int r, tx, ty;
            u8 color;
            if ((g->type != ACTOR_GUARD && g->type != ACTOR_CORRUPT_COP) ||
                g->state == ST_DEAD) continue;
            if (g->tx < g_game.cam_tx || g->tx >= g_game.cam_tx + VIEW_TILES_W ||
                g->ty < g_game.cam_ty || g->ty >= g_game.cam_ty + VIEW_TILES_H) continue;
            gc = tilemap_cell(g->tx, g->ty);
            if (gc == NULL || gc->fog != FOG_LIVE) continue;
            color = (u8)((g->state == ST_ALERT || g->state == ST_CHASING) ? 12 :
                         (g->state == ST_SEARCHING) ? 10 : 13);
            r = g->vision_range;
            for (ty = g->ty - r; ty <= g->ty + r; ++ty) {
                if (ty < g_game.cam_ty || ty >= g_game.cam_ty + VIEW_TILES_H) continue;
                for (tx = g->tx - r; tx <= g->tx + r; ++tx) {
                    MapCell *c;
                    if (tx < g_game.cam_tx || tx >= g_game.cam_tx + VIEW_TILES_W) continue;
                    if (tx == g->tx && ty == g->ty) continue;
                    c = tilemap_cell(tx, ty);
                    if (c == NULL || c->fog != FOG_LIVE) continue; /* seen ground */
                    if (!actor_can_see(g, tx, ty)) continue;
                    if (s_n < sizeof(s_px)) {
                        s_px[s_n] = (u8)(VIEW_X + (tx - g_game.cam_tx) * TILE_SIZE);
                        s_py[s_n] = (u8)(VIEW_Y + (ty - g_game.cam_ty) * TILE_SIZE);
                        s_col[s_n] = color;
                        s_n++;
                    }
                }
            }
        }
    }
    for (i = 0; i < s_n; ++i) tint_tile(s_px[i], s_py[i], s_col[i]);
}

void render_bobs(void)
{
    u8 i;
    static const char glyphs[] = "?RGCSXW";
    s_anim_tick++;
    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        MapCell *c;
        int px, py;
        u8 col, frame;
        char lbl[2];
        if (a->type == ACTOR_NONE || a->state == ST_DEAD) continue;
        /* Walk animation: a tile change re-arms the stride; the beat decays so
         * the figure keeps stepping between discrete moves, then stands. */
        if (a->tx != s_anim_ptx[i] || a->ty != s_anim_pty[i]) {
            s_anim_move[i] = 14;
            s_anim_ptx[i] = a->tx;
            s_anim_pty[i] = a->ty;
        }
        frame = bob_walk_frame(s_anim_move[i], s_anim_tick, i);
        if (s_anim_move[i]) s_anim_move[i]--;
        if (a->tx < g_game.cam_tx || a->tx >= g_game.cam_tx + VIEW_TILES_W ||
            a->ty < g_game.cam_ty || a->ty >= g_game.cam_ty + VIEW_TILES_H) continue;
        c = tilemap_cell(a->tx, a->ty);
        if (a->type != ACTOR_ROOKIE && (c == NULL || c->fog != FOG_LIVE)) continue;
        px = VIEW_X + (a->tx - g_game.cam_tx) * TILE_SIZE;
        py = VIEW_Y + (a->ty - g_game.cam_ty) * TILE_SIZE;
        switch (a->type) {
            case ACTOR_ROOKIE:      col = 8;  break;
            case ACTOR_GUARD:       col = 11; break;
            case ACTOR_SUSPECT:     col = 10; break;
            case ACTOR_CIVILIAN:    col = 14; break;
            case ACTOR_CORRUPT_COP: col = 12; break;
            default:                col = 5;  break;
        }
        if (s_sprites != NULL && a->type < s_sprite_count) {
            /* real masked BOB figure: facing the way it moves, current frame.
             * Suspects cycle onto the extra variant slots (past the base types)
             * by actor index, so a mob meet reads as different men, not clones;
             * a bank with no variants (count == base) keeps the single look. */
            u8 etype = a->type;
            if (a->type == ACTOR_SUSPECT && s_sprite_count > SPRITE_BASE_TYPES) {
                u8 looks = (u8)(1 + (s_sprite_count - SPRITE_BASE_TYPES));
                u8 var = (u8)(i % looks);
                if (var) etype = (u8)(SPRITE_BASE_TYPES + var - 1);
            }
            {
                u8 idx = (u8)((etype * SPRITE_DIRS + bob_facing(a->dir))
                              * SPRITE_FRAMES + frame);
                pl_bob(s_planes, px, py, idx);
            }
        } else {
            render_rect(px + 2, py + 2, 12, 12, col); /* fallback marker        */
            render_rect(px + 3, py + 3, 10, 10, 1);
            lbl[0] = glyphs[a->type < 7 ? a->type : 0];
            lbl[1] = 0;
            render_text(px + 4, py + 4, lbl, col);
        }
        {
            int nx = px + 6, ny = py + 6;
            if (a->dir == DIR_N || a->dir == DIR_NE || a->dir == DIR_NW) ny = py + 1;
            if (a->dir == DIR_S || a->dir == DIR_SE || a->dir == DIR_SW) ny = py + 13;
            if (a->dir == DIR_E || a->dir == DIR_NE || a->dir == DIR_SE) nx = px + 13;
            if (a->dir == DIR_W || a->dir == DIR_NW || a->dir == DIR_SW) nx = px + 1;
            render_rect(nx, ny, 3, 3, 15);
        }
        if (a->state == ST_ALERT || a->state == ST_CHASING) {
            render_rect(px + 1, py + 1, 14, 1, 12);
            render_rect(px + 1, py + 14, 14, 1, 12);
        } else if (a->state == ST_SEARCHING) {
            render_rect(px + 1, py + 1, 14, 1, 10);
            render_rect(px + 1, py + 14, 14, 1, 10);
        }
    }
    if (g_game.sel_tx >= g_game.cam_tx && g_game.sel_tx < g_game.cam_tx + VIEW_TILES_W &&
        g_game.sel_ty >= g_game.cam_ty && g_game.sel_ty < g_game.cam_ty + VIEW_TILES_H) {
        int px = VIEW_X + (g_game.sel_tx - g_game.cam_tx) * TILE_SIZE;
        int py = VIEW_Y + (g_game.sel_ty - g_game.cam_ty) * TILE_SIZE;
        render_rect(px, py, TILE_SIZE, 1, 15);
        render_rect(px, py + TILE_SIZE - 1, TILE_SIZE, 1, 15);
        render_rect(px, py, 1, TILE_SIZE, 15);
        render_rect(px + TILE_SIZE - 1, py, 1, TILE_SIZE, 15);
    }
}

/* Strategic radar: a scaled whole-level plan in the map viewport's top-right
 * corner.  Explored ground only (fog reveals nothing hidden); the rookie always
 * shows, seen guards/suspects/cops as coloured blips, exits and evidence too.
 *
 * The plaque (bezel + explored-map layer) is CACHED: it is composed into a
 * small interleaved staging buffer only when new ground is revealed
 * (render_radar_invalidate) and stamped per frame as ONE blit; only the
 * handful of actor blips draw per frame.  The uncached version scanned the
 * whole map and pushed ~2500 pixels through the planar path every frame. */
#define RADAR_MAX_W 58
#define RADAR_MAX_H 44
#define RADAR_PLAQ_W  64                       /* 4 blitter words wide       */
#define RADAR_PLAQ_BB 8                        /* bytes per staging row      */
#define RADAR_PLAQ_MAXH (RADAR_MAX_H + 4)
static u8 *s_radar_stage;                      /* bound per target           */
static u8  s_radar_dirty = 1;

void render_radar_invalidate(void) { s_radar_dirty = 1; }

/* Set one pixel of the staging plaque (interleaved rows, like the screen). */
static void radar_stage_pset(int x, int y, u8 c)
{
    int off = (y * BPLANES) * RADAR_PLAQ_BB + (x >> 3);
    u8 bit = (u8)(0x80 >> (x & 7));
    int p;
    for (p = 0; p < BPLANES; ++p) {
        if ((c >> p) & 1) s_radar_stage[off + p * RADAR_PLAQ_BB] |= bit;
        else              s_radar_stage[off + p * RADAR_PLAQ_BB] &= (u8)~bit;
    }
}

void render_radar(void)
{
    int mw = g_game.map_w, mh = g_game.map_h;
    int rw, rh, rx, ry, px, py, plaq_x, plaq_y, plaq_h;
    u8 i;
    if (mw <= 0 || mh <= 0 || s_radar_stage == NULL) return;
    rw = mw < RADAR_MAX_W ? mw : RADAR_MAX_W;
    rh = mh < RADAR_MAX_H ? mh : RADAR_MAX_H;
    plaq_x = VIEW_X + VIEW_W - RADAR_PLAQ_W;   /* word-aligned by design */
    plaq_y = VIEW_Y + 2;
    plaq_h = rh + 4;
    rx = plaq_x + ((RADAR_PLAQ_W - rw) >> 1);  /* map window, centred    */
    ry = plaq_y + 2;

    if (s_radar_dirty) {                       /* recompose the plaque    */
        s_radar_dirty = 0;
        for (py = 0; py < plaq_h; ++py)        /* bezel plate             */
            for (px = 0; px < RADAR_PLAQ_W; ++px) radar_stage_pset(px, py, 3);
        for (py = 0; py < rh + 2; ++py)        /* inner frame             */
            for (px = 0; px < rw + 2; ++px)
                radar_stage_pset(rx - plaq_x - 1 + px, 1 + py,
                                 (u8)((py == 0 || py == rh + 1 ||
                                       px == 0 || px == rw + 1) ? 1 : 0));
        for (py = 0; py < rh; ++py)            /* explored map            */
            for (px = 0; px < rw; ++px) {
                MapCell *c = tilemap_cell(px * mw / rw, py * mh / rh);
                u8 col;
                if (c == NULL || c->fog == FOG_UNSEEN) continue;
                if (c->flags & TF_EXIT)          col = 15;
                else if (c->flags & TF_EVIDENCE) col = 10;
                else if (c->flags & TF_DOOR)     col = 9;
                else if (c->flags & TF_SOLID)    col = 3;
                else                             col = 5;
                radar_stage_pset(rx - plaq_x + px, 2 + py, col);
            }
    }

    /* Stamp the cached plaque: one blit, all four planes. */
    blt_copy(s_planes[0] + plaq_y * GROWB + (plaq_x >> 3), s_radar_stage,
             RADAR_PLAQ_W / 16, plaq_h * BPLANES, ROWB - RADAR_PLAQ_BB, 0);
    blit_sync();                               /* blips RMW the same words */

    {   /* Live sweep beam: a dim green column scanning the map window - the
         * surveillance rig is running, not a still picture. */
        static u16 sweep;
        int sx = rx + (int)((sweep >> 1) % (u16)rw);
        int sy;
        sweep++;
        for (sy = 0; sy < rh; ++sy) pl_pset(s_planes, sx, ry + sy, 6);
    }

    for (i = 0; i < MAX_ACTORS; ++i) {
        Actor *a = &g_game.actors[i];
        MapCell *c;
        u8 col;
        if (a->type == ACTOR_NONE || a->state == ST_DEAD) continue;
        c = tilemap_cell(a->tx, a->ty);
        if (a->type != ACTOR_ROOKIE && (c == NULL || c->fog != FOG_LIVE)) continue;
        switch (a->type) {
            case ACTOR_ROOKIE:                        col = 8;  break;
            case ACTOR_GUARD: case ACTOR_CORRUPT_COP: col = 12; break;
            case ACTOR_SUSPECT:                       col = 10; break;
            default:                                  col = 14; break;
        }
        pl_pset(s_planes, rx + a->tx * rw / mw, ry + a->ty * rh / mh, col);
    }
}

/* Ambient life on the map: the key evidence and the extraction pulse with a
 * soft glow ring so the eye is drawn to them; only on currently-seen ground. */
void render_map_ambience(void)
{
    static const u8 ev_pulse[8] = { 15, 15, 10, 10, 9, 10, 10, 15 };  /* pale->amber */
    static const u8 ex_pulse[8] = { 8, 8, 7, 7, 6, 7, 7, 8 };         /* green glow  */
    static u16 tick;
    u8 phase;
    int vx, vy;
    tick++;
    phase = (u8)((tick >> 2) & 7);
    for (vy = 0; vy < VIEW_TILES_H; ++vy)
        for (vx = 0; vx < VIEW_TILES_W; ++vx) {
            MapCell *c = tilemap_cell(g_game.cam_tx + vx, g_game.cam_ty + vy);
            int px, py;
            u8 col;
            if (c == NULL || c->fog != FOG_LIVE) continue;
            if (!(c->flags & (TF_EVIDENCE | TF_EXIT))) continue;
            px = VIEW_X + vx * TILE_SIZE;
            py = VIEW_Y + vy * TILE_SIZE;
            col = (c->flags & TF_EVIDENCE) ? ev_pulse[phase] : ex_pulse[phase];
            render_rect(px, py, TILE_SIZE, 1, col);
            render_rect(px, py + TILE_SIZE - 1, TILE_SIZE, 1, col);
            render_rect(px, py, 1, TILE_SIZE, col);
            render_rect(px + TILE_SIZE - 1, py, 1, TILE_SIZE, col);
        }
}

/* The active order's target, marked on the map: four breathing crosshair
 * corners plus a centre dot on the tile the rookie is working toward, so the
 * handler always sees where the agent is headed without reading the panel.
 * White for movement (MOVE/RETREAT), amber for fieldwork.  Skipped for the
 * self-targeted verbs (WAIT/HIDE), once the tile is reached, and on ground
 * the van has never seen (no intel leaks). */
void render_order_marker(void)
{
    static u16 tick;
    Actor *r = actor_rookie();
    RookieState *rk = &g_game.rookie;
    MapCell *c;
    int px, py, o;
    u8 col;
    tick++;
    if (r == NULL || r->state == ST_DEAD) return;
    if (rk->active_cmd == CMD_NONE || rk->active_cmd == CMD_WAIT ||
        rk->active_cmd == CMD_HIDE) return;
    if (r->target_tx == r->tx && r->target_ty == r->ty) return;
    if (r->target_tx < g_game.cam_tx ||
        r->target_tx >= g_game.cam_tx + VIEW_TILES_W ||
        r->target_ty < g_game.cam_ty ||
        r->target_ty >= g_game.cam_ty + VIEW_TILES_H) return;
    c = tilemap_cell(r->target_tx, r->target_ty);
    if (c == NULL || c->fog == FOG_UNSEEN) return;

    px = VIEW_X + (r->target_tx - g_game.cam_tx) * TILE_SIZE;
    py = VIEW_Y + (r->target_ty - g_game.cam_ty) * TILE_SIZE;
    o = 1 + (int)((tick >> 2) & 3);            /* corners breathe 1..4 px */
    col = (u8)((rk->active_cmd == CMD_MOVE ||
                rk->active_cmd == CMD_RETREAT) ? 15 : 10);

    render_rect(px + o, py + o, 4, 1, col);                    /* top-left    */
    render_rect(px + o, py + o, 1, 4, col);
    render_rect(px + TILE_SIZE - o - 4, py + o, 4, 1, col);    /* top-right   */
    render_rect(px + TILE_SIZE - o - 1, py + o, 1, 4, col);
    render_rect(px + o, py + TILE_SIZE - o - 1, 4, 1, col);    /* bottom-left */
    render_rect(px + o, py + TILE_SIZE - o - 4, 1, 4, col);
    render_rect(px + TILE_SIZE - o - 4, py + TILE_SIZE - o - 1, 4, 1, col);
    render_rect(px + TILE_SIZE - o - 1, py + TILE_SIZE - o - 4, 1, 4, col);
    render_rect(px + 7, py + 7, 2, 2, col);                    /* centre dot  */
}

/* --- CRT surveillance-monitor look --------------------------------------- *
 * The camera feed is a phosphor CRT: a dim background carries dark scanlines,
 * and video static (bright specks) climbs with suspicion and snows over a lost
 * signal.  The static is an LFSR that advances each frame (so it shimmers) yet
 * is deterministic, so it verifies on the host. */
static u16 s_crt_seed = 0xACE1;

static u16 crt_rand(void)
{
    s_crt_seed = (u16)((s_crt_seed >> 1) ^ (u16)((0u - (s_crt_seed & 1u)) & 0xB400u));
    return s_crt_seed;
}

static void render_crt_scanlines(int x, int y, int w, int h)
{
    int row;
    for (row = 1; row < h; row += 2)
        render_rect(x, y + row, w, 1, 0);          /* dark line every other row */
}

static void render_crt_noise(int x, int y, int w, int h, int specks)
{
    int i;
    if (w <= 0 || h <= 0) return;
    blit_sync();
    for (i = 0; i < specks; ++i) {         /* single pixels: skip rect clip */
        int nx = x + (int)(crt_rand() % (u16)w);
        int ny = y + (int)(crt_rand() % (u16)h);
        pl_pset(s_planes, nx, ny, (u8)((crt_rand() & 2u) ? 15 : 5));
    }
}

void render_panel_camera(void)
{
    Actor *rk = actor_rookie();
    Actor *subj = NULL;
    int fx = ZM2_X + 2, fy = ZM2_Y + 10, fw = ZM2_W - 4, fh = ZM2_H - 12;
    int specks;
    u8 i, subj_idx = 0;
    render_rect(fx, fy, fw, fh, 1);                 /* dim phosphor background */
    render_crt_scanlines(fx, fy, fw, fh);
    render_text(ZM2_X + 4, ZM2_Y + 1, "CAM 2", 9);
    if (rk != NULL) {
        for (i = 0; i < MAX_ACTORS; ++i) {
            Actor *a = &g_game.actors[i];
            if (a->type == ACTOR_SUSPECT && a->state != ST_DEAD &&
                tilemap_los(rk->tx, rk->ty, a->tx, a->ty)) {
                subj = a; subj_idx = i; break;
            }
        }
    }
    if (subj != NULL) {
        /* The target's face on the monitor (scanlines show around it), or the
         * plain readout if no portrait bank is bound. */
        if (s_portraits != NULL && s_portrait_count > PORTRAIT_SUSPECT_BASE) {
            u8 nvar = (u8)(s_portrait_count - PORTRAIT_SUSPECT_BASE);
            pl_portrait(fx + 4, fy + 2,
                        (u8)(PORTRAIT_SUSPECT_BASE + (subj_idx % nvar)));
            render_text(fx + 42, fy + 8, "SUBJECT", 10);
            render_text(fx + 42, fy + 18, "IN FRAME", 15);
        } else {
            render_text(ZM2_X + 6, ZM2_Y + 18, "SUBJECT", 10);
            render_text(ZM2_X + 6, ZM2_Y + 28, "IN FRAME", 15);
        }
        specks = g_game.alarm / 12;                 /* interference w/ suspicion */
    } else {
        render_text(ZM2_X + 6, ZM2_Y + 24, "NO SIGNAL", 3);
        specks = 50;                                /* snow on a lost signal */
    }
    render_crt_noise(fx, fy, fw, fh, specks);       /* video static on top */
}

/* MON: THE WIRE - channel bank, tape transport, live transcript.  The second
 * attention stream (Director's Cut docs 02/06): an amber phosphor panel that
 * types the monitored channel's speech, ~redacted~ spans as blocks when the
 * signal is poor.  Reads wire.c state only; no hardware here. */
void render_panel_wire(void)
{
    char buf[4];
    const WireLine *ln;
    u8 nch = wire_channel_count();
    u8 i;
    int ty = ZWIRE_Y + 31;

    render_rect(ZWIRE_X + 2, ZWIRE_Y + 10, ZWIRE_W - 4, ZWIRE_H - 12, 0);
    render_text(ZWIRE_X + 4, ZWIRE_Y + 1, "WIRE", 9);

    if (nch == 0) {
        render_text(ZWIRE_X + 24, ZWIRE_Y + 28, "NO CONSOLE", 3);
        return;
    }

    /* Channel tabs: dead = dark, live = amber, monitored = boxed bright. */
    for (i = 0; i < MAX_WIRE_CHANNELS; ++i) {
        int x = ZWIRE_X + 7 + i * 30;
        const WireChannel *ch = wire_channel(i);
        u8 col = 2;
        buf[0] = 'C'; buf[1] = (char)('1' + i); buf[2] = 0;
        if (ch != NULL) {
            col = ch->burned ? 4                /* burned: found and dead */
                : !ch->powered ? 6              /* dark: powered down, safe */
                : (u8)(ch->state == WS_LIVE ? 10 : 3);
        }
        if (ch != NULL && i == wire_monitored()) {
            render_rect(x - 3, ZWIRE_Y + 10, 22, 11, 3);
            render_rect(x - 2, ZWIRE_Y + 11, 20, 9, 0);
            col = ch->burned ? 4 : !ch->powered ? 6
                : (u8)(ch->state == WS_LIVE ? 15 : 5);
        }
        render_text(x, ZWIRE_Y + 12, buf, col);
    }

    /* Transport row: REC lamp (blinks while rolling) + signal quality. */
    if (wire_recording()) {
        if ((g_game.mission_clock >> 3) & 1u) {
            render_rect(ZWIRE_X + 7, ZWIRE_Y + 23, 5, 5, 12);
        }
        render_text(ZWIRE_X + 15, ZWIRE_Y + 22, "REC", 12);
    } else {
        render_rect(ZWIRE_X + 7, ZWIRE_Y + 23, 5, 5, 2);
        render_text(ZWIRE_X + 15, ZWIRE_Y + 22, "REC", 7);
    }
    ln = wire_active_line();
    {
        /* A body wire shows RELAY strength (the live, actionable meter); a bug
         * or tap shows the signal QUALITY of the line on the air. */
        const WireChannel *mc = wire_channel(wire_monitored());
        if (mc != NULL && mc->kind == WK_BODY) {
            u8 sig = wire_body_signal(wire_monitored());
            render_text(ZWIRE_X + 46, ZWIRE_Y + 22, "R", 7);
            gauge(ZWIRE_X + 56, ZWIRE_Y + 22, 64, 6, sig, 255, 5,
                  (u8)(sig == 0 ? 4 : sig < SIGNAL_CLEAR ? 10 : 8));
        } else {
            render_text(ZWIRE_X + 46, ZWIRE_Y + 22, "Q", 7);
            gauge(ZWIRE_X + 56, ZWIRE_Y + 22, 64, 6, ln != NULL ? ln->quality : 0,
                  METER_MAX, 5,
                  (u8)(ln != NULL && ln->quality < WIRE_Q_CLEAR ? 10 : 8));
        }
    }

    /* Live transcript: typewriter reveal, wrapped to three 15-char rows. */
    if (ln != NULL) {
        char disp[WIRE_TEXT_MAX + 1];
        int n = wire_line_display(ln, disp, WIRE_TEXT_MAX);
        int row, off = 0;
        for (row = 0; row < 3 && off < n; ++row) {
            char seg[16];
            int k = 0;
            while (k < 15 && disp[off + k] != 0) {
                seg[k] = disp[off + k];
                k++;
            }
            seg[k] = 0;
            render_text(ZWIRE_X + 6, ty + row * 9, seg,
                        (u8)((ln->flags & WLF_MARKED) ? 15 : 10));
            off += k;
        }
    } else {
        const WireChannel *mc = wire_channel(wire_monitored());
        const char *msg;
        if (mc != NULL && mc->burned) {
            msg = "CHANNEL BURNED.";
        } else if (mc != NULL && !mc->powered) {
            msg = "DARK. PRESS D TO HEAR";
        } else if (mc != NULL && mc->kind == WK_BODY) {
            msg = (mc->state == WS_LIVE) ? "RELAY OK. LISTENING" : "RELAY LOST-CLOSE IN";
        } else {
            msg = (mc != NULL && mc->state == WS_LIVE) ? "CARRIER. NO VOICES." : "CHANNEL DEAD.";
        }
        render_text(ZWIRE_X + 6, ty, msg, 3);
    }

    /* A bug sweep in progress: a blinking countdown warning to go dark. */
    if (wire_sweep_active()) {
        char sb[12];
        u16 s = wire_sweep_secs();
        sb[0] = 'S'; sb[1] = 'W'; sb[2] = 'E'; sb[3] = 'E'; sb[4] = 'P';
        sb[5] = ' '; sb[6] = (char)('0' + (s / 10) % 10);
        sb[7] = (char)('0' + s % 10); sb[8] = 'S'; sb[9] = 0;
        if ((g_game.mission_clock >> 3) & 1u) {
            render_text(ZWIRE_X + 6, ty + 18, sb, 12);   /* blink amber-red */
        }
    }
}

/* Pick the portrait expression from the rookie's stress / panic / activity. */
static u8 rookie_face(const RookieState *rk)
{
    if (rk->flags & RKF_PANIC)      return 4;      /* PANIC   */
    if (rk->stress >= 160)          return 3;      /* SCARED  */
    if (rk->stress >= 100)          return 2;      /* TENSE   */
    if (rk->active_cmd != CMD_NONE) return 1;      /* FOCUSED */
    return 0;                                      /* CALM    */
}

void render_panel_vitals(void)
{
    RookieState *rk = &g_game.rookie;
    int px = ZM3_X + 6, py = ZM3_Y + 13;           /* portrait top-left */
    int mx = ZM3_X + 44, bx = ZM3_X + 68, bw = ZM3_W - 74;
    u8 nerve = sparrow_nerve(rk);                  /* 255 - stress: falls as he frays */
    render_rect(ZM3_X + 2, ZM3_Y + 10, ZM3_W - 4, ZM3_H - 12, 0);
    /* His callsign, not a job title - he's a person now.  A wound rides in the
     * header so the player never forgets he's carrying one. */
    render_text(ZM3_X + 4, ZM3_Y + 1, sparrow_callsign(), 9);
    if (rk->flags & RKF_INJURED) {
        render_text(ZM3_X + 64, ZM3_Y + 1, "WOUNDED",
                    (u8)(((g_game.mission_clock >> 3) & 1u) ? 12 : 11));
    }

    /* Portrait, framed, reacting to how the agent is holding up. */
    if (s_portraits != NULL && s_portrait_count > 0) {
        u8 f = rookie_face(rk);
        if (f >= s_portrait_count) f = 0;
        render_rect(px - 1, py - 1, PORTRAIT_W + 2, PORTRAIT_H + 2, 3);
        render_rect(px, py, PORTRAIT_W, PORTRAIT_H, 0);
        pl_portrait(px, py, f);
    }

    /* The three dials (doc 03): NERVE (how close to breaking), TRUST, and
     * INSTINCT as a single word - what he's good at without you. */
    render_text(mx, ZM3_Y + 13, "NRV", 7);
    gauge(bx, ZM3_Y + 13, bw, 6, nerve, METER_MAX, 5,
          (u8)(nerve < 64 ? 12 : nerve < 128 ? 10 : 8));
    render_text(mx, ZM3_Y + 22, "TRS", 7);
    gauge(bx, ZM3_Y + 22, bw, 6, rk->trust, METER_MAX, 5, 8);
    render_text(mx, ZM3_Y + 31, "INS", 7);
    render_text(bx + 4, ZM3_Y + 31, sparrow_instinct_word(rk), 14);

    /* One status row: the live order, or a volunteered hunch while idle. */
    if (rk->active_cmd != CMD_NONE) {
        render_text(mx, ZM3_Y + 41, "ORDER", 7);
        render_text(bx + 6, ZM3_Y + 41, command_name(rk->active_cmd),
                    (u8)((rk->flags & RKF_PANIC) ? 12 : 15));
    } else if (rk->last_suggest != CMD_NONE) {
        render_text(mx, ZM3_Y + 41, "HUNCH", 10);
        render_text(bx + 6, ZM3_Y + 41, command_name(rk->last_suggest), 10);
    }
}

/* Short verb tags for the live objective tracker (must fit MON4's 192px). */
static const char *k_obj_short[OBJ_TYPE_COUNT] = {
    "PLANT BUG", "PHOTO MEET", "EXTRACT", "QUESTION",
    "ARREST", "COLLECT", "STAY HIDDEN", "ON TAPE"
};

/* MON4 top half: a live mission checklist so the field team never has to duck
 * back to the briefing.  Each objective gets a status box - green tick = done,
 * red = failed, hollow = still pending - plus its verb and an OPT flag for the
 * optional ones.  Hidden (need-to-know) objectives stay off the board. */
void render_panel_objectives(void)
{
    int y = ZM4_Y + 10;                             /* first row baseline (178) */
    u8 i, shown = 0;
    render_rect(ZM4_X + 2, ZM4_Y + 10, ZM4_W - 4, 32, 0);
    render_text(ZM4_X + 4, ZM4_Y + 1, "OBJECTIVES", 9);
    for (i = 0; i < g_game.hdr.objective_count && shown < 4; ++i) {
        Objective *o = &g_game.objectives[i];
        u8 opt = (u8)(!(o->flags & OF_REQUIRED));
        const char *nm;
        u8 col;
        if (o->flags & OF_HIDDEN) continue;         /* not on the board yet */
        nm = o->type < OBJ_TYPE_COUNT ? k_obj_short[o->type] : "?";
        if (o->state == 1) {                        /* done */
            render_rect(ZM4_X + 6, y, 7, 7, 8);
            render_rect(ZM4_X + 8, y + 2, 3, 3, 15);
            col = 8;
        } else if (o->state == 2) {                 /* failed */
            render_rect(ZM4_X + 6, y, 7, 7, 12);
            col = 12;
        } else {                                    /* pending */
            render_rect(ZM4_X + 6, y, 7, 7, 3);
            render_rect(ZM4_X + 7, y + 1, 5, 5, 0);
            col = (u8)(opt ? 7 : 14);
        }
        render_text(ZM4_X + 18, y, nm, col);
        if (opt) render_text(ZM4_X + 150, y, "OPT", 6);
        y += 8;
        shown++;
    }
    if (shown == 0) render_text(ZM4_X + 18, y, "--", 3);
}

void render_panel_log(void)
{
    u8 r, start;
    render_rect(ZM4_X + 2, ZM4_Y + 42, ZM4_W - 4, ZM4_H - 44, 0);
    render_rect(ZM4_X + 2, ZM4_Y + 42, ZM4_W - 4, 1, 3);   /* rule under objs */
    render_text(ZM4_X + 4, ZM4_Y + 44, "LOG", 9);
    /* Only the newest lines fit beneath the objective tracker. */
    start = (MAX_LOG_LINES > 5) ? (u8)(MAX_LOG_LINES - 5) : 0;
    for (r = start; r < MAX_LOG_LINES; ++r) {
        const char *line = van_log_line(r);
        if (line[0] != 0)
            render_text(ZM4_X + 4, ZM4_Y + 54 + (r - start) * 7, line, 7);
    }
}

void render_debrief(void)
{
    char buf[8];
    u8 verdict = evidence_verdict();
    u8 result = g_game.result;
    u8 rescol = (u8)(result == RESULT_SUCCESS ? 8 : result == RESULT_PARTIAL ? 10 : 12);
    u8 vcol = (u8)(verdict == VERDICT_AIRTIGHT || verdict == VERDICT_SOLID ? 8 :
                   verdict == VERDICT_WEAK ? 10 : 12);
    u8 i, row = 0;

    /* Dark case-room wall + a stamped header plate. */
    render_clear(0);
    render_dither(0, 0, SCREEN_W, SCREEN_H, 1, 0);
    render_rect(0, 0, SCREEN_W, 13, 9);
    render_rect(0, 12, SCREEN_W, 1, 10);
    render_rect(0, 13, SCREEN_W, 1, 0);
    render_text(6, 3, "AFTER-ACTION REPORT", 0);
    render_frame(222, 1, 92, 11, 0, 12, 11);            /* a red CASE FILED stamp */
    render_text(228, 3, "CASE FILED", 12);

    /* Verdict strip: outcome and evidentiary verdict, each boxed and colour
     * coded so the result reads at a glance. */
    render_frame(2, 16, SCREEN_W - 4, 30, 1, 3, 0);
    render_text(8, 22, "OUTCOME", 5);
    render_frame(76, 20, 78, 11, 0, rescol, 0);
    render_text(80, 22, mission_result_name(result), rescol);
    render_text(168, 22, "VERDICT", 5);
    render_frame(232, 20, 78, 11, 0, vcol, 0);
    render_text(236, 22, verdict_name(verdict), vcol);
    render_text(8, 34, g_game.hdr.title, 14);

    /* Evidence ledger in a bevelled panel with a header rule. */
    render_frame(2, 50, SCREEN_W - 4, 170, 1, 3, 0);
    render_text(8, 55, "EVIDENCE", 5);
    render_text(140, 55, "STATUS", 5);
    render_text(244, 55, "WEIGHT", 5);
    render_rect(6, 65, SCREEN_W - 12, 1, 3);
    for (i = 0; i < g_game.hdr.evidence_count && row < 12; ++i) {
        Evidence *e = &g_game.evidence[i];
        int y = 70 + row * 12;
        const char *status;
        u8 scol;
        int show_val = FALSE;
        switch (e->collected) {
            case COLL_HIDDEN:  status = "NOT OBTAINED"; scol = 2;  break;
            case COLL_SPOILED: status = "DESTROYED";    scol = 12; break;
            default:
                if (e->tags & ETAG_FALSE) { status = "FABRICATED"; scol = 12; }
                else if (e->chain_valid)  { status = "SECURED"; scol = 8; show_val = TRUE; }
                else                      { status = "TAINTED"; scol = 10; }
                break;
        }
        if (row & 1) render_dither(6, y - 1, SCREEN_W - 12, 12, 1, 2);
        render_text(10, y, evidence_type_name(e->type), 14);
        if (e->tags & ETAG_KEY) render_text(96, y, "*KEY", 10);
        /* Status as a rubber-stamped tag: the meaningful outcomes get a boxed
         * tag in their own colour (secured green / lost red / tainted amber),
         * so the ledger reads like an evidence board, not a data dump.  A
         * non-event (NOT OBTAINED) stays plain and dim. */
        if (e->collected == COLL_HIDDEN) {
            render_text(140, y, status, scol);
        } else {
            int n = 0; const char *p = status;
            while (*p++) n++;
            render_frame(137, y - 1, n * 8 + 6, 10, 0, scol, scol);
            render_text(140, y, status, scol);
        }
        if (show_val) {
            u16 v = (u16)(((u16)e->legal_value * e->reliability) / 255);
            int bw = (int)(v > 60 ? 60 : v);           /* a weight gauge bar */
            fmt_uint(buf, v);
            render_text(246, y, buf, 8);
            render_rect(246, y + 8, bw, 2, 8);
            render_rect(246 + bw, y + 8, 60 - bw, 2, 2);
        } else {
            render_text(248, y, "-", 2);
        }
        row++;
    }

    /* Footer console: heat, collateral, the way back (code), and the prompt. */
    render_frame(2, 224, SCREEN_W - 4, SCREEN_H - 226, 1, 3, 0);
    render_text(8, 228, "LEGAL HEAT", 5);
    fmt_uint(buf, g_game.legal_heat);
    render_text(104, 228, buf, (u8)(g_game.legal_heat >= 100 ? 12 : 7));
    if (combat_shots_fired() > 0) {
        render_text(148, 228, "GUNFIRE - CASE TAINTED", 12);
    } else {
        render_text(160, 228, "CIV HARM", 5);
        fmt_uint(buf, g_game.civ_harm);
        render_text(240, 228, buf, (u8)(g_game.civ_harm > 0 ? 12 : 7));
    }
    render_text(8, 242, "FIRE TO CONTINUE", 7);
    {   /* write the case code down - it is the way back without a save disk */
        char code[CODE_CHARS + 1];
        campaign_code_make(code);
        render_text(142, 242, "CODE", 9);
        render_text(176, 242, code, 14);
    }
}

void render_campaign(void)
{
    static const char *titles[CAMPAIGN_COUNT] = {
        "WAREHOUSE ON CERMAK", "THE SOCIAL CLUB", "MUNICIPAL RECORDS",
        "THE UNION MAN", "THE KEDZIE EXCHANGE", "CARINI'S BASEMENT",
        "THE PACKINGHOUSE", "THE FUNDRAISER", "LOWER WACKER",
        "THE QUIET ROOMS"
    };
    char num[4];
    u8 i;
    /* A dark case-room wall rather than a flat fill, and a framed header
     * plate with a bottom rule - the "field office terminal" look. */
    render_clear(0);
    render_dither(0, 0, SCREEN_W, SCREEN_H, 1, 0);
    render_rect(0, 0, SCREEN_W, 13, 9);
    render_rect(0, 12, SCREEN_W, 1, 10);
    render_rect(0, 13, SCREEN_W, 1, 0);
    render_text(6, 3, "BLACK WIRE", 0);
    render_text(120, 3, "CASE FILES", 1);
    render_dither(230, 3, 84, 7, 9, 10);       /* stamped-metal flash on the plate */
    render_text(232, 3, "UNIT 7", 0);

    /* The dossier list, in a bevelled panel. */
    render_frame(2, 16, SCREEN_W - 4, 164, 1, 3, 0);
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        int y = 20 + i * 16;
        u8 locked = (u8)(i >= g_campaign.unlocked);
        u8 sel = (u8)(i == g_campaign.selected);
        u8 numcol = (u8)(locked ? 2 : 10);
        if ((i & 1) && !sel) render_dither(4, y - 1, SCREEN_W - 8, 14, 1, 2);
        if (sel) {
            render_rect(4, y - 1, SCREEN_W - 8, 14, 3);   /* selection bar   */
            render_rect(4, y - 1, 2, 14, 15);             /* bright cursor   */
            render_rect(4, y - 1, SCREEN_W - 8, 1, 14);
            numcol = 15;
        }
        num[0] = (char)('0' + (i + 1) / 10);
        num[1] = (char)('0' + (i + 1) % 10);
        num[2] = 0;
        render_text(10, y + 2, num, numcol);
        render_text(32, y + 2, titles[i], (u8)(locked ? 2 : sel ? 15 : 14));
        if (locked) {
            render_text(250, y + 2, "LOCKED", 2);
        } else if (g_campaign.results[i] == 0) {
            render_text(250, y + 2, "- - -", 7);
        } else {
            /* A stamped verdict tag, colour-matched to the debrief's stamps so
             * the case file and the after-action report speak one language. */
            u8 rc = g_campaign.results[i];
            u8 rc_col = (u8)(rc == RESULT_SUCCESS ? 8 : rc == RESULT_PARTIAL ? 10 : 12);
            const char *nm = mission_result_name(rc);
            int n = 0; const char *p = nm;
            while (*p++) n++;
            render_frame(247, y + 1, n * 8 + 6, 11, 0, rc_col, rc_col);
            render_text(250, y + 2, nm, rc_col);
        }
    }

    /* Footer: the carried agent + controls, in its own console panel. */
    render_frame(2, 184, SCREEN_W - 4, SCREEN_H - 186, 1, 3, 0);
    render_text(8, 188, sparrow_callsign(), 10);
    render_rect(8, 197, SCREEN_W - 16, 1, 3);
    render_text(8, 202, "NERVE", 7);
    fmt_uint(num, g_campaign.rookie.nerve);   render_text(56, 202, num, 5);
    render_text(96, 202, "STEALTH", 7);
    fmt_uint(num, g_campaign.rookie.stealth); render_text(160, 202, num, 5);
    render_text(200, 202, "TRUST", 7);
    fmt_uint(num, g_campaign.rookie.trust);   render_text(248, 202, num, 8);
    render_text(284, 202, "XP", 7);
    fmt_uint(num, g_campaign.rookie.xp);      render_text(304, 202, num, 15);
    /* The difficulty mode (left/right cycles it) - INTERNAL AFFAIRS in red. */
    render_text(8, 216, "MODE", 7);
    render_frame(48, 214, 130, 11, 0, 3, 0);
    render_text(52, 216, difficulty_name(difficulty_mode()),
                (u8)(difficulty_mode() == DIFF_INTERNAL ? 12 :
                     difficulty_mode() == DIFF_PATROL ? 8 : 10));
    render_text(186, 216, "< >", 5);
    if (difficulty_case_codes()) {
        char code[CODE_CHARS + 1];
        campaign_code_make(code);
        render_text(6, 245, "CODE", 9);
        render_text(40, 245, code, 14);              /* 17 glyphs -> x=176 */
        render_text(188, 245, "F1 PARAMS", 7);
    } else {
        /* IA issues no code: the disk remembers, or nothing does. */
        render_text(6, 245, "IRONMAN - NO CASE CODE", 12);
        render_text(188, 245, "F1 PARAMS", 7);
    }
}

/* render_skill - OPERATION PARAMETERS (doc 08 s4): the four clearance levels
 * and exactly what each one changes, so the choice - especially INTERNAL
 * AFFAIRS' permadeath - is made with eyes open.  L/R cycles the live mode;
 * the card reads straight off the difficulty accessors, so it can never drift
 * from what the engine actually does. */
void render_skill(void)
{
    u8 m = difficulty_mode();
    char num[8];
    int i, y;
    u8 ia = (u8)difficulty_permadeath();
    const char *fate =
        ia                        ? "PERMADEATH (WREN)" :
        difficulty_lethal(0)      ? "CAN DIE" :
        difficulty_lethal(1)      ? "DIES ONLY TO GUNFIRE" :
                                    "NEVER DIES (CAPTURE)";
    const char *retry =
        difficulty_retry_budget() >= 255 ? "UNLIMITED" :
        difficulty_retry_budget() > 0    ? "2, THEN CANON" :
                                           "NONE - CANON AT ONCE";
    render_clear(1);
    render_rect(0, 0, SCREEN_W, 12, 9);
    render_rect(0, 12, SCREEN_W, 1, 10);            /* lit plate edge */
    render_rect(0, 13, SCREEN_W, 1, 0);
    render_text(6, 2, "OPERATION PARAMETERS", 0);

    /* The four clearance levels as a row of tabs; the current one carries a
     * rubber-stamped box in its mode colour (green patrol, amber field ops,
     * red internal affairs) - the same stamp language as the case file. */
    for (i = 0; i < DIFF_COUNT; ++i) {
        int tx = 8 + i * 78;
        u8 on = (u8)(i == m);
        u8 tc = (u8)(i == DIFF_INTERNAL ? 12 : i == DIFF_PATROL ? 8 : 10);
        static const char *tab[DIFF_COUNT] =
            { "PATROL", "DETECTIVE", "TASK FRC", "INT.AFF." };
        if (on) render_frame(tx - 3, 17, 78, 13, 0, tc, tc);
        render_text(tx, 20, tab[i], (u8)(on ? tc : 7));
    }
    render_rect(6, 34, 308, 1, 3);

    /* Name + pitch of the selected level. */
    render_text(12, 42, difficulty_name(m),
                (u8)(ia ? 12 : m == DIFF_PATROL ? 8 : 14));
    num[0] = (char)('0' + m + 1); num[1] = '/';
    num[2] = (char)('0' + DIFF_COUNT); num[3] = 0;
    render_text(276, 42, num, 7);
    render_text(12, 54, difficulty_pitch(m), 10);
    render_rect(6, 66, 308, 1, 3);

    /* The rules, straight from the accessors. */
    y = 74;
    render_text(14, y, "TAPE ALLOWANCE", 7);
    fmt_uint(num, difficulty_tape_pct());
    render_text(150, y, num, (u8)(difficulty_tape_pct() >= 100 ? 8 : 10));
    render_text(150 + 32, y, "%", (u8)(difficulty_tape_pct() >= 100 ? 8 : 10));
    y += 16;
    render_text(14, y, "GUARD SIGHT", 7);
    fmt_uint(num, difficulty_vision_pct());
    render_text(150, y, num, (u8)(difficulty_vision_pct() > 100 ? 12 : 8));
    render_text(150 + 32, y, "%", (u8)(difficulty_vision_pct() > 100 ? 12 : 8));
    y += 16;
    render_text(14, y, "SPARROW", 7);
    render_text(150, y, fate, (u8)(ia ? 12 : difficulty_lethal(0) ? 10 : 8));
    y += 16;
    render_text(14, y, "MISSION RETRY", 7);
    render_text(150, y, retry, (u8)(difficulty_retry_budget() > 0 ? 8 : 10));
    y += 16;
    render_text(14, y, "THE BENCH", 7);
    render_text(150, y, difficulty_bench_decoys() ? "FULL, WITH DECOYS"
                                                   : "NO FALSE CANDIDATES", 15);
    y += 16;
    render_text(14, y, "SAVE / RECORD", 7);
    render_text(150, y, difficulty_case_codes() ? "CASE CODE" : "IRONMAN - NO CODE",
                (u8)(difficulty_case_codes() ? 8 : 12));

    /* The one that has to be said out loud. */
    render_rect(6, 182, 308, 1, 3);
    if (ia)
        render_text(12, 190, "A DEAD AGENT IS GONE. WREN TAKES OVER.", 12);
    else
        render_text(12, 190, "FAILURE IS CANON, NOT GAME OVER (DET+).", 7);

    render_rect(6, 224, 308, 1, 3);
    render_text(8, 232, "THE NEXT OP RUNS AT THIS CLEARANCE.", 5);
    render_text(8, 244, "L/R  SELECT LEVEL      FIRE / ESC  BACK", 7);
}

/* The indictment: eight counts down the left, the selected count's three
 * elements (WHO / ACT / CORROBORATION) with the clerk's annotations on the
 * right, and the one-sentence bottom line that is the real score.  Built on
 * render_rect/text (the in-game 16-colour path), portable like the debrief. */
void render_caseboard(u8 sel)
{
    char num[4];
    u8 i;
    render_clear(1);
    render_rect(0, 0, SCREEN_W, 12, 9);
    render_text(6, 2, "THE PEOPLE VS. THE CICERO NETWORK", 0);

    /* Left column: the eight charges with their standing.  A charge in
     * contradiction wears an amber-pulsing star - the defense sees it too. */
    for (i = 0; i < NUM_COUNTS; ++i) {
        int y = 20 + i * 13;
        u8 st = count_status(i);
        u8 on = (u8)(i == sel);
        u8 tcol;
        if (on) render_rect(2, y - 1, 150, 11, 3);
        num[0] = (char)('0' + i + 1); num[1] = 0;
        render_text(6, y, num, (u8)(on ? 15 : 7));
        tcol = (u8)(st == VERDICT_AIRTIGHT || st == VERDICT_SOLID ? 8 :
                    st == VERDICT_WEAK ? 10 : 2);
        render_text(16, y, count_title(i), tcol);
        if (count_contradiction(i)) {
            render_text(140, y, "*",
                        (u8)(((g_game.mission_clock >> 3) & 1u) ? 10 : 12));
        }
    }

    /* Divider + the selected count's detail. */
    render_rect(156, 16, 1, 196, 3);
    {
        u8 st = count_status(sel);
        int contra = count_contradiction(sel);
        u8 role;
        render_text(164, 20, "COUNT", 5);
        num[0] = (char)('0' + sel + 1); num[1] = 0;
        render_text(206, 20, num, 15);
        render_text(164, 32, count_title(sel), 14);
        render_text(164, 46, "STANDING", 5);
        render_text(232, 46, verdict_name(st),
                    (u8)(st == VERDICT_AIRTIGHT || st == VERDICT_SOLID ? 8 :
                         st == VERDICT_WEAK ? 10 : 12));
        render_rect(164, 58, 148, 1, 3);
        for (role = 0; role < COUNT_ROLES; ++role) {
            int y = 66 + role * 18;
            const char *note = count_elem_note(sel, role);
            u8 ncol;
            render_text(164, y, count_role_name(role), 7);
            /* colour the annotation: fabricated red, empty grey, else amber */
            ncol = (u8)(note[1] == 'F' ? 12 :          /* (FABRICATED) */
                        note[0] == '-' ? 2 : 10);
            render_text(216, y, note, ncol);
            /* a little thread stub if the slot is filled */
            if (note[0] != '-') {
                render_rect(164, y + 9, 140, 1, (u8)(ncol == 12 ? 12 : 6));
            }
        }
        /* Carini's margin note when the charge is in contradiction. */
        if (contra) {
            render_text(164, 122, "* CONTRADICTS",
                        (u8)(((g_game.mission_clock >> 3) & 1u) ? 10 : 12));
            render_text(164, 134, "CARINI: THE DEFENSE", 7);
            render_text(164, 144, "WILL SEE THIS.", 7);
            render_text(164, 156, "WITHDRAW IT OR LOSE", 7);
            render_text(164, 166, "THE WHOLE COUNT.", 7);
        }
    }

    /* The clerk's line: the score that isn't a number. */
    render_rect(6, 224, 308, 1, 3);
    render_text(8, 230, counts_clerk_line(), 15);
    if (count_contradiction(sel)) {
        render_text(8, 244, "FIRE WITHDRAW  TAB WIRE ROOM  ESC BACK", 10);
    } else {
        render_text(8, 244, "UP/DN COUNT  TAB WIRE ROOM   ESC BACK", 7);
    }
}

/* render_wireroom - the Board's other face (doc 05 / doc 07 s6): the wire-room
 * days between ops, where the wires you left alive kept talking.  Intercepts,
 * Beacon clippings and fourth-floor memos, newest on top; UP/DOWN scroll, TAB
 * flips back to the indictment.  The drawer fills as the campaign runs. */
void render_wireroom(u8 scroll)
{
    u8 n = mail_count();
    int y, i, shown = 0;
    render_clear(1);
    render_rect(0, 0, SCREEN_W, 12, 9);
    render_text(6, 2, "THE WIRE ROOM  --  INTERCEPTS", 0);

    if (n == 0) {
        render_text(12, 120, "THE DRAWER IS EMPTY.  RUN AN OP AND", 7);
        render_text(12, 132, "THE WIRES WILL START TALKING.", 7);
    } else {
        /* Up to three items per page, each a labelled slip with its lines. */
        y = 20;
        for (i = (int)scroll; i < (int)n && shown < 3; ++i, ++shown) {
            const MailItem *m = mail_get((u8)i);
            u8 kc = (u8)(m->kind == MAIL_CLIPPING ? 10 :   /* amber newsprint */
                         m->kind == MAIL_MEMO     ? 5  :   /* cyan memo       */
                                                    8);    /* green intercept */
            int k;
            render_rect(6, y, 308, 62, 0);              /* slip panel */
            render_rect(6, y, 308, 10, 3);              /* header band */
            render_text(10, y + 1, mail_kind_label(m->kind), kc);
            render_text(120, y + 1, m->from, 15);
            for (k = 0; k < MAIL_LINES && m->line[k]; ++k)
                render_text(14, y + 16 + k * 12, m->line[k], 14);
            y += 70;
        }
    }

    /* Footer: how many, where you are, and the way back. */
    render_rect(6, 224, 308, 1, 3);
    if (n > 0) {
        char c[4]; u8 last = (u8)(scroll + shown);
        render_text(8, 230, "SLIP", 7);
        c[0] = (char)('0' + (scroll + 1) / 10); c[1] = (char)('0' + (scroll + 1) % 10);
        c[2] = 0; render_text(44, 230, c, 15);
        render_text(68, 230, "-", 7);
        c[0] = (char)('0' + last / 10); c[1] = (char)('0' + last % 10); c[2] = 0;
        render_text(80, 230, c, 15);
        render_text(104, 230, "OF", 7);
        c[0] = (char)('0' + n / 10); c[1] = (char)('0' + n % 10); c[2] = 0;
        render_text(124, 230, c, 15);
    }
    render_text(8, 244, "UP/DN SCROLL  TAB DOSSIER  ESC BACK", 7);
}

static u8 case_final_verdict(void);   /* defined below with the epilogue */

/* render_dossier - the Board's third face: the case at a glance.  What the
 * campaign remembers (the consequence flags in plain language), where the case
 * stands, and - the point - which roads out of the finale are open right now,
 * given what you have and haven't secured.  Read-only; it moves as you do. */
void render_dossier(void)
{
    u8 cf = g_campaign.cflags;
    u8 fv = case_final_verdict();
    char num[6];
    u8 ops = 0, i;
    for (i = 0; i < CAMPAIGN_COUNT; ++i) if (g_campaign.results[i]) ops++;

    render_clear(1);
    render_rect(0, 0, SCREEN_W, 12, 9);
    render_text(6, 2, "CASE DOSSIER", 0);
    render_text(180, 2, "THE CICERO CASE", 0);

    /* Where the case stands. */
    render_text(14, 20, "STANDING", 5);
    render_text(96, 20, verdict_name(fv),
                (u8)(fv >= VERDICT_SOLID ? 8 : fv == VERDICT_WEAK ? 10 : 12));
    render_text(214, 20, "OPS", 5);
    {   /* "n/10" (or "10/10") without a leading zero */
        char *p = num;
        if (ops >= 10) *p++ = '1';
        *p++ = (char)('0' + ops % 10);
        *p++ = '/'; *p++ = '1'; *p++ = '0'; *p = 0;
        render_text(250, 20, num, 15);
    }
    render_rect(6, 32, 308, 1, 3);

    /* Case memory: the consequence flags, in plain language. */
    render_text(14, 38, "CASE MEMORY", 10);
    render_text(20, 52, "THE 1968 REEL", 7);
    render_text(170, 52, (cf & CF_REEL_SECURED) ? "SECURED" : "NOT SECURED",
                (u8)((cf & CF_REEL_SECURED) ? 8 : 2));
    render_text(20, 64, "PRESS - ADLER", 7);
    render_text(170, 64, (cf & CF_PRESS_CONTACT) ? "ESTABLISHED" : "NONE",
                (u8)((cf & CF_PRESS_CONTACT) ? 8 : 2));
    render_text(20, 76, "WIRE TRACE", 7);
    render_text(170, 76, (cf & CF_TRACE_LEFT) ? "FLAGGED - IA" : "CLEAN",
                (u8)((cf & CF_TRACE_LEFT) ? 12 : 8));
    render_text(20, 88, "CARINI'S WARRANT", 7);
    render_text(170, 88, (cf & CF_CARINI_BURNED) ? "CRACKED" : "INTACT",
                (u8)((cf & CF_CARINI_BURNED) ? 12 : 8));
    render_rect(6, 102, 308, 1, 3);

    /* The point: which finale roads are open right now (doc 04 s6). */
    render_text(14, 108, "ROADS OUT AT THE FINALE", 10);
    render_text(20, 122, "THE VERDICT", 14);
    render_text(160, 122, "ALWAYS OPEN", 8);
    render_text(20, 134, "THE FIRE", 14);
    render_text(160, 134, endings_road_open(FC_FIRE) ? "OPEN" :
                !(cf & CF_REEL_SECURED) ? "LOCKED: NO REEL" : "LOCKED: NO PRESS",
                (u8)(endings_road_open(FC_FIRE) ? 8 : 12));
    render_text(20, 146, "THE QUIET ROOM", 14);
    render_text(160, 146, endings_road_open(FC_DEAL) ? "OPEN" : "LOCKED: NO REEL",
                (u8)(endings_road_open(FC_DEAL) ? 8 : 12));
    render_rect(6, 160, 308, 1, 3);

    /* The agent carrying it. */
    render_text(14, 168, sparrow_callsign(), 9);
    render_text(120, 168, "TRUST", 7);
    fmt_uint(num, g_campaign.rookie.trust);
    render_text(168, 168, num, (u8)(g_campaign.rookie.trust >= 150 ? 8 : 10));
    render_text(214, 168, "XP", 7);
    fmt_uint(num, g_campaign.rookie.xp);   render_text(238, 168, num, 15);

    render_rect(6, 224, 308, 1, 3);
    render_text(8, 232, "THE CASE MOVES AS YOU DO.", 5);
    render_text(8, 244, "TAB  NEXT FACE          ESC  BACK", 7);
}

/* render_final_choice - the endgame branch (GS_FINALCHOICE, doc 04 s6).  The
 * meet is on tape and the counts are closed; the one thing still in your hands
 * is the 1968 reel.  Vale, who knew all along, has put an offer on the table.
 * Three roads out - each named, each shaded by the case you actually built.
 * There is no CANCEL: the case does not let you leave this room undecided. */
void render_final_choice(u8 sel)
{
    u8 i;
    u8 blink = (u8)((g_game.mission_clock >> 3) & 1u);
    render_clear(0);
    render_rect(0, 0, SCREEN_W, 12, 9);
    render_text(6, 2, "THE CICERO CASE  -  LAST CALL", 0);

    /* The set-up: everything is closed but one object - the reel, if you have
     * it.  The premise line forks on whether it was ever secured (doc 05). */
    render_text(12, 22, "THE MEET IS ON TAPE. THE COUNTS ARE", 7);
    render_text(12, 32, "CLOSED. ONE THING IS NOT:", 7);
    if (g_campaign.cflags & CF_REEL_SECURED)
        render_text(12, 46, "THE 1968 REEL IS STILL IN YOUR HANDS.", 14);
    else
        render_text(12, 46, "THE 1968 REEL SLIPPED THE NET.", 12);
    render_text(12, 62, "VALE KNEW YOU WERE LISTENING. HE PUT", 7);
    render_text(12, 72, "AN OFFER TO THE TABLE - AND TO YOU.", 7);

    render_rect(12, 86, 296, 1, 3);

    /* The three roads.  A road the campaign locked out (no reel, no press) is
     * greyed, marked, and reads its reason instead of its promise. */
    for (i = 0; i < FINAL_CHOICE_COUNT; ++i) {
        int y = 96 + i * 22;
        u8 on = (u8)(i == sel);
        u8 open = (u8)endings_road_open(i);
        u8 lab = (u8)(!open ? 2 : on ? 15 : 7);
        if (on) render_rect(8, y - 2, 304, 20, 3);
        render_text(14, y, !open ? "X" : on ? ">" : " ", (u8)(!open ? 12 : 15));
        render_text(26, y, endings_menu_label(i), lab);
        if (!open)
            render_text(26, y + 10, endings_road_lock(i), 12);   /* red reason */
        else
            render_text(26, y + 10, endings_menu_hint(i), (u8)(on ? 10 : 2));
    }

    render_rect(12, 172, 296, 1, 3);
    render_text(12, 182, "THIS ROAD ENDS:", 5);
    render_text(140, 182, endings_title_of(sel), 15);
    render_text(12, 196, "TRUST DECIDES HOW SPARROW REMEMBERS IT.",
                (u8)(endings_high_trust() ? 8 : 10));

    render_rect(6, 224, 308, 1, 3);
    render_text(8, 230, "SOMEONE IS ALWAYS LISTENING.", 15);
    render_text(8, 244, "UP/DOWN  CHOOSE ROAD    FIRE  COMMIT",
                (u8)(blink ? 7 : 6));
}

/* Recessed monitor bezel drawn into a plane set: a bevelled plastic surround -
 * a lit top-left edge and a shadowed bottom-right - so the monitor sits inside
 * the console instead of floating flat on it.  Drawn once into the background,
 * so the bevel costs nothing per frame. */
static void draw_bezel(u8 *const *pl, int x, int y, int w, int h)
{
    pl_rect(pl, x, y, w, h, 3);                 /* the surround face          */
    pl_rect(pl, x, y, w, 1, 4);                 /* lit top edge               */
    pl_rect(pl, x, y, 1, h, 4);                 /* lit left edge              */
    pl_rect(pl, x, y + h - 1, w, 1, 0);         /* shadowed bottom edge       */
    pl_rect(pl, x + w - 1, y, 1, h, 0);         /* shadowed right edge        */
    pl_rect(pl, x + 1, y + 1, w - 2, h - 2, 1); /* the recess                 */
    pl_rect(pl, x + 1, y + 1, w - 2, 1, 0);     /* inner shadow (recess lip)  */
    pl_rect(pl, x + 2, y + 9, w - 4, h - 11, 0);/* the black feed area         */
    pl_rect(pl, x + 2, y + 9, w - 4, 1, 3);     /* CRT glass top reflection    */
}

/* The static van chrome, painted once into the clean background planes. */
static void draw_chrome(u8 *const *pl)
{
    int y;
    pl_rect(pl, 0, 0, SCREEN_W, SCREEN_H, 2);   /* console body               */
    for (y = 3; y < SCREEN_H; y += 4)           /* faint brushed-metal grain  */
        pl_rect(pl, 0, y, SCREEN_W, 1, 1);
    draw_bezel(pl, ZM2_X, ZM2_Y, ZM2_W, ZM2_H);
    draw_bezel(pl, ZWIRE_X, ZWIRE_Y, ZWIRE_W, ZWIRE_H);
    draw_bezel(pl, ZM3_X, ZM3_Y, ZM3_W, ZM3_H);
    draw_bezel(pl, ZM4_X, ZM4_Y, ZM4_W, ZM4_H);
    draw_bezel(pl, 192, 168, 128, 88);
    /* the map viewport gets the same bevelled surround as the monitors */
    pl_rect(pl, VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, 1, 4);
    pl_rect(pl, VIEW_X - 1, VIEW_Y - 1, 1, VIEW_H + 2, 4);
    pl_rect(pl, VIEW_X, VIEW_Y + VIEW_H, VIEW_W + 1, 1, 0);
    pl_rect(pl, VIEW_X + VIEW_W, VIEW_Y - 1, 1, VIEW_H + 1, 0);
    pl_text(pl, 196, 169, "ORDERS", 7);
}

/* render_load_chrome / render_static_screen are portable (planar). */
void render_load_chrome(void)
{
    blit_sync();       /* a kicked restore may still be READING these planes */
    draw_chrome(s_bg_planes);
    s_restored = 0;    /* any pre-chrome restore is stale: force a fresh one */
    s_world_gen++;     /* the chrome just wiped the cached map tiles out of
                        * the background buffer: force the cache to repaint */
}

/* ========================================================================= *
 * 32-COLOUR STATIC SCREENS (5 bitplanes) - title & briefing noir art.
 * Portable composition: spl_* draw into a 5-plane buffer (s_splanes) bound per
 * target; the host decodes it (5 planes -> 32 colours) to PNG and the Amiga
 * displays it with a wider copper list, so the richer bitplane math is verified
 * without an emulator exactly like the in-game path.
 * ========================================================================= */
#define SPLANES 5

/* Noir night palette ($0RGB): blue sky gradient, teal haze, building greys,
 * reds, sodium/amber window lights, a green wire glow, cold whites. */
static const u16 s_pal32[32] = {
    0x000, 0x001, 0x012, 0x023, 0x134, 0x245, 0x357, 0x468,
    0x022, 0x044, 0x066, 0x354, 0x223, 0x334, 0x445, 0x556,
    0x667, 0x778, 0x900, 0xb20, 0xd40, 0x630, 0xa60, 0xda2,
    0xfd8, 0x352, 0x8b6, 0x120, 0x678, 0x9ab, 0xcde, 0xfff
};

static u8 *s_splanes[SPLANES];          /* 5-plane static buffer, bound per tgt */

static void spl_pset(int x, int y, u8 c)
{
    int off = y * ROWB + (x >> 3);
    u8 bit = (u8)(0x80 >> (x & 7));
    int p;
    if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) return;
    for (p = 0; p < SPLANES; ++p) {
        if ((c >> p) & 1) s_splanes[p][off] |= bit;
        else              s_splanes[p][off] &= (u8)~bit;
    }
}

/* Read back a 5-plane pixel's colour (so a moving effect can restore the exact
 * background it covered). */
static u8 spl_getpixel(int x, int y)
{
    int off = y * ROWB + (x >> 3), p;
    u8 bit = (u8)(0x80 >> (x & 7)), c = 0;
    if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) return 0;
    for (p = 0; p < SPLANES; ++p) if (s_splanes[p][off] & bit) c |= 1 << p;
    return c;
}

/* --- hero-art (.bwimg) display path ---------------------------------------- *
 * A baked .bwimg is a full-screen 5-bitplane picture plus its own 12-bit
 * palette (tools/genimage.py) - the Speedball-2 route: real hand-painted art
 * shown on the real chipset, no procedural generator between the artist and
 * the screen.  The blob body is PLANE-MAJOR (plane p at p*BPL_SIZE), the exact
 * layout of the static-screen buffer, so a picture loads with one flat copy
 * per plane on both targets and its palette drops straight into the copper. */
#define BWIMG_HDR    76                  /* magic..pad + 32-entry palette      */
#define BWIMG_PALOFF 12                  /* palette starts after the small hdr */
#define STATIC_SCREEN_COUNT (SCREEN_SPLASH + 1)
static const u8 *s_screen_img[STATIC_SCREEN_COUNT];  /* baked backdrop per id */
static u16 s_img_pal[32];                 /* palette parsed from the live image */
static u8  s_img_active;                  /* 1 while an image screen is shown   */

/* Bind a baked .bwimg backdrop to a static screen (splash, or a briefing
 * backdrop the live text composites over); NULL clears it and that screen
 * falls back to its procedural paint.  The blob is CPU-read only (copied into
 * the display buffer at compose), so it may live in slow RAM. */
void render_set_static_image(StaticScreen which, const void *blob)
{
    if ((int)which < STATIC_SCREEN_COUNT) s_screen_img[which] = (const u8 *)blob;
}

/* Non-zero if a baked backdrop is bound to a static screen. */
int render_has_static_image(StaticScreen which)
{
    return (int)which < STATIC_SCREEN_COUNT && s_screen_img[which] != NULL;
}

/* Boot-splash convenience wrappers (the splash is just SCREEN_SPLASH's image). */
void render_set_splash(const void *blob) { render_set_static_image(SCREEN_SPLASH, blob); }
int  render_has_splash(void) { return render_has_static_image(SCREEN_SPLASH); }

/* Copy a .bwimg body into the 5-plane static buffer and capture its palette. */
static void static_load_image(const u8 *blob)
{
    const u8 *body = blob + BWIMG_HDR;
    int p, k;
    for (p = 0; p < SPLANES; ++p)
        for (k = 0; k < BPL_SIZE; ++k)
            s_splanes[p][k] = body[p * BPL_SIZE + k];
    for (k = 0; k < 32; ++k)
        s_img_pal[k] = (u16)(((u16)blob[BWIMG_PALOFF + k * 2] << 8) |
                              blob[BWIMG_PALOFF + k * 2 + 1]);
    s_img_active = 1;
}

/* Byte-oriented 5-plane rect fill (edges masked, interior written whole). */
static void spl_rect(int x, int y, int w, int h, u8 c)
{
    int yy, p;
    u8 setb[SPLANES];
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    for (p = 0; p < SPLANES; ++p) setb[p] = (u8)(((c >> p) & 1) ? 0xFF : 0x00);
    for (yy = 0; yy < h; ++yy) {
        int dy = y + yy, xl = x, xr = x + w - 1;
        int bl = xl >> 3, br = xr >> 3, off = dy * ROWB, b;
        if (bl == br) {
            u8 mask = 0;
            for (b = xl; b <= xr; ++b) mask |= (u8)(0x80 >> (b & 7));
            for (p = 0; p < SPLANES; ++p)
                s_splanes[p][off + bl] =
                    (u8)((s_splanes[p][off + bl] & ~mask) | (setb[p] & mask));
        } else {
            u8 lmask = 0, rmask = 0;
            for (b = xl; b < (bl + 1) * 8; ++b) lmask |= (u8)(0x80 >> (b & 7));
            for (b = (br << 3); b <= xr; ++b)   rmask |= (u8)(0x80 >> (b & 7));
            for (p = 0; p < SPLANES; ++p) {
                int bb;
                s_splanes[p][off + bl] =
                    (u8)((s_splanes[p][off + bl] & ~lmask) | (setb[p] & lmask));
                for (bb = bl + 1; bb < br; ++bb) s_splanes[p][off + bb] = setb[p];
                s_splanes[p][off + br] =
                    (u8)((s_splanes[p][off + br] & ~rmask) | (setb[p] & rmask));
            }
        }
    }
}

/* 8x8 font, integer-scaled - the big title logo and small labels.
 *
 * Scale 1 (every label, every teletype character) writes each glyph ROW as
 * planar BYTES - the same fast path pl_text already uses on the game
 * screens.  The old inner loop issued a fully-clipped spl_rect PER SET
 * PIXEL: ~30 clip/mask/5-plane calls per character, which made "drawing
 * text" the single biggest CPU sink on a real 7 MHz 68000 (the crawling
 * teletype and code screen in the field reports).  Semantics unchanged:
 * only the glyph's ON pixels are forced to colour c, background shows
 * through.  Scaled text (the title logo) and screen-edge glyphs keep the
 * exact slow path - compose-time only, and they need the clipping. */
static void spl_glyph_slow(int cx, int y, const unsigned char *gly, u8 c,
                           int sc)
{
    int row, bit;
    for (row = 0; row < 8; ++row)
        for (bit = 0; bit < 8; ++bit)
            if (gly[row] & (0x80 >> bit))
                spl_rect(cx + bit * sc, y + row * sc, sc, sc, c);
}

static void spl_text(int x, int y, const char *s, u8 c, int sc)
{
    int cx = x;
    for (; s != NULL && *s; ++s, cx += 8 * sc) {
        unsigned char ch = (unsigned char)*s;
        const unsigned char *gly;
        int row, sh, bytep;
        if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) ch = '?';
        gly = font8x8[ch - FONT_FIRST];
        if (sc != 1 || cx < 0 || cx + 8 > SCREEN_W) {
            spl_glyph_slow(cx, y, gly, c, sc);  /* scaled / edge: exact clip */
            continue;
        }
        bytep = cx >> 3;
        sh = cx & 7;
        for (row = 0; row < 8; ++row) {
            int dy = y + row, off, p;
            u8 g = gly[row];
            if (g == 0 || dy < 0 || dy >= SCREEN_H) continue;
            off = dy * ROWB + bytep;
            if (sh == 0) {                          /* byte-aligned glyph */
                for (p = 0; p < SPLANES; ++p) {
                    if ((c >> p) & 1) s_splanes[p][off] |= g;
                    else              s_splanes[p][off] &= (u8)~g;
                }
            } else {                                /* split across two bytes */
                u8 gl = (u8)(g >> sh), gr = (u8)(g << (8 - sh));
                for (p = 0; p < SPLANES; ++p) {
                    if ((c >> p) & 1) {
                        s_splanes[p][off]     |= gl;
                        s_splanes[p][off + 1] |= gr;
                    } else {
                        s_splanes[p][off]     &= (u8)~gl;
                        s_splanes[p][off + 1] &= (u8)~gr;
                    }
                }
            }
        }
    }
}

/* Centre a scaled string horizontally. */
static void spl_text_c(int y, const char *s, u8 c, int sc)
{
    int n = 0;
    const char *t = s;
    while (t != NULL && *t) { ++n; ++t; }
    spl_text((SCREEN_W - n * 8 * sc) / 2, y, s, c, sc);
}

/* A filled disc (the moon / a lamp halo). */
static void spl_disc(int cx, int cy, int r, u8 c)
{
    int dy;
    for (dy = -r; dy <= r; ++dy) {
        int dx = 0;
        while (dx * dx + dy * dy <= r * r) ++dx;
        spl_rect(cx - dx + 1, cy + dy, 2 * dx - 1, 1, c);
    }
}

/* Ordered 50% dither of two colours over a rect - the pixel-artist's way to
 * fake the tones a 32-colour ramp can't hold (soft haloes, gradients, glass).
 * The checkerboard phase keys off (x+y) so adjacent rects tessellate. */
static void spl_dither(int x, int y, int w, int h, u8 ca, u8 cb)
{
    int yy, xx;
    for (yy = 0; yy < h; ++yy)
        for (xx = 0; xx < w; ++xx)
            spl_pset(x + xx, y + yy, (u8)(((x + xx + y + yy) & 1) ? ca : cb));
}

/* A dithered ring (annulus) between r_in and r_out - the moon's soft halo. */
static void spl_ring(int cx, int cy, int r_in, int r_out, u8 ca, u8 cb)
{
    int dy, dx;
    for (dy = -r_out; dy <= r_out; ++dy)
        for (dx = -r_out; dx <= r_out; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 > r_in * r_in && d2 <= r_out * r_out)
                spl_pset(cx + dx, cy + dy,
                         (u8)(((cx + dx + cy + dy) & 1) ? ca : cb));
        }
}

/* The main title: a Chicago-1988 night skyline under a hanging wire.  The
 * whole sky is ONE palette index (1); a copper band table sweeps it from
 * black overhead through night blues into the teal haze and the sodium glow
 * at the horizon - a genuinely smooth per-scanline gradient the palette
 * alone could never afford, and it fades in with the screen. */
/* Sky gradient + ground fade (bands on colour 1) and a copper CHROME sweep
 * down the logo face (6 steps each on colours 30 and 19): the Speedball-2
 * metal look - cold steel banding through BLACK, hot metal through WIRE, a
 * bright horizon flash mid-letter - at zero draw cost, in 12-bit colours the
 * 32-palette can't hold.  Below the skyline the ground fades to PURE BLACK,
 * so the title lockup sits on a clean stage instead of a busy street. */
static const CopperBand k_title_bands[25] = {
    {   0, 1, 0x000 },   /* black overhead            */
    {  18, 1, 0x001 },
    {  36, 1, 0x012 },
    {  54, 1, 0x022 },
    {  70, 1, 0x123 },
    {  86, 1, 0x134 },
    { 102, 1, 0x145 },
    { 116, 1, 0x066 },   /* teal haze                 */
    { 130, 1, 0x077 },
    { 140, 1, 0x188 },
    { 145, 1, 0x940 },   /* sodium glow at the roofline */
    { 150, 1, 0x112 },   /* the ground: a whisper of blue ... */
    { 164, 1, 0x000 },   /* ... fading to true black under the logo */
    { 168, 30, 0xFFF }, { 168, 19, 0xF65 },   /* logo chrome: bright cap   */
    { 175, 30, 0x9AB }, { 175, 19, 0xC22 },
    { 181, 30, 0x456 }, { 181, 19, 0x800 },   /* darkening to the horizon  */
    { 183, 30, 0xEEF }, { 183, 19, 0xF87 },   /* the horizon flash         */
    { 188, 30, 0x89A }, { 188, 19, 0xA11 },
    { 194, 30, 0xCDE }, { 194, 19, 0xB20 }    /* restore below the logo    */
};

static void title_window(int x, int y, u8 core, u8 bleed);

/* One skyline tower - the Bitmap Brothers silhouette kit.  style bits:
 * 0-1 facade kind (0 office grid, 1 deco window strips, 2 brownstone),
 * 4 stepped deco cap, 8 rooftop water tank, 16 fire escape. */
static void title_building(int bx, int bw, int top, int style)
{
    int x, y, kind = style & 3;
    spl_rect(bx, top, bw, 150 - top, 12);               /* body            */
    spl_rect(bx, top, 2, 150 - top, 14);                /* lit near edge   */
    spl_rect(bx + bw - 1, top, 1, 150 - top, 2);        /* dark far edge   */
    spl_rect(bx, top, bw, 1, 15);                       /* cornice         */
    for (x = bx + 2; x < bx + bw - 2; x += 6)
        spl_pset(x, top + 1, 14);                       /* parapet teeth   */
    for (y = top + 14; y < 144; y += 14)
        spl_rect(bx + 1, y, bw - 2, 1, 13);             /* ledge courses   */
    if (style & 4) {                                    /* deco setback cap */
        spl_rect(bx + 4, top - 10, bw - 8, 10, 12);
        spl_rect(bx + 4, top - 10, 2, 10, 14);
        spl_rect(bx + bw - 5, top - 10, 1, 10, 2);
        spl_rect(bx + 4, top - 10, bw - 8, 1, 15);
        for (x = bx + 6; x + 2 < bx + bw - 5; x += 5)
            spl_rect(x, top - 7, 2, 4, 21);             /* dim cap windows  */
    }
    if (kind == 0) {                                    /* office grid      */
        for (y = top + 5; y < 144; y += 8) {
            for (x = bx + 4; x + 4 < bx + bw; x += 7) {
                int r = (x * 13 + y * 7) % 7;
                if (r >= 4) { spl_rect(x, y, 3, 4, 27); continue; }
                title_window(x, y, (u8)(r == 0 ? 24 : r == 1 ? 22 : 21),
                             (u8)(r == 0 ? 22 : 12));
                spl_rect(x, y + 4, 3, 1, 2);            /* sill shadow      */
            }
        }
    } else if (kind == 1) {                             /* deco strips      */
        for (x = bx + 4; x + 2 < bx + bw - 2; x += 6) {
            spl_rect(x, top + 4, 2, 150 - top - 8, 27); /* mullion channel  */
            for (y = top + 6; y < 142; y += 9) {
                int r = (x * 7 + y * 13) % 5;
                if (r < 2) spl_rect(x, y, 2, 5, (u8)(r ? 21 : 22));
            }
        }
    } else {                                            /* brownstone       */
        for (y = top + 6; y < 144; y += 10) {
            for (x = bx + 3; x + 3 < bx + bw; x += 6) {
                int r = (x * 11 + y * 5) % 6;
                spl_rect(x - 1, y - 1, 4, 1, 13);       /* lintel           */
                spl_rect(x, y, 2, 4, (u8)(r < 2 ? 22 : r < 4 ? 21 : 27));
            }
        }
    }
    if (style & 8) {                                    /* rooftop water tank */
        spl_rect(bx + bw - 12, top - 9, 8, 1, 12);      /* conical lid      */
        spl_rect(bx + bw - 12, top - 8, 8, 6, 13);      /* the tank         */
        spl_rect(bx + bw - 12, top - 8, 8, 1, 14);      /* lit rim          */
        spl_pset(bx + bw - 11, top - 2, 0);             /* legs             */
        spl_pset(bx + bw - 6, top - 2, 0);
    }
    if (style & 16) {                                   /* fire escape      */
        for (y = top + 8; y < 140; y += 10) {
            spl_rect(bx + 3, y, bw - 8, 1, 13);         /* platform         */
            for (x = 0; x < bw - 10; ++x)               /* stair diagonal   */
                spl_pset(bx + 4 + x, y + 1 + (x * 8) / (bw - 10), 13);
        }
    }
}

/* A lit window: a bright warm core with a one-pixel dim bleed around it, so
 * the glass reads as glowing glass rather than a flat swatch. */
static void title_window(int x, int y, u8 core, u8 bleed)
{
    spl_rect(x - 1, y - 1, 5, 6, bleed);        /* soft bloom */
    spl_rect(x, y, 3, 4, core);                 /* hot core   */
}

static void static_title(void)
{
    /* The near skyline, tower by tower (see title_building's style bits). */
    static const struct { u16 x; u8 w, top, style; } k_bld[11] = {
        {   0, 26,  84, 12 },    /* deco cap + water tank        */
        {  28, 22, 106, 18 },    /* brownstone + fire escape     */
        {  52, 26,  58,  5 },    /* deco tower, window strips    */
        {  80, 24,  94,  0 },
        { 106, 30,  78,  1 },
        { 138, 26,  50,  4 },    /* the tall one: neon + beacon  */
        { 166, 22,  88,  2 },
        { 190, 28,  66,  0 },
        { 220, 26, 102, 18 },
        { 248, 30,  74,  5 },    /* second neon                  */
        { 280, 40,  92,  8 },    /* corner block + water tank    */
    };
    static const u16 sx[18] = { 14, 40, 66, 90, 118, 150, 176, 202, 224, 300,
                                52, 108, 168, 210, 284, 30, 132, 250 };
    static const u8  sy[18] = { 8, 18, 6, 26, 12, 20, 9, 30, 15, 22,
                                34, 4, 33, 28, 12, 27, 24, 38 };
    int x, i;

    /* Flat colour-1 fill: the copper band table paints the sky gradient AND
     * the ground's fade to true black under the title lockup. */
    spl_rect(0, 0, SCREEN_W, SCREEN_H, 1);
    static_set_bands(k_title_bands, 25);

    /* Starfield: cool pinpricks high in the sky, kept clear of the moon and
     * the skyline (deterministic, so they never land on a building). */
    for (i = 0; i < 18; ++i) {
        int px = sx[i], py = sy[i];
        if (px > 236 && px < 282 && py < 50) continue;   /* clear the moon */
        spl_pset(px, py, (u8)((i & 3) ? 29 : 31));
    }

    /* The moon: a dithered halo bleeding into the night, a cold disc with a
     * faint terminator on the away side and two maria, and a bright edge. */
    spl_ring(258, 30, 15, 21, 1, 9);            /* outer haze (sky<->teal)   */
    spl_ring(258, 30, 13, 16, 9, 30);           /* inner glow                */
    spl_disc(258, 30, 13, 30);                  /* the disc                  */
    spl_disc(262, 34, 11, 29);                  /* shaded away-side crescent */
    spl_disc(258, 30, 10, 30);                  /* relit near side           */
    spl_disc(255, 27, 2, 29);                   /* mare                      */
    spl_disc(261, 33, 1, 29);                   /* mare                      */
    spl_disc(253, 26, 3, 31);                   /* specular highlight        */

    /* A far bank of towers behind the near skyline - flat haze-dark slabs
     * with a couple of barely-lit windows each, so the city has depth. */
    {
        static const u16 fx2[9] = { 0, 34, 66, 92, 120, 168, 204, 244, 284 };
        static const u8  fw2[9] = { 30, 28, 22, 24, 40, 32, 36, 36, 36 };
        static const u8  ft2[9] = { 108, 98, 112, 104, 96, 106, 100, 110, 102 };
        for (i = 0; i < 9; ++i) {
            spl_rect((int)fx2[i], ft2[i], fw2[i], 150 - ft2[i], 2);
            spl_pset((int)fx2[i] + 4, ft2[i] + 6, 8);
            spl_pset((int)fx2[i] + fw2[i] - 5, ft2[i] + 11, 8);
        }
        spl_rect(126, 88, 1, 8, 2);             /* a far antenna mast        */
    }

    /* Two searchlight beams sweeping up from behind the far bank.  Drawn only
     * over bare sky pixels (colour 1), so they pass BEHIND the moon, the stars
     * and the far towers - light in the haze, not paint over the scene. */
    {
        int yy;
        for (yy = 6; yy < 108; ++yy) {
            int k, cxa = 90 + (100 - yy) / 3, cxb = 216 - (100 - yy) / 4;
            int half = 1 + (108 - yy) / 12;
            for (k = -half; k <= half; ++k) {
                if (spl_getpixel(cxa + k, yy) == 1 &&
                    ((cxa + k) * 7 + yy * 13) % 3 == 0)
                    spl_pset(cxa + k, yy, (u8)((((cxa + k) * 3 + yy) % 11) ? 9 : 10));
                if (spl_getpixel(cxb + k, yy) == 1 &&
                    ((cxb + k) * 7 + yy * 13) % 3 == 0)
                    spl_pset(cxb + k, yy, (u8)((((cxb + k) * 3 + yy) % 11) ? 9 : 10));
            }
        }
    }

    /* The hanging wire - a shallow catenary between two poles (the motif). */
    for (x = 0; x < SCREEN_W; ++x) {
        int yy = 84 - ((x - 160) * (x - 160)) / 768;
        spl_pset(x, yy - 1, 16);                /* upper sheen */
        spl_pset(x, yy, 17);
        spl_pset(x, yy + 1, 0);                 /* underside shadow */
    }
    spl_rect(40, 51, 3, 40, 0);                 /* left pole                 */
    spl_rect(278, 51, 3, 40, 0);                /* right pole                */

    /* The near skyline: detailed towers from the silhouette kit. */
    for (i = 0; i < 11; ++i)
        title_building((int)k_bld[i].x, k_bld[i].w, k_bld[i].top,
                       k_bld[i].style);

    /* Two neon bar signs bolted to the towers - a red frame around an amber
     * core, the one splash of saturated colour in the skyline. */
    spl_dither(139, 60, 10, 30, 19, 1);         /* red spill onto the facade */
    spl_rect(141, 62, 6, 26, 19);
    spl_rect(142, 64, 4, 22, 20);
    spl_rect(252, 80, 5, 20, 20);
    spl_rect(253, 82, 3, 16, 24);
    /* An aircraft-warning beacon on the tall tower's mast. */
    spl_rect(150, 30, 1, 10, 12);               /* the mast                  */
    spl_disc(150, 28, 2, 19);                   /* red beacon (glow)         */
    spl_pset(150, 28, 20);

    /* The ground: a single dark base line, then the copper fades the rest to
     * true black - the title lockup gets a clean stage, not a busy street. */
    spl_rect(0, 150, SCREEN_W, 1, 13);

    /* The author's byline, small and above the logo (the Sid Meier house
     * style): "DAVE ABELLAN'S  BLACK WIRE". */
    spl_text_c(158, "DAVE ABELLAN'S", 23, 1);

    /* Title logo: chunky embossed metal - a hard drop shadow, a top-left
     * highlight bevel, then the face on top.  BLACK is cold white, WIRE hot
     * red.  Drawing the bevel first and the face second leaves the highlight
     * peeking from the upper-left edge, the classic 16-bit chrome look. */
    spl_text(43, 173, "BLACK WIRE", 0, 3);      /* hard shadow               */
    spl_text(39, 169, "BLACK ", 31, 3);         /* white bevel (up-left)     */
    spl_text(39 + 6 * 8 * 3, 169, "WIRE", 20, 3);/* amber bevel on WIRE       */
    spl_text(40, 170, "BLACK ", 30, 3);         /* cold-white face           */
    spl_text(40 + 6 * 8 * 3, 170, "WIRE", 19, 3);/* red face                  */

    spl_rect(40, 198, 240, 1, 20);              /* rule (warm)               */
    spl_rect(40, 199, 240, 1, 0);
    spl_text_c(204, "THE CICERO TAPES", 23, 1);
    spl_text_c(224, "AN ORIGINAL AMIGA NOIR THRILLER", 15, 1);
    /* Build stamp, top-right sky: the one glance that tells a tester which
     * disk is actually in the drive (include/version.h, bumped per round).
     * It lives UP here because the blinking prompt erases its whole band at
     * the screen's foot every phase - a stamp down there gets half-eaten. */
    spl_text(SCREEN_W - 8 * (int)(sizeof(BW_VERSION) - 1) - 6, 4,
             BW_VERSION, 16, 1);
    /* the "PRESS FIRE" prompt blinks (drawn by static_animate). */
}

/* A rubber-stamp box: a double red border with slightly ragged corners and
 * the text inside, canted by stepping the rows - the CLASSIFIED look. */
static void brief_stamp(int x, int y, const char *txt)
{
    int n = 0; const char *t = txt;
    int w, h = 18;
    while (*t++) n++;
    w = n * 8 + 16;
    spl_rect(x, y, w, 2, 19);              spl_rect(x, y + h - 2, w, 2, 19);
    spl_rect(x, y, 2, h, 19);              spl_rect(x + w - 2, y, 2, h, 19);
    spl_rect(x + 2, y + 2, w - 4, 1, 18);  spl_rect(x + 2, y + h - 3, w - 4, 1, 18);
    spl_pset(x, y, 0); spl_pset(x + w - 1, y, 0);            /* worn corners */
    spl_pset(x, y + h - 1, 0); spl_pset(x + w - 1, y + h - 1, 0);
    spl_text(x + 8, y + 5, txt, 20, 1);
}

/* A dossier-style briefing listing the mission's real objectives - a
 * classified surveillance order on a charcoal case folder: rivet header, a
 * canted EYES ONLY stamp, the field agent, an objective CHECKLIST with drawn
 * boxes, a case number and a coffee ring for wear. */
/* The procedural briefing backdrop (the fallback when no baked brief.bwimg is
 * bound): a charcoal folder on a dark desk, a red header band with rivets, a
 * lit bevel and a coffee ring.  A baked backdrop replaces exactly this - the
 * overlay text below is drawn identically over either one. */
static void brief_backdrop(void)
{
    int cx, X = 18, W = SCREEN_W - 36;

    spl_rect(0, 0, SCREEN_W, SCREEN_H, 0);              /* desk               */
    spl_dither(0, 0, SCREEN_W, SCREEN_H, 0, 1);
    spl_rect(X + 4, 30, W, SCREEN_H - 40, 0);           /* cast shadow        */
    spl_rect(X, 26, W, SCREEN_H - 40, 11);              /* folder body        */
    spl_dither(X, 26, W, SCREEN_H - 40, 11, 12);        /* paper grain        */
    spl_rect(X, 26, W, 1, 14); spl_rect(X, 26, 1, SCREEN_H - 40, 14);  /* bevel */
    spl_rect(X, SCREEN_H - 15, W, 1, 0);
    spl_rect(X + W - 1, 26, 1, SCREEN_H - 40, 0);
    spl_rect(X, 26, W, 20, 18);                          /* header band        */
    spl_rect(X, 45, W, 1, 0);
    for (cx = X + 6; cx < X + W - 4; cx += 12) spl_disc(cx, 30, 1, 20);  /* rivets */
    spl_ring(X + W - 34, SCREEN_H - 26, 10, 12, 11, 21);/* coffee ring        */
}

/* The live briefing text - operation title, case number, field agent, the
 * objective checklist - composited over whichever backdrop is showing (baked
 * art or the procedural fallback).  Colours are s_pal32 indices; a baked
 * backdrop is palette-locked to s_pal32 (tools/genbrief.py) so they match. */
static void brief_overlay(void)
{
    static const char *onames[OBJ_TYPE_COUNT] = {
        "PLANT THE WIRE", "PHOTOGRAPH THE MEET", "EXTRACT THE AGENT",
        "INTERROGATE", "MAKE THE ARREST", "COLLECT EVIDENCE", "STAY UNSEEN",
        "GET THE MEET ON TAPE"
    };
    static const char hexd[] = "0123456789ABCDEF";
    char caseno[12];
    int y = 112, X = 18, W = SCREEN_W - 36;
    u8 i, op = (u8)(g_campaign.selected + 1);

    spl_text(X + 8, 32, "SURVEILLANCE ORDER", 24, 1);
    brief_stamp(X + W - 92, 52, "EYES ONLY");

    /* Case number, top-left under the header. */
    caseno[0] = 'C'; caseno[1] = 'A'; caseno[2] = 'S'; caseno[3] = 'E';
    caseno[4] = ' '; caseno[5] = '8'; caseno[6] = '8'; caseno[7] = '-';
    caseno[8] = hexd[(op >> 4) & 0xF]; caseno[9] = hexd[op & 0xF]; caseno[10] = 0;
    spl_text(X + 8, 54, caseno, 15, 1);

    /* Operation title, big, centred, with a hard shadow - scale 2 unless the
     * name is long enough to overrun the folder, then scale 1. */
    {
        int tn = 0; const char *tt = g_game.hdr.title;
        int tsc, tw, tx;
        while (tt && *tt) { ++tn; ++tt; }
        tsc = (tn * 16 <= W - 12) ? 2 : 1;
        tw = tn * 8 * tsc;
        tx = X + (W - tw) / 2;
        spl_text(tx + 1, 73, g_game.hdr.title, 0, tsc);
        spl_text(tx, 72, g_game.hdr.title, 24, tsc);
    }
    spl_rect(X + 8, 90, W - 16, 1, 18);

    /* Field agent line. */
    spl_text(X + 8, 98, "FIELD AGENT", 22, 1);
    spl_text(X + 108, 98, sparrow_surname(), 24, 1);
    spl_text(X + 184, 98, "/ SPARROW", 26, 1);

    /* Objective checklist: a drawn box per line - a red-cornered box for the
     * required, a hollow one for optional - then the typed objective. */
    for (i = 0; i < g_game.hdr.objective_count && y < 206; ++i) {
        Objective *o = &g_game.objectives[i];
        u8 opt = (u8)(!(o->flags & OF_REQUIRED));
        const char *nm = o->type < OBJ_TYPE_COUNT ? onames[o->type] : "?";
        spl_rect(X + 10, y, 8, 8, opt ? 15 : 20);       /* box border        */
        spl_rect(X + 11, y + 1, 6, 6, 11);              /* box interior      */
        if (!opt) { spl_pset(X + 11, y, 20); spl_pset(X + 17, y, 20);
                    spl_pset(X + 11, y + 7, 20); spl_pset(X + 17, y + 7, 20); }
        spl_text(X + 24, y, nm, (u8)(opt ? 16 : 24), 1);
        if (opt) spl_text(X + W - 52, y, "(OPT)", 15, 1);
        y += 15;
    }

    /* the "PRESS FIRE TO DEPLOY" prompt blinks (drawn by static_animate). */
}

/* Compose the briefing: a baked hero-art backdrop if one is bound (the live
 * text then reads as ink on the painted dossier), else the procedural folder -
 * then the live mission text over whichever it was. */
static void static_brief(void)
{
    if (s_screen_img[SCREEN_BRIEF] != NULL)
        static_load_image(s_screen_img[SCREEN_BRIEF]);   /* paint + palette   */
    else
        brief_backdrop();                                /* procedural folder */
    brief_overlay();                                     /* the live text     */
}

/* The Cicero case's overall verdict, aggregated from the played missions. */
static u8 case_final_verdict(void)
{
    int i, strong = 0, weak = 0, played = 0;
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        if (g_campaign.results[i] == 0) continue;         /* unplayed */
        played++;
        if (g_campaign.verdicts[i] >= VERDICT_SOLID) strong++;
        else if (g_campaign.verdicts[i] == VERDICT_DISMISSED) weak++;
    }
    if (played == 0) return VERDICT_WEAK;
    if (strong * 4 >= played * 3) return VERDICT_AIRTIGHT;
    if (strong * 2 >= played)     return VERDICT_SOLID;
    if (weak * 2 > played)        return VERDICT_DISMISSED;
    return VERDICT_WEAK;
}

/* Campaign epilogue: a dawn skyline, the Cicero case's final verdict, an
 * outcome line, and the rookie who carried it. */
static const CopperBand k_ending_bands[7] = {
    {  0, 3, 0x102 },    /* indigo night giving way   */
    { 14, 3, 0x214 },
    { 28, 3, 0x325 },
    { 42, 3, 0x536 },
    { 56, 3, 0x746 },
    { 70, 3, 0x855 },
    { 80, 3, 0xA63 }     /* gold on the horizon       */
};

/* The procedural ending backdrop (fallback): a copper-swept dawn sky, a low
 * sun cresting the horizon and a dim skyline.  A baked genending.bwimg replaces
 * exactly this; the epilogue text (ending_overlay) reads over either. */
static void ending_backdrop(void)
{
    static const u16 bx[8] = { 6, 42, 78, 118, 158, 198, 240, 288 };
    static const u8  bw2[8] = { 30, 26, 34, 32, 30, 34, 26, 28 };
    static const u8  bh2[8] = { 24, 42, 18, 34, 28, 44, 22, 36 };
    int i;

    /* Flat colour-3 sky; the copper sweeps it from indigo to dawn gold. */
    spl_rect(0, 0, SCREEN_W, 84, 3);
    static_set_bands(k_ending_bands, 7);
    spl_rect(0, 84, SCREEN_W, SCREEN_H - 84, 1);

    /* A low sun cresting the horizon, its glow dithered along the skyline
     * base - dawn after the Cicero case, but kept low so it sits under the
     * narration rather than behind it. */
    spl_disc(160, 88, 14, 24);
    spl_disc(160, 88, 10, 26);
    spl_dither(96, 82, 128, 2, 26, 3);

    for (i = 0; i < 8; ++i) {                            /* dim dawn skyline */
        int top = 84 - bh2[i];
        spl_rect(bx[i], top, bw2[i], bh2[i], 12);
        spl_dither(bx[i], top, bw2[i], 2, 12, 3);        /* hazy dawn rim     */
        spl_rect(bx[i], top, 1, bh2[i], 13);             /* backlit near edge */
        if (i & 1) spl_rect(bx[i] + 4, top + 5, 2, 3, 10);  /* a lit window   */
    }
}

/* The live epilogue text - the case's final verdict, the chosen ending's
 * narration and personal coda, and the rookie who carried it - over whichever
 * ending backdrop is showing (baked art or the procedural dawn). */
static void ending_overlay(void)
{
    u8 final = case_final_verdict();
    u8 tcol = (u8)(endings_choice() == FC_FIRE ? 19 :        /* red / burn   */
                   endings_choice() == FC_DEAL ? 26 : 23);   /* gold / cold  */
    u8 vcol;
    const char *line;
    char num[6];
    int i, y;

    spl_text_c(12, "THE CICERO TAPES", 20, 1);
    spl_text_c(26, endings_title(), tcol, 2);           /* the chosen ending */

    spl_rect(48, 48, SCREEN_W - 96, 1, 18);
    /* the ending's narration, line by line (doc 11 s11) */
    y = 58;
    for (i = 0; (line = endings_line((u8)i)) != 0; ++i) {
        spl_text_c(y, line, 30, 1);
        y += 12;
    }

    /* the personal coda, selected by the trust SPARROW carries out (doc 04) */
    spl_rect(48, 128, SCREEN_W - 96, 1, 18);
    spl_text_c(136, endings_coda(), 15, 1);
    /* a flag-aware beat: did the reel take Sloan down too? (VERDICT road) */
    if (endings_epilogue_tag()[0])
        spl_text_c(148, endings_epilogue_tag(), 20, 1);

    /* the case's aggregate standing, its procedural health, and the agent */
    vcol = (u8)(final == VERDICT_AIRTIGHT ? 26 : final == VERDICT_SOLID ? 24 :
                final == VERDICT_WEAK ? 22 : 19);
    spl_text_c(160, "THE CASE STANDS", 17, 1);
    spl_text_c(172, verdict_name(final), vcol, 1);
    /* a flag-aware procedural note: a cracked warrant, an attacked chain */
    if (endings_case_note()[0])
        spl_text_c(184, endings_case_note(), 21, 1);
    spl_text(84, 198, "XP", 17, 1);
    fmt_uint(num, g_campaign.rookie.xp);    spl_text(112, 198, num, 30, 1);
    spl_text(168, 198, "TRUST", 17, 1);
    fmt_uint(num, g_campaign.rookie.trust); spl_text(216, 198, num, 30, 1);
    spl_text_c(216, "A DAVE ABELLAN GAME", 20, 1);   /* the author's credit */
    /* "PRESS FIRE" prompt blinks (drawn by static_animate). */
}

/* Compose the epilogue: a baked dawn cityscape if one is bound, else the
 * procedural dawn - then the live verdict/narration over it. */
static void static_ending(void)
{
    if (s_screen_img[SCREEN_ENDING] != NULL)
        static_load_image(s_screen_img[SCREEN_ENDING]);
    else
        ending_backdrop();
    ending_overlay();
}

/* Defeat screen: the op collapsed.  A severed "black wire" over a heavy dark
 * field, the reason it failed, and where. */
static const CopperBand k_defeat_bands[6] = {
    {   0, 0, 0x000 },
    {  24, 0, 0x100 },   /* blood seeps in around the severed wire */
    {  38, 0, 0x200 },
    {  52, 0, 0x100 },
    {  68, 0, 0x000 },   /* back to black under the verdict text   */
    { 180, 0, 0x100 }    /* a last ember under the failure line    */
};

/* The procedural defeat backdrop (fallback): cold rain over a dark field, the
 * severed "black wire" drooping to a sparking gap, a red danger band, and the
 * grey newsprint column.  A baked gendefeat.bwimg replaces exactly this. */
static void defeat_backdrop(void)
{
    int x;
    spl_rect(0, 0, SCREEN_W, SCREEN_H, 0);
    static_set_bands(k_defeat_bands, 6);
    spl_rect(0, 0, SCREEN_W, 3, 18);                /* red danger band */

    /* Cold rain over the dark field - sparse dithered streaks, heavier low. */
    {
        int rx, ry, seed = 0x1F3B;
        for (rx = 0; rx < 90; ++rx) {
            seed = (seed * 1103515245 + 12345) & 0x7fffffff;
            {
                int px_ = (seed >> 8) % SCREEN_W;
                int py_ = 6 + ((seed >> 3) % (SCREEN_H - 12));
                int len = 2 + (py_ >> 6);              /* longer near the ground */
                for (ry = 0; ry < len; ++ry) spl_pset(px_, py_ + ry, 14);
            }
        }
    }

    /* the black wire, severed - the two ends droop toward a sparking gap. */
    for (x = 0; x < 138; ++x)          spl_pset(x, 40 + x / 46, 17);
    for (x = 182; x < SCREEN_W; ++x)   spl_pset(x, 43 - (x - 182) / 46, 17);
    spl_pset(137, 43, 20); spl_pset(136, 44, 20);   /* frayed / sparking ends */
    spl_pset(183, 43, 20); spl_pset(184, 44, 20);
    spl_ring(160, 44, 3, 7, 0, 19);                 /* an electric spark burst */
    spl_pset(159, 44, 20); spl_pset(161, 43, 20); spl_pset(160, 45, 24);

    spl_rect(64, 122, SCREEN_W - 128, 1, 18);       /* rule under the verdict */
    spl_rect(40, 178, SCREEN_W - 80, 30, 1);        /* grey newsprint column  */
    spl_rect(40, 178, SCREEN_W - 80, 1, 12);
}

/* The live defeat text - why the op collapsed and where - over whichever
 * defeat backdrop is showing (baked art or the procedural rain). */
static void defeat_overlay(void)
{
    const char *hdr, *sub;
    switch (g_game.fail_reason) {
        case FAIL_EVIDENCE: hdr = "EVIDENCE LOST";  sub = "THE FILE IS ASH."; break;
        case FAIL_TIME:     hdr = "WINDOW CLOSED";  sub = "THEY SLIPPED THE NET."; break;
        default:            hdr = "AGENT DOWN";     sub = "THE CASE DIES WITH HIM."; break;
    }
    spl_text_c(78, hdr, 19, 2);                     /* red, large */
    spl_text_c(104, sub, 30, 1);
    spl_text_c(134, g_game.hdr.title, 15, 1);
    spl_text_c(150, "OPERATION FAILED", 21, 1);

    /* Adler's three inches on page fourteen: the city does not notice.  That
     * is the punishment (doc 04 s6 / doc 11 s11 failure sample). */
    spl_text_c(184, "BEACON, PAGE 14, THREE INCHES:", 12, 1);
    spl_text_c(196, "UNIDENTIFIED MAN FOUND, CICERO.", 15, 1);
    spl_text_c(214, "THE CITY DID NOT NOTICE.", 21, 1);
    /* "PRESS FIRE" prompt blinks (drawn by static_animate). */
}

/* Compose the defeat: a baked rain-noir scene if one is bound, else procedural
 * - then the live failure verdict over it. */
static void static_defeat(void)
{
    if (s_screen_img[SCREEN_DEFEAT] != NULL)
        static_load_image(s_screen_img[SCREEN_DEFEAT]);
    else
        defeat_backdrop();
    defeat_overlay();
}

/* Controls / how-to-play, reached from the title so a tester knows the rig:
 * a field-manual dossier - movement, the action keys, and the order hotkeys. */
static void static_controls(void)
{
    /* Eleven order hotkeys, laid out 6 + 5 (matches input.c's rawkey table). */
    static const char *col1[6] = { "O  MOVE", "W  WAIT", "H  HIDE",
                                   "S  SEARCH", "B  BUG", "T  SHADOW" };
    static const char *col2[5] = { "P  PHOTO", "I  INTERR", "A  ARREST",
                                   "R  RETREAT", "U  USE ITEM" };
    int i;
    spl_rect(0, 0, SCREEN_W, SCREEN_H, 2);
    spl_rect(0, 0, SCREEN_W, 22, 18);
    spl_text(8, 7, "FIELD MANUAL - CONTROLS", 31, 1);
    spl_text_c(30, "-- KNOW YOUR RIG --", 20, 1);
    spl_rect(16, 42, 288, 198, 12);
    spl_rect(18, 44, 284, 194, 1);

    spl_text(28, 52, "MOVEMENT", 23, 1);
    spl_rect(28, 61, 264, 1, 18);
    spl_text(40, 66, "MOUSE P1 JOY P2 OR ARROWS", 30, 1);
    spl_text(40, 76, "STEER THE CURSOR AND THE AGENT", 15, 1);

    spl_text(28, 92, "ACTION", 23, 1);
    spl_rect(28, 101, 264, 1, 18);
    spl_text(40, 104, "L-CLICK / RETURN", 30, 1);  spl_text(184, 104, "SELECT", 15, 1);
    spl_text(40, 112, "ESC", 30, 1);            spl_text(184, 112, "BACK", 15, 1);
    spl_text(40, 120, "TAB", 30, 1);            spl_text(184, 120, "MAP - ORDERS", 15, 1);
    spl_text(40, 128, "F1", 30, 1);             spl_text(184, 128, "PAUSE", 15, 1);
    spl_text(40, 136, "SPACE 1-4 M D", 30, 1);  spl_text(184, 136, "REC/CH/MARK/DARK", 15, 1);

    spl_text(28, 142, "ORDERS  (HOTKEYS)", 23, 1);
    spl_rect(28, 151, 264, 1, 18);
    for (i = 0; i < 6; ++i) {
        int y = 156 + i * 9;
        spl_text(40, y, col1[i], 30, 1);
        if (i < 5) spl_text(170, y, col2[i], 30, 1);
    }
    spl_text_c(214, "TAPE ROLLS ON SPACE. TAPE IS FINITE.", 20, 1);
    /* "PRESS FIRE TO RETURN" prompt blinks (drawn by static_animate). */
}

/* Case-code entry: the static dossier card; the live code line, cursor and
 * status are drawn by static_animate from render_set_code_line - but only
 * when they CHANGE (the dirty flag): repainting the whole 18-slot band every
 * frame costs tens of milliseconds of 7 MHz CPU on the displayed buffer,
 * which is a visibly crawling screen on real hardware. */
static char s_code_line[24];
static u8   s_code_cursor, s_code_status;
static u8   s_code_dirty;

void render_set_code_line(const char *code, u8 cursor, u8 status)
{
    int i = 0;
    if (code != NULL)
        for (; i < 23 && code[i]; ++i) s_code_line[i] = code[i];
    s_code_line[i] = 0;
    s_code_cursor = cursor;
    s_code_status = status;
    s_code_dirty = 1;
}

static void static_code(void)
{
    spl_rect(0, 0, SCREEN_W, SCREEN_H, 2);
    spl_rect(0, 0, SCREEN_W, 22, 18);
    spl_text(8, 7, "CASE CODE", 31, 1);
    spl_text_c(30, "-- RESTORE AN OPERATION --", 20, 1);
    spl_rect(16, 44, 288, 178, 12);
    spl_rect(18, 46, 284, 174, 1);
    spl_text_c(58, "ENTER THE CODE FROM YOUR", 15, 1);
    spl_text_c(70, "LAST EVIDENCE BOARD", 15, 1);
    /* the code slots + status are live (drawn by static_animate) */
    spl_text(36, 168, "LEFT/RIGHT", 23, 1);  spl_text(140, 168, "PICK A SLOT", 15, 1);
    spl_text(36, 180, "UP/DOWN", 23, 1);     spl_text(140, 180, "CHANGE LETTER", 15, 1);
    spl_text(36, 192, "FIRE", 23, 1);        spl_text(140, 192, "VERIFY CODE", 15, 1);
    spl_text(36, 204, "ESC", 23, 1);         spl_text(140, 204, "BACK TO TITLE", 15, 1);
}

/* Boot teletype: the Cicero brief types itself onto a secure terminal, one
 * character per frame, phosphor green, then the directive stamp slams in.
 * The typing is pure s_sframe-driven accumulation into the static buffer. */
static const char *k_intro_lines[12] = {
    "FROM: DIRECTOR, ORGANIZED CRIME DESK",
    "TO:   UNIT 7 - MOBILE SURVEILLANCE",
    "",
    "THE OUTFIT IS MOVING MONEY THROUGH",
    "CICERO AGAIN.  WAREHOUSES.  UNIONS.",
    "COPS ON THE PAYROLL.  WITNESSES GO",
    "QUIET, OR GO MISSING.",
    "",
    "YOU GET A VAN, A WIRE, AND ONE",
    "GREEN AGENT WHO TRUSTS YOU.",
    "",
    "BUILD THE CASE.  KEEP HIM ALIVE."
};
static u16 s_type_prev;                  /* characters already typed */

static void static_intro(void)
{
    spl_rect(0, 0, SCREEN_W, SCREEN_H, 0);
    spl_rect(0, 0, SCREEN_W, 20, 18);               /* red classification bar */
    spl_text(8, 6, "SECURE TELETYPE - EYES ONLY", 31, 1);
    spl_text(252, 6, "NOV 88", 24, 1);
    spl_rect(16, 30, SCREEN_W - 32, 1, 27);         /* dim phosphor rules     */
    spl_rect(16, 226, SCREEN_W - 32, 1, 27);
    s_type_prev = 0;
    /* the message itself types in per frame (static_animate) */
}

/* Total characters across the teletype lines (blank lines cost nothing). */
static u16 intro_total_chars(void)
{
    u16 n = 0;
    int i, k;
    for (i = 0; i < 12; ++i)
        for (k = 0; k_intro_lines[i][k]; ++k) n++;
    return n;
}

/* Non-zero while the teletype is still revealing characters.  The intro's
 * clatter SFX is gated on this so it stops exactly when the message finishes
 * typing - not at a fixed tick that overran the text and beeped on past
 * "PRESS FIRE". */
int render_intro_typing(void)
{
    return s_sframe < intro_total_chars();
}

/* Map a typed-character index to its line/column. */
static void intro_locate(u16 index, int *line, int *col)
{
    int i, len;
    for (i = 0; i < 12; ++i) {
        len = 0;
        while (k_intro_lines[i][len]) len++;
        if (index < (u16)len) { *line = i; *col = (int)index; return; }
        index = (u16)(index - len);
    }
    *line = 11; *col = 0;
}

/* Compose the "reading from disk" card: shown synchronously before a real
 * floppy load (long seconds on hardware) so the player sees intent instead
 * of a frozen screen.  Composed at full brightness by render_loading_card. */
static void loading_compose(void)
{
    int p, k, x;
    int dx = 100, dy = 78, dw = 120, dh = 44;
    s_img_active = 0;                    /* the card draws in the noir palette */
    for (p = 0; p < SPLANES; ++p)
        for (k = 0; k < BPL_SIZE; ++k) s_splanes[p][k] = 0;
    static_set_bands(NULL, 0);

    /* The surveillance wire, strung across the top - the house motif. */
    for (x = 0; x < SCREEN_W; ++x) {
        int yy = 30 - ((x - 160) * (x - 160)) / 1400;
        spl_pset(x, yy - 1, 16);
        spl_pset(x, yy, 17);
    }
    brief_stamp(212, 40, "EYES ONLY");

    /* A reel-to-reel deck mid-frame (the splash's machine, at card size):
     * chassis, two spooling reels with lit rims and hubs, the tape path over
     * a centre head stack, a red REC lamp and a small VU meter. */
    spl_rect(dx, dy, dw, dh, 12);                   /* chassis            */
    spl_rect(dx, dy, dw, 2, 14);                    /* lit top edge       */
    spl_rect(dx, dy, 2, dh, 13);
    spl_rect(dx, dy + dh - 2, dw, 2, 0);            /* shadow lip         */
    spl_rect(dx + dw - 2, dy, 2, dh, 0);
    for (k = 0; k < 2; ++k) {
        int rcx = k ? dx + dw - 30 : dx + 30;
        spl_disc(rcx, dy + 19, 13, 13);             /* the reel           */
        spl_ring(rcx, dy + 19, 10, 13, 2, 13);      /* wound tape pack    */
        spl_ring(rcx, dy + 19, 12, 13, 16, 13);     /* lit rim            */
        spl_disc(rcx, dy + 19, 4, 16);              /* hub                */
        spl_disc(rcx, dy + 19, 1, 2);
        spl_pset(rcx + 6, dy + 13, 17);             /* a spoke catch      */
        spl_pset(rcx - 6, dy + 25, 17);
    }
    spl_rect(dx + 30, dy + 6, dw - 60, 1, 16);      /* tape over the heads */
    spl_rect(dx + 30, dy + 32, dw - 60, 1, 13);
    spl_rect(dx + dw / 2 - 3, dy + 12, 6, 12, 13);  /* head stack          */
    spl_rect(dx + dw / 2 - 3, dy + 12, 6, 1, 16);
    spl_disc(dx + 10, dy + 38, 2, 18);              /* REC lamp            */
    spl_pset(dx + 10, dy + 38, 19);
    spl_rect(dx + dw - 30, dy + 36, 20, 5, 0);      /* VU meter            */
    spl_rect(dx + dw - 30, dy + 36, 20, 1, 13);
    for (k = 0; k < 6; ++k)
        spl_pset(dx + dw - 28 + k * 3, dy + 39, (u8)(k < 4 ? 25 : 19));
    spl_rect(dx + dw - 28 + 13, dy + 37, 1, 3, 30); /* the needle          */

    /* The card itself: title lockup (kept off the CRT overscan edges),
     * status line, and the unit's letterhead rules. */
    spl_rect(40, 136, SCREEN_W - 80, 1, 21);
    spl_text_c(143, "ACCESSING", 17, 1);
    spl_text_c(153, "CASE FILES", 23, 2);
    spl_text_c(174, "READING FROM DISK - STAND BY", 15, 1);
    spl_rect(40, 188, SCREEN_W - 80, 1, 21);
    spl_text_c(228, "UNIT 7 - MOBILE SURVEILLANCE", 17, 1);
}


/* An impossible screen id: parks s_static_shown so the NEXT real static
 * screen always recomposes over the loading card. */
#define SCREEN_NONE ((StaticScreen)0xFF)

/* Clear the 5-plane buffer and paint the requested static screen. */
static void static_compose(StaticScreen which)
{
    int p, k;
    s_img_active = 0;                    /* a procedural screen owns the palette */
    if (which == SCREEN_SPLASH && s_screen_img[SCREEN_SPLASH] != NULL) {
        static_set_bands(NULL, 0);       /* a finished picture needs no bands */
        static_load_image(s_screen_img[SCREEN_SPLASH]);  /* planes + palette   */
        return;
    }
    for (p = 0; p < SPLANES; ++p)
        for (k = 0; k < BPL_SIZE; ++k) s_splanes[p][k] = 0;
    static_set_bands(NULL, 0);          /* screens with gradients re-set them */
    if (which == SCREEN_BRIEF)         static_brief();
    else if (which == SCREEN_ENDING)   static_ending();
    else if (which == SCREEN_DEFEAT)   static_defeat();
    else if (which == SCREEN_CONTROLS) static_controls();
    else if (which == SCREEN_CODE)     static_code();
    else if (which == SCREEN_INTRO)    static_intro();
    else                               static_title();
}

/* The title wire's y at column x (matches static_title's catenary). */
static void static_wire_pixel(int x, u8 top, u8 bot)
{
    int yy = 84 - ((x - 160) * (x - 160)) / 768;
    spl_pset(x, yy, top);
    spl_pset(x, yy + 1, bot);
}

/* A bright spark that runs along the wire; the previous one is erased back to
 * the plain wire colour so it leaves no trail. */
static void static_spark(void)
{
    int x;
    if (s_spark_prev >= 0) static_wire_pixel(s_spark_prev, 17, 0);
    x = (int)((s_sframe * 3) % SCREEN_W);
    static_wire_pixel(x, 31, 24);           /* white spark, warm under-glow */
    s_spark_prev = x;
}

/* Blink a centred prompt on/off (~0.5 s at 50 Hz); 'bg' repaints the line off.
 * Only REDRAWS when the blink phase actually flips (or on a fresh screen):
 * clearing a full-width band and re-laying the text every frame is real
 * milliseconds on a 7 MHz 68000 drawing into the visible buffer - one of the
 * costs that made the real A500+ crawl.  Only one static screen animates at
 * a time, so a single phase latch serves every caller. */
static void static_prompt_blink(int y, const char *txt, u8 bg)
{
    static u8 s_blink_prev = 0xFF;
    u8 on = (u8)((((s_sframe / 24) & 1) == 0) ? 1 : 0);
    if (s_sframe <= 1) s_blink_prev = 0xFF;     /* fresh screen: force draw */
    if (on == s_blink_prev) return;
    s_blink_prev = on;
    spl_rect(0, y - 1, SCREEN_W, 10, bg);
    if (on) spl_text_c(y, txt, 22, 1);
}

/* Deliver the static screen's copper bands at the current fade level (host:
 * decode-time, so a no-op; Amiga: rewrites the static copper's band slots). */
static void static_band_load(u8 level);

/* Load the 32-colour palette scaled by the fade level (0=black .. 16=full). */
static void static_fade_apply(u8 level)
{
    const u16 *base = s_img_active ? s_img_pal : s_pal32;
    u16 tmp[32];
    int i;
    for (i = 0; i < 32; ++i) {
        u16 v = base[i];
        u16 r = (u16)((((v >> 8) & 0xF) * level) / 16);
        u16 g = (u16)((((v >> 4) & 0xF) * level) / 16);
        u16 b = (u16)((((v)      & 0xF) * level) / 16);
        tmp[i] = (u16)((r << 8) | (g << 4) | b);
    }
    static_pal_load(tmp);
    static_band_load(level);
}

/* Title atmosphere: a few skyline windows flicker, and rain falls through the
 * sky.  Each drop restores the exact background it covered last frame (read back
 * with spl_getpixel), so it never eats the moon, wire or buildings. */
static void title_atmosphere(void)
{
    static const u16 wx[5] = { 34, 100, 152, 214, 288 };
    static const u8  wy[5] = { 112, 96, 122, 104, 118 };
    int d, f, k;

    for (f = 0; f < 5; ++f) {                     /* flickering lit windows */
        u8 lit = (u8)(((s_sframe / 12 + (u16)f * 5u) & 3u) != 0u);
        spl_rect(wx[f], wy[f], 3, 4, (u8)(lit ? 24 : 12));
    }

    for (d = 0; d < RAIN_DROPS; ++d) {
        int x = (d * 53 + 11) % SCREEN_W;
        int cy = ((int)s_sframe * 3 + d * 7) % 76 + 2;   /* falls through sky */
        if (s_sframe > 1)                          /* restore last drop */
            for (k = 0; k < 3; ++k)
                spl_pset(x, (int)s_rain_py[d] + k, s_rain_bg[d][k]);
        for (k = 0; k < 3; ++k) s_rain_bg[d][k] = spl_getpixel(x, cy + k);
        for (k = 0; k < 3; ++k) spl_pset(x, cy + k, 29);
        s_rain_py[d] = (u8)cy;
    }
}

/* Per-frame animation for a shown static screen: advance the fade, run the
 * spark and blink the prompt.  s_splanes is already bound by the caller.
 * Palette/band delivery is DIRTY-CHECKED: the copper list is only rewritten
 * on the sixteen frames where the fade level actually changes, then never
 * again - steady-state list rewrites raced the copper's own fetch and made
 * the title shimmer. */
static void static_animate(StaticScreen which)
{
    static u8 s_fade_prev = 0xFF;
    s_sframe++;
    if (s_sframe == 1) s_fade_prev = 0xFF;     /* fresh screen: force delivery */
    if (s_fade < 16) s_fade++;
    if (which == SCREEN_TITLE) {
        /* The atmosphere belt runs every OTHER frame: ~200 read-modify-write
         * pixel ops across five planes cost real milliseconds on a 68000
         * that is ALSO losing chip-bus slots to a 5-bitplane display (the
         * emulator measured the full belt at most of the title's frame
         * time).  At half rate the rain still reads as rain and the title's
         * input response roughly doubles. */
        if (s_sframe & 1u) {
            static_spark();
            title_atmosphere();
        }
        static_prompt_blink(240, "FIRE BEGIN   DOWN CONTROLS   UP CODE", 1);
    } else if (which == SCREEN_BRIEF) {
        static_prompt_blink(232, "PRESS FIRE TO DEPLOY", 1);
    } else if (which == SCREEN_ENDING) {
        static_prompt_blink(232, "PRESS FIRE", 1);
    } else if (which == SCREEN_DEFEAT) {
        static_prompt_blink(232, "PRESS FIRE", 0);
    } else if (which == SCREEN_CONTROLS) {
        static_prompt_blink(226, "PRESS FIRE TO RETURN", 1);
    } else if (which == SCREEN_INTRO) {
        /* Type the brief: one character per frame; a phosphor cursor rides
         * the write head, and the directive stamp slams in once it is done. */
        u16 total = intro_total_chars();
        u16 want = (u16)(s_sframe < total ? s_sframe : total);
        int line, col;
        if (s_type_prev < total) {              /* erase the old cursor      */
            intro_locate(s_type_prev, &line, &col);
            spl_rect(24 + col * 8, 44 + line * 12, 8, 9, 0);
        }
        while (s_type_prev < want) {            /* reveal new characters     */
            char one[2];
            intro_locate(s_type_prev, &line, &col);
            one[0] = k_intro_lines[line][col]; one[1] = 0;
            spl_text(24 + col * 8, 44 + line * 12, one,
                     (u8)(line < 2 ? 15 : 26), 1);
            s_type_prev++;
        }
        if (want < total) {                     /* the write head            */
            intro_locate(want, &line, &col);
            if ((s_sframe / 6) & 1)
                spl_rect(24 + col * 8, 44 + line * 12, 8, 9, 26);
        } else if (s_sframe > (u16)(total + 30)) {
            /* the stamp: THE CICERO DIRECTIVE, boxed in red.  It slams in
             * ONCE - redrawing the box and its text every frame kept a real
             * 68000 busy for nothing (the pixels never change). */
            if (s_sframe == (u16)(total + 31)) {
                spl_rect(52, 196, 216, 24, 0);
                spl_rect(52, 196, 216, 1, 19);
                spl_rect(52, 219, 216, 1, 19);
                spl_rect(52, 196, 1, 24, 19);
                spl_rect(267, 196, 1, 24, 19);
                spl_text_c(204, "THE CICERO DIRECTIVE", 19, 1);
            }
            static_prompt_blink(236, "PRESS FIRE", 0);
        }
    } else if (which == SCREEN_CODE) {
        /* Live code line: 18 slots, the cursor slot underlined and blinking.
         * Repainted only when the line/cursor CHANGED or the caret blink
         * flipped - the full band is a real chunk of 7 MHz time and this is
         * an interactive screen (it was crawling on hardware). */
        static u8 s_caret_prev = 0xFF;
        u8 caret_on = (u8)((((s_sframe / 12) & 1) == 0) ? 1 : 0);
        if (s_sframe <= 1) s_caret_prev = 0xFF;
        if (s_code_dirty || caret_on != s_caret_prev) {
            int x0 = (SCREEN_W - CODE_CHARS * 14) / 2, i;
            s_code_dirty = 0;
            s_caret_prev = caret_on;
            spl_rect(x0 - 6, 96, CODE_CHARS * 14 + 12, 40, 1);  /* the band  */
            for (i = 0; i < CODE_CHARS && s_code_line[i]; ++i) {
                char one[2];
                u8 cur = (u8)(i == s_code_cursor);
                one[0] = s_code_line[i]; one[1] = 0;
                spl_text(x0 + i * 14 + 3, 104, one,
                         (u8)(cur ? 31 : 29), 1);
                if (cur && caret_on)
                    spl_rect(x0 + i * 14 + 1, 114, 12, 2, 24);  /* caret on  */
                else
                    spl_rect(x0 + i * 14 + 1, 114, 12, 2, (u8)(cur ? 18 : 13));
            }
            spl_rect(0, 140, SCREEN_W, 12, 1);                  /* status    */
            if (s_code_status == 1)
                spl_text_c(142, "CODE REJECTED - CHECK IT AGAINST THE BOARD", 19, 1);
            else if (s_code_status == 2)
                spl_text_c(142, "CODE ACCEPTED - CASE RESTORED", 26, 1);
            else
                spl_text_c(142, "THE WIRE REMEMBERS WHAT YOU TYPE", 15, 1);
        }
    }
    if (s_fade != s_fade_prev) {               /* deliver only on change */
        static_fade_apply(s_fade);
        s_fade_prev = s_fade;
    }
}

/* ========================================================================= *
 * HOST TARGET: memory bitplanes + PPM decode
 * ========================================================================= */
#ifdef TARGET_HOST
#include <stdio.h>
#include <string.h>

/* 4-byte aligned backing.  Each 4-plane frame buffer is ONE contiguous block
 * (planes BPL_SIZE apart), exactly like the chip-RAM layout on the Amiga - the
 * single-blit whole-frame restore depends on that contiguity on both targets. */
static u32 s_hb_back[BPLANES * BPL_SIZE / 4];
static u32 s_hb_bg[BPLANES * BPL_SIZE / 4];
static u8  s_hs[SPLANES][BPL_SIZE];     /* 5-plane static-screen buffer */

/* Host blits complete inside the call; there is never anything to wait on. */
static void blit_sync(void) { }

/* Host: bands are applied at decode time by render_screenshot. */
static void static_band_load(u8 level) { (void)level; }

/* Software model of the Amiga blitter's rectangular word copy / fill.  It is
 * byte-exact to the hardware: the same (words,lines,mod) descriptors verified
 * here drive the real blitter on the Amiga (see the TARGET_AMIGA versions).
 * Amiga words are big-endian, so a filled word stores its hi byte first. */
static void blt_copy(u8 *dst, const u8 *src, int words, int lines,
                     int dmod, int smod)
{
    int l, w;
    for (l = 0; l < lines; ++l) {
        for (w = 0; w < words; ++w) {
            dst[0] = src[0]; dst[1] = src[1];
            dst += 2; src += 2;
        }
        dst += dmod; src += smod;
    }
}

static void blt_fill(u8 *dst, u16 value, int words, int lines, int dmod)
{
    u8 hi = (u8)(value >> 8), lo = (u8)(value & 0xFF);
    int l, w;
    for (l = 0; l < lines; ++l) {
        for (w = 0; w < words; ++w) {
            dst[0] = hi; dst[1] = lo;
            dst += 2;
        }
        dst += dmod;
    }
}

static u8 s_hb_radar[RADAR_PLAQ_BB * BPLANES * RADAR_PLAQ_MAXH];

void render_init(void)
{
    int p;
    for (p = 0; p < BPLANES; ++p) {
        s_planes[p] = (u8 *)(void *)s_hb_back + p * ROWB;   /* interleaved */
        s_bg_planes[p] = (u8 *)(void *)s_hb_bg + p * ROWB;
    }
    s_radar_stage = s_hb_radar;
    s_radar_dirty = 1;
    render_set_palette(s_palette_ingame, NUM_COLORS);
    s_restored = 0;
}

void render_shutdown(void) { }

void render_set_palette(const u16 *pal, u8 count)
{
    u8 i;
    if (count > 32) count = 32;
    for (i = 0; i < count; ++i) s_pal[i] = pal[i];
    s_pal_count = count;
}

void render_end_frame(void) { }        /* host present is render_screenshot() */

/* Leaving a static screen just drops the flag; the game buffers are untouched. */
static void static_leave(void) { s_static_active = 0; }

/* Host: no pacing to keep and no copper to guard. */
void render_idle_frame(void) { }

/* Host: the pointer is a hardware sprite - nothing to draw here. */
void render_pointer_update(int x, int y) { (void)x; (void)y; }
void render_pointer_busy(u8 on) { (void)on; }

/* Host: no vertical blank exists; the loop free-runs, so each call IS one
 * elapsed frame.  That keeps main.c's accumulator ticking logic every second
 * frame, exactly the old fixed cadence the tests were built on. */
u32 render_vblanks(void)
{
    static u32 n;
    return ++n;
}

void render_loading_card(void)
{
    int p;
    for (p = 0; p < SPLANES; ++p) s_splanes[p] = s_hs[p];
    loading_compose();
    s_fade = 16;
    static_fade_apply(16);             /* the 32-colour palette, full bright -
                                        * same order as the Amiga path */
    s_static_active = 1;
    s_static_shown = SCREEN_NONE;      /* next static screen recomposes */
}

/* Host: the faded palette drives the PPM decode (s_pal holds up to 32). */
static void static_pal_load(const u16 *pal) { render_set_palette(pal, 32); }

void render_static_screen(StaticScreen which)
{
    int p;
    for (p = 0; p < SPLANES; ++p) s_splanes[p] = s_hs[p];
    if (!s_static_active || s_static_shown != which) {
        static_compose(which);
        s_fade = 0; s_sframe = 0; s_spark_prev = -1;
        s_static_shown = which;
    }
    static_animate(which);          /* fade-in + spark + blinking prompt */
    s_static_active = 1;
}

void render_screenshot(const char *path)
{
    FILE *f = fopen(path, "wb");
    int x, y, p, bi = 0;
    int np = s_static_active ? SPLANES : BPLANES;
    u8 *const *pl = s_static_active ? s_splanes : s_planes;
    int stride = s_static_active ? ROWB : GROWB;   /* static: plane-major */
    const CopperBand *bands = s_static_active ? s_sbands : s_gbands;
    u8 nb = s_static_active ? s_sband_count : s_gband_count;
    u16 pal[32];
    if (f == NULL) return;
    for (p = 0; p < 32; ++p) pal[p] = s_pal[p];
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (y = 0; y < SCREEN_H; ++y) {
        /* Copper bands: static overrides pre-fade with the screen's own fade
         * (its base palette is delivered pre-faded); game overrides stay raw
         * because the whole game pixel fades below. */
        band_step(pal, bands, nb, &bi, y, s_static_active ? (int)s_fade : -1);
        for (x = 0; x < SCREEN_W; ++x) {
            int off = y * stride + (x >> 3);
            u8 bit = (u8)(0x80 >> (x & 7));
            int col = 0;
            u16 rgb;
            for (p = 0; p < np; ++p)
                if (pl[p][off] & bit) col |= 1 << p;
            rgb = pal[col];
            if (!s_static_active) rgb = fade_rgb(rgb, s_game_fade);  /* game fade */
            fputc(((rgb >> 8) & 0xF) * 17, f);
            fputc(((rgb >> 4) & 0xF) * 17, f);
            fputc((rgb & 0xF) * 17, f);
        }
    }
    fclose(f);
}

/* Zero every byte of the (interleaved) game back buffer. */
static void clear_game_planes(void)
{
    memset(s_planes[0], 0, (size_t)BPL_SIZE * BPLANES);
}

int render_blit_verify(void)
{
    static const u8 cols[4] = { 0, 1, 5, 15 };
    int fails = 0, p, i, y, k;

    render_init();     /* bind s_planes / s_bg_planes to the host buffers */

    /* render_clear(c) -> blt_fill: in the interleaved layout plane p's copy of
     * row y sits at p*ROWB + y*GROWB; every one of its bytes must be 0xFF
     * where the colour bit is set and 0x00 where it is clear. */
    for (i = 0; i < 4; ++i) {
        render_clear(cols[i]);
        for (p = 0; p < BPLANES; ++p) {
            u8 want = (u8)(((cols[i] >> p) & 1) ? 0xFF : 0x00);
            int bad = 0;
            for (y = 0; y < SCREEN_H && !bad; ++y)
                for (k = 0; k < ROWB; ++k)
                    if (s_planes[p][y * GROWB + k] != want) { bad = 1; break; }
            fails += bad;
        }
    }

    /* render_begin_frame -> blt_copy: the clean background block is copied
     * verbatim into the back buffer (one 1024-line blit == a straight memcpy
     * of the whole contiguous frame). */
    for (i = 0; i < BPL_SIZE * BPLANES; ++i) {
        s_bg_planes[0][i] = (u8)((i * 5 + 91) & 0xFF);       /* pattern  */
        s_planes[0][i] = 0xAA;                               /* scribble */
    }
    render_begin_frame();
    if (memcmp(s_planes[0], s_bg_planes[0], (size_t)BPL_SIZE * BPLANES) != 0)
        fails++;

    return fails;
}

int render_bob_verify(void)
{
    static u8 bank[2 + SPRITE_BYTES];
    const u8 *save_sprites = s_sprites;
    u8 save_count = s_sprite_count;
    int fails = 0, p, row;
    int px = 16, colb = px >> 3;        /* word-aligned position */

    render_init();

    /* A 1-sprite bank: solid colour index 5, top 8 rows opaque / bottom 8
     * clear.  Colour data is row-interleaved (row-major, plane-minor). */
    bank[0] = 1; bank[1] = 0;
    for (row = 0; row < 16; ++row) {
        for (p = 0; p < 4; ++p) {
            u16 w = (u16)(((5 >> p) & 1) ? 0xFFFF : 0x0000);
            bank[2 + (row * 4 + p) * 2]     = (u8)(w >> 8);
            bank[2 + (row * 4 + p) * 2 + 1] = (u8)(w & 0xFF);
        }
    }
    for (row = 0; row < 16; ++row) {
        u16 m = (u16)((row < 8) ? 0xFFFF : 0x0000);
        bank[2 + 128 + row * 2]     = (u8)(m >> 8);
        bank[2 + 128 + row * 2 + 1] = (u8)(m & 0xFF);
    }

    clear_game_planes();                                     /* background 0 */
    render_set_sprites(bank, 1);
    pl_bob(s_planes, px, 0, 0);

    /* Opaque rows read colour 5 at the sprite word; clear rows keep 0; the
     * neighbouring word is never touched. */
    for (row = 0; row < 16; ++row) {
        int off = row * GROWB + colb;
        int c = 0, cn = 0;
        for (p = 0; p < BPLANES; ++p) {
            if (s_planes[p][off]     & 0x80) c  |= 1 << p;
            if (s_planes[p][off + 2] & 0x80) cn |= 1 << p;
        }
        if (row < 8  && c != 5) fails++;
        if (row >= 8 && c != 0) fails++;
        if (cn != 0) fails++;
    }

    render_set_sprites(save_sprites, save_count);
    return fails;
}

int render_anim_verify(void)
{
    static u8 bank[2 + 3 * SPRITE_BYTES];
    const u8 *save = s_sprites;
    u8 savec = s_sprite_count;
    int fails = 0, f, p, k;

    /* Frame-selection helper: still -> STAND(0); moving -> WALK1/WALK2, and it
     * alternates as the phase advances. */
    if (bob_walk_frame(0, 100, 0) != 0) fails++;
    if (bob_walk_frame(1, 0, 0) == 0) fails++;
    if (bob_walk_frame(1, 0, 0) == bob_walk_frame(1, 4, 0)) fails++;

    render_init();

    /* 1 archetype, 3 frames; frame f is a solid, fully-masked colour (f+1). */
    bank[0] = 1; bank[1] = 3;
    for (f = 0; f < 3; ++f) {
        u8 *sp = bank + 2 + f * SPRITE_BYTES;
        for (p = 0; p < 4; ++p) {
            u16 w = (u16)((((f + 1) >> p) & 1) ? 0xFFFF : 0x0000);
            int row;
            for (row = 0; row < 16; ++row) {
                sp[(row * 4 + p) * 2]     = (u8)(w >> 8);
                sp[(row * 4 + p) * 2 + 1] = (u8)(w & 0xFF);
            }
        }
        for (k = 0; k < 32; ++k) sp[128 + k] = 0xFF;    /* full mask */
    }
    render_set_sprites(bank, 1);

    /* Drawing each frame index yields its distinct colour - index math reaches
     * the right sprite. */
    for (f = 0; f < 3; ++f) {
        int off = 2, c = 0;                             /* px=16 -> colb 2 */
        clear_game_planes();
        pl_bob(s_planes, 16, 0, (u8)f);
        for (p = 0; p < BPLANES; ++p)
            if (s_planes[p][off] & 0x80) c |= 1 << p;
        if (c != f + 1) fails++;
    }

    render_set_sprites(save, savec);
    return fails;
}

int render_facing_verify(void)
{
    static u8 bank[2 + 12 * SPRITE_BYTES];
    const u8 *save = s_sprites;
    u8 savec = s_sprite_count;
    int fails = 0, s, p, k, idx, c = 0;

    /* 8-way heading -> 4 facings (bank order S,N,E,W = 0,1,2,3). */
    if (bob_facing(DIR_S) != 0) fails++;
    if (bob_facing(DIR_N) != 1) fails++;
    if (bob_facing(DIR_E) != 2) fails++;
    if (bob_facing(DIR_W) != 3) fails++;
    if (bob_facing(DIR_NE) != 2 || bob_facing(DIR_SE) != 2) fails++;  /* diag -> E */
    if (bob_facing(DIR_NW) != 3 || bob_facing(DIR_SW) != 3) fails++;  /* diag -> W */

    render_init();

    /* 1 type x 4 dirs x 3 frames; sprite s is a solid, fully-masked colour. */
    bank[0] = 1; bank[1] = (u8)(SPRITE_DIRS * SPRITE_FRAMES);
    for (s = 0; s < SPRITE_DIRS * SPRITE_FRAMES; ++s) {
        u8 *sp = bank + 2 + s * SPRITE_BYTES;
        u8 col = (u8)((s % 15) + 1);
        int row;
        for (p = 0; p < 4; ++p) {
            u16 w = (u16)(((col >> p) & 1) ? 0xFFFF : 0x0000);
            for (row = 0; row < 16; ++row) {
                sp[(row * 4 + p) * 2]     = (u8)(w >> 8);
                sp[(row * 4 + p) * 2 + 1] = (u8)(w & 0xFF);
            }
        }
        for (k = 0; k < 32; ++k) sp[128 + k] = 0xFF;
    }
    render_set_sprites(bank, 1);

    /* The facing index formula must reach the right sprite: type 0, facing E,
     * frame 0 -> index 6 -> colour 7. */
    idx = (0 * SPRITE_DIRS + 2) * SPRITE_FRAMES + 0;
    clear_game_planes();
    pl_bob(s_planes, 16, 0, (u8)idx);
    for (p = 0; p < BPLANES; ++p)
        if (s_planes[p][2] & 0x80) c |= 1 << p;
    if (c != (idx % 15) + 1) fails++;

    render_set_sprites(save, savec);
    return fails;
}

int render_portrait_verify(void)
{
    static u8 bank[2 + PORTRAIT_W * PORTRAIT_H];
    const u8 *save = s_portraits;
    u8 savec = s_portrait_count;
    RookieState rk;
    int fails = 0, i, p, c0 = 0, c1 = 0;

    /* Expression selector maps state -> CALM/FOCUSED/TENSE/SCARED/PANIC. */
    memset(&rk, 0, sizeof(rk));
    rk.active_cmd = CMD_NONE;
    if (rookie_face(&rk) != 0) fails++;
    rk.active_cmd = CMD_PHOTO;
    if (rookie_face(&rk) != 1) fails++;
    rk.stress = 120;
    if (rookie_face(&rk) != 2) fails++;
    rk.stress = 180;
    if (rookie_face(&rk) != 3) fails++;
    rk.flags = RKF_PANIC;
    if (rookie_face(&rk) != 4) fails++;

    render_init();
    /* 1 portrait: colour 6 everywhere; pixel (0,0) transparent. */
    bank[0] = 1; bank[1] = 0;
    for (i = 0; i < PORTRAIT_W * PORTRAIT_H; ++i) bank[2 + i] = 6;
    bank[2] = 0;
    render_set_portraits(bank, 1);
    clear_game_planes();
    pl_portrait(8, 0, 0);          /* byte-aligned so bits read back cleanly */
    for (p = 0; p < BPLANES; ++p) {
        if (s_planes[p][1] & 0x80) c0 |= 1 << p;   /* x=8: portrait (0,0)    */
        if (s_planes[p][1] & 0x40) c1 |= 1 << p;   /* x=9: portrait (1,0)    */
    }
    if (c0 != 0) fails++;          /* transparent pixel kept the background  */
    if (c1 != 6) fails++;          /* opaque pixel drew colour 6             */

    render_set_portraits(save, savec);
    return fails;
}

int render_crt_verify(void)
{
    int fails = 0, x = 8, y = 0, w = 32, h = 16, row, col, p;
    int inside = 0, outside = 0;

    render_init();

    /* Scanlines: fill colour 1, then odd rows become 0, even rows stay 1. */
    for (row = 0; row < h; ++row)
        for (col = 0; col < w; ++col) pl_pset(s_planes, x + col, y + row, 1);
    render_crt_scanlines(x, y, w, h);
    for (row = 0; row < h; ++row) {
        int c = 0, off = (y + row) * GROWB + ((x + 4) >> 3);
        u8 bit = (u8)(0x80 >> ((x + 4) & 7));
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if ((row & 1) ? (c != 0) : (c != 1)) fails++;
    }

    /* Noise stays inside the region and paints something. */
    clear_game_planes();
    render_crt_noise(x, y, w, h, 20);
    for (row = 0; row < SCREEN_H; ++row)
        for (col = 0; col < SCREEN_W; ++col) {
            int c = 0, off = row * GROWB + (col >> 3);
            u8 bit = (u8)(0x80 >> (col & 7));
            for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
            if (!c) continue;
            if (col >= x && col < x + w && row >= y && row < y + h) inside++;
            else outside++;
        }
    if (inside == 0) fails++;       /* static actually drew */
    if (outside != 0) fails++;      /* and never spilled outside the feed */

    return fails;
}

int render_cone_verify(void)
{
    static MapCell cells[16 * 16];
    int fails = 0, x, y, p, tinted = 0, expected = 0;
    Actor *g;

    render_init();

    /* tint_tile: a checkerboard of the colour (row 0 mask 0xAA sets col 0). */
    clear_game_planes();
    tint_tile(32, 48, 12);
    {
        int c0 = 0, c1 = 0, off = 48 * GROWB + (32 >> 3);
        for (p = 0; p < BPLANES; ++p) {
            if (s_planes[p][off] & 0x80) c0 |= 1 << p;
            if (s_planes[p][off] & 0x40) c1 |= 1 << p;
        }
        if (c0 != 12) fails++;      /* col 0 tinted */
        if (c1 != 0) fails++;       /* col 1 left alone (checkerboard) */
    }

    /* Cone: 16x16 lit floor, a guard facing E in view; the tinted tiles must be
     * exactly the ones actor_can_see() covers. */
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = cells; g_game.map_w = 16; g_game.map_h = 16;
    for (y = 0; y < 16; ++y)
        for (x = 0; x < 16; ++x) {
            MapCell *c = &cells[y * 16 + x];
            c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
        }
    actors_init();
    g = actor_spawn(ACTOR_GUARD, 8, 8);
    g->dir = DIR_E; g->vision_range = 3; g->vision_arc = ARC_WIDE;
    actor_set_state(g, ST_PATROL);
    g_game.cam_tx = 2; g_game.cam_ty = 2;

    clear_game_planes();
    render_vision_cones();
    for (y = 0; y < VIEW_TILES_H; ++y)
        for (x = 0; x < VIEW_TILES_W; ++x) {
            int tx = g_game.cam_tx + x, ty = g_game.cam_ty + y;
            int px = VIEW_X + x * TILE_SIZE, py = VIEW_Y + y * TILE_SIZE;
            int off = py * GROWB + (px >> 3), c = 0;
            for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & 0x80) c |= 1 << p;
            if (c) tinted++;
            if (!(tx == 8 && ty == 8) && actor_can_see(g, tx, ty)) expected++;
        }
    if (expected == 0) fails++;         /* the scenario has a cone at all */
    if (tinted != expected) fails++;    /* and it paints exactly that footprint */

    return fails;
}

int render_radar_verify(void)
{
    static MapCell cells[20 * 16];
    int fails = 0, x, y, p, mw = 20, mh = 16, rw, rx, ry;

    render_init();
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = cells; g_game.map_w = mw; g_game.map_h = mh;
    for (y = 0; y < mh; ++y)
        for (x = 0; x < mw; ++x) {
            MapCell *c = &cells[y * mw + x];
            c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
        }
    actors_init();
    (void)actor_spawn(ACTOR_ROOKIE, 10, 8);

    clear_game_planes();
    render_radar_invalidate();
    render_radar();

    rw = mw;                                       /* map < clamp: 1 px / tile */
    rx = (VIEW_X + VIEW_W - RADAR_PLAQ_W) + ((RADAR_PLAQ_W - rw) >> 1);
    ry = VIEW_Y + 2 + 2;                           /* plaque_y + frame       */
    {
        int dx = rx + 10, dy = ry + 8, off = dy * GROWB + (dx >> 3), c = 0;
        u8 bit = (u8)(0x80 >> (dx & 7));
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if (c != 8) fails++;                       /* rookie blip at its tile */
    }
    {   /* bezel plate corner (from the cached plaque blit) */
        int dx = VIEW_X + VIEW_W - RADAR_PLAQ_W + 1, dy = VIEW_Y + 2;
        int off = dy * GROWB + (dx >> 3), c = 0;
        u8 bit = (u8)(0x80 >> (dx & 7));
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if (c != 3) fails++;
    }
    {   /* explored floor pixel inside the map window */
        int dx = rx + 5, dy = ry + 5, off = dy * GROWB + (dx >> 3), c = 0;
        u8 bit = (u8)(0x80 >> (dx & 7));
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if (c != 5) fails++;
    }
    return fails;
}

int render_ambience_verify(void)
{
    static MapCell cells[16 * 16];
    int fails = 0, x, y, p, c;

    render_init();
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = cells; g_game.map_w = 16; g_game.map_h = 16;
    for (y = 0; y < 16; ++y)
        for (x = 0; x < 16; ++x) {
            MapCell *cc = &cells[y * 16 + x];
            cc->tile = 4; cc->flags = 0; cc->room = 0; cc->fog = FOG_LIVE;
        }
    cells[5 * 16 + 5].flags = TF_EVIDENCE;         /* one evidence tile */
    g_game.cam_tx = 0; g_game.cam_ty = 0;

    clear_game_planes();
    render_map_ambience();                          /* first call: phase 0 -> 15 */

    {   /* the evidence tile gets a pulse-ring (top-left pixel = colour 15) */
        int px = VIEW_X + 5 * TILE_SIZE, py = VIEW_Y + 5 * TILE_SIZE;
        int off = py * GROWB + (px >> 3);
        u8 bit = (u8)(0x80 >> (px & 7));
        c = 0;
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if (c != 15) fails++;
    }
    {   /* a plain floor tile is left untouched */
        int px = VIEW_X + 2 * TILE_SIZE, py = VIEW_Y + 2 * TILE_SIZE;
        int off = py * GROWB + (px >> 3);
        u8 bit = (u8)(0x80 >> (px & 7));
        c = 0;
        for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
        if (c != 0) fails++;
    }
    return fails;
}

int render_tileblit_verify(void)
{
    static u8 tiles[2 + 128];
    const u8 *save_tiles = s_tiles;
    u8 save_count = s_tile_count;
    int fails = 0, i, p, row;
    int px = 32, py = 48, colb = px >> 3;       /* word-aligned */

    render_init();

    /* One tile with a distinct byte per plane/row so a stride bug can't hide. */
    tiles[0] = 1; tiles[1] = 0;
    for (i = 0; i < 128; ++i) tiles[2 + i] = (u8)(i * 7 + 3);
    render_set_tiles(tiles, 1);

    clear_game_planes();
    memset(s_bg_planes[0], 0, (size_t)BPL_SIZE * BPLANES);
    pl_tile_blit(px, py, 0);                     /* blitter path -> s_planes    */
    pl_tile(s_bg_planes, px, py, 0, 0);          /* CPU reference -> s_bg_planes */

    /* The blitter tile draw must match the CPU planar copy byte-for-byte. */
    for (p = 0; p < BPLANES; ++p)
        for (row = 0; row < 16; ++row) {
            int off = (py + row) * GROWB + colb;
            if (s_planes[p][off]     != s_bg_planes[p][off] ||
                s_planes[p][off + 1] != s_bg_planes[p][off + 1]) fails++;
        }

    render_set_tiles(save_tiles, save_count);
    return fails;
}

int render_static_verify(void)
{
    int fails = 0, k, hi = 0;

    render_init();
    render_static_screen(SCREEN_TITLE);
    if (!s_static_active) fails++;                 /* static mode engaged     */
    if (s_pal_count != 32) fails++;                /* 32-colour palette loaded */
    for (k = 0; k < BPL_SIZE; ++k)                 /* plane 4 exercised ->     */
        if (s_splanes[4][k]) { hi = 1; break; }    /* colours >= 16 are used   */
    if (!hi) fails++;
    render_begin_frame();                          /* returning to the game    */
    if (s_static_active) fails++;                  /* drops static mode        */

    return fails;
}

/* The hero-art (.bwimg) display path: a baked picture loads into the 5-plane
 * static buffer and its OWN palette drives the copper - exactly the Speedball-2
 * route.  Build a tiny synthetic blob with a colour found nowhere in the
 * procedural palette, show it, and prove the picture and its palette both made
 * it to the screen. */
int render_splash_verify(void)
{
    static u8 blob[76 + 5 * BPL_SIZE];
    int fails = 0, i, k, hi = 0;

    for (i = 0; i < (int)sizeof(blob); ++i) blob[i] = 0;
    blob[0] = 'B'; blob[1] = 'W'; blob[2] = 'I'; blob[3] = 'M';
    blob[4] = (u8)(SCREEN_W >> 8); blob[5] = (u8)SCREEN_W;      /* width  320 */
    blob[6] = (u8)(SCREEN_H >> 8); blob[7] = (u8)SCREEN_H;      /* height 256 */
    blob[8] = SPLANES; blob[9] = 32;                           /* planes, ncol */
    blob[12 + 31 * 2] = 0x00; blob[12 + 31 * 2 + 1] = 0xF0;    /* col31 = $0F0 */
    for (i = 0; i < SPLANES; ++i)                              /* top-left word */
        blob[76 + i * BPL_SIZE] = 0xFF;                        /* -> colour 31  */

    render_init();
    render_set_splash(blob);
    if (!render_has_splash()) fails++;             /* splash bound             */
    render_static_screen(SCREEN_SPLASH);
    if (!s_static_active) fails++;                 /* static mode engaged      */
    for (k = 0; k < BPL_SIZE; ++k)                 /* the 5th plane carries    */
        if (s_splanes[4][k]) { hi = 1; break; }    /* the picture's high bits  */
    if (!hi) fails++;
    if (spl_getpixel(0, 0) != 31) fails++;         /* pixel decodes to col 31  */
    for (k = 0; k < 40; ++k) render_static_screen(SCREEN_SPLASH);   /* fade up */
    if (s_pal[31] != 0x0F0) fails++;               /* the IMAGE palette loaded */
    render_begin_frame();                          /* returning to the game    */
    if (s_static_active) fails++;                  /* drops static mode        */
    render_set_splash(NULL);                       /* unbind: default is none  */
    if (render_has_splash()) fails++;

    /* The briefing composites its live text OVER a bound backdrop: the generic
     * image API binds/clears, the palette-locked backdrop still drives the
     * copper, and it shows through where no text is drawn. */
    g_game.hdr.title[0] = 'O'; g_game.hdr.title[1] = 'P'; g_game.hdr.title[2] = 0;
    g_game.hdr.objective_count = 0;
    render_set_static_image(SCREEN_BRIEF, blob);
    if (!render_has_static_image(SCREEN_BRIEF)) fails++;
    for (k = 0; k < 40; ++k) render_static_screen(SCREEN_BRIEF);   /* fade up  */
    if (s_pal[31] != 0x0F0) fails++;               /* backdrop palette drives   */
    if (spl_getpixel(0, 0) != 31) fails++;         /* backdrop shows behind text*/
    render_begin_frame();
    render_set_static_image(SCREEN_BRIEF, NULL);   /* back to procedural folder */
    if (render_has_static_image(SCREEN_BRIEF)) fails++;

    return fails;
}

int render_ending_verify(void)
{
    int fails = 0, i, k, hi = 0;

    /* Aggregate case verdict: all airtight -> AIRTIGHT; all dismissed ->
     * DISMISSED; half strong -> SOLID. */
    campaign_reset();
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        g_campaign.results[i] = RESULT_SUCCESS;
        g_campaign.verdicts[i] = VERDICT_AIRTIGHT;
    }
    if (case_final_verdict() != VERDICT_AIRTIGHT) fails++;
    for (i = 0; i < CAMPAIGN_COUNT; ++i) g_campaign.verdicts[i] = VERDICT_DISMISSED;
    if (case_final_verdict() != VERDICT_DISMISSED) fails++;
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        g_campaign.verdicts[i] = (u8)(i < 6 ? VERDICT_SOLID : VERDICT_WEAK);
    if (case_final_verdict() != VERDICT_SOLID) fails++;

    /* The epilogue composes on 5 bitplanes and engages/releases cleanly. */
    render_init();
    render_static_screen(SCREEN_ENDING);
    if (!s_static_active) fails++;
    for (k = 0; k < BPL_SIZE; ++k)
        if (s_splanes[4][k]) { hi = 1; break; }
    if (!hi) fails++;
    render_begin_frame();
    if (s_static_active) fails++;

    return fails;
}

/* The endgame branch (GS_FINALCHOICE): every road composes, and the trust
 * band flips the coda selector at exactly ENDING_TRUST_HIGH. */
int render_finalchoice_verify(void)
{
    int fails = 0, sel, p, k, any;

    render_init();
    campaign_reset();
    for (sel = 0; sel < FINAL_CHOICE_COUNT; ++sel) {
        render_begin_frame();
        render_final_choice((u8)sel);          /* draws into s_planes */
        any = 0;
        for (p = 0; p < BPLANES && !any; ++p)
            for (k = 0; k < BPL_SIZE; ++k)
                if (s_planes[p][k]) { any = 1; break; }
        if (!any) fails++;                      /* the road drew nothing */
        /* the previewed ending title must match the committed one */
        endings_set_choice((u8)sel);
        if (endings_title_of((u8)sel) != endings_title()) fails++;
    }

    /* Trust band: high at/above the threshold, cold below it. */
    g_campaign.rookie.trust = ENDING_TRUST_HIGH;
    if (!endings_high_trust()) fails++;
    g_campaign.rookie.trust = (u8)(ENDING_TRUST_HIGH - 1);
    if (endings_high_trust()) fails++;

    /* Ending C's coda is trust-independent; A and B are not. */
    endings_set_choice(FC_DEAL);
    g_campaign.rookie.trust = 255;
    { const char *warm = endings_coda();
      g_campaign.rookie.trust = 0;
      if (endings_coda() != warm) fails++; }     /* C: same either way   */
    endings_set_choice(FC_VERDICT);
    g_campaign.rookie.trust = 255;
    { const char *warm = endings_coda();
      g_campaign.rookie.trust = 0;
      if (endings_coda() == warm) fails++; }      /* A: differs by trust  */

    return fails;
}

/* The dossier composes for a range of flag states, and its reachable-roads
 * readout agrees with endings_road_open at each. */
int render_dossier_verify(void)
{
    int fails = 0, p, k, any;
    u8 masks[3];
    int mi;
    masks[0] = 0;
    masks[1] = CF_REEL_SECURED;
    masks[2] = (u8)(CF_REEL_SECURED | CF_PRESS_CONTACT | CF_TRACE_LEFT);
    render_init();
    campaign_reset();
    for (mi = 0; mi < 3; ++mi) {
        g_campaign.cflags = masks[mi];
        render_begin_frame();
        render_dossier();                          /* draws into s_planes */
        any = 0;
        for (p = 0; p < BPLANES && !any; ++p)
            for (k = 0; k < BPL_SIZE; ++k)
                if (s_planes[p][k]) { any = 1; break; }
        if (!any) fails++;
        /* the dossier's road logic must track the finale's exactly */
        if (!endings_road_open(FC_VERDICT)) fails++;    /* always a road */
        if (endings_road_open(FC_FIRE) !=
            ((masks[mi] & CF_REEL_SECURED) && (masks[mi] & CF_PRESS_CONTACT)))
            fails++;
        if (endings_road_open(FC_DEAL) != ((masks[mi] & CF_REEL_SECURED) != 0))
            fails++;
    }
    return fails;
}

int render_defeat_verify(void)
{
    int fails = 0, k, hi = 0;

    memset(&g_game, 0, sizeof(g_game));
    g_game.fail_reason = FAIL_AGENT_DOWN;
    render_init();
    render_static_screen(SCREEN_DEFEAT);
    if (!s_static_active) fails++;
    for (k = 0; k < BPL_SIZE; ++k)                 /* colours >= 16 used (plane 4) */
        if (s_splanes[4][k]) { hi = 1; break; }
    if (!hi) fails++;
    render_begin_frame();
    if (s_static_active) fails++;

    return fails;
}

int render_controls_verify(void)
{
    int fails = 0, k, hi = 0;

    render_init();
    render_static_screen(SCREEN_CONTROLS);
    if (!s_static_active) fails++;                 /* static mode engaged     */
    if (s_pal_count != 32) fails++;                /* 32-colour palette loaded */
    for (k = 0; k < BPL_SIZE; ++k)                 /* colours >= 16 used (plane 4) */
        if (s_splanes[4][k]) { hi = 1; break; }
    if (!hi) fails++;
    render_begin_frame();
    if (s_static_active) fails++;                  /* toggles back cleanly     */

    return fails;
}

int render_intro_verify(void)
{
    int fails = 0, i;

    render_init();
    render_static_screen(SCREEN_TITLE);            /* frame 1: barely faded in */
    if (s_pal[31] == s_pal32[31]) fails++;         /* white not yet full       */
    for (i = 0; i < 24; ++i) render_static_screen(SCREEN_TITLE);
    if (s_pal[31] != s_pal32[31]) fails++;         /* fade reaches full         */
    if (!s_static_active) fails++;
    render_begin_frame();
    if (s_static_active) fails++;                  /* leaving drops static mode */

    return fails;
}

int render_transition_verify(void)
{
    int fails = 0, col = 15;
    u16 rgb0, rgb16;

    /* Fade maths: 0 -> black, 16 -> unchanged, 8 -> half. */
    if (fade_rgb(0x0FFF, 0)  != 0x0000) fails++;
    if (fade_rgb(0x0FFF, 16) != 0x0FFF) fails++;
    if (fade_rgb(0x0FFF, 8)  != 0x0777) fails++;

    render_init();                 /* game (4-plane) palette */
    s_static_active = 0;           /* game path: the game fade applies */

    render_set_game_fade(0);
    rgb0 = fade_rgb(s_pal[col], s_game_fade);
    render_set_game_fade(200);     /* clamps to 16 */
    rgb16 = fade_rgb(s_pal[col], s_game_fade);
    if (rgb0 != 0x0000) fails++;                 /* black at fade 0     */
    if (rgb16 != s_pal[col]) fails++;            /* full (clamped) fade */

    render_set_game_fade(16);
    return fails;
}

/* Read one 4-plane pixel's colour index at (px,py) from the draw buffer. */
static int probe_px(int px, int py)
{
    int off = py * GROWB + (px >> 3), p, c = 0;
    u8 bit = (u8)(0x80 >> (px & 7));
    for (p = 0; p < BPLANES; ++p) if (s_planes[p][off] & bit) c |= 1 << p;
    return c;
}

int render_bands_verify(void)
{
    CopperBand b[2];
    u16 pal[32];
    int fails = 0, bi, y;

    render_init();
    memset(&g_game, 0, sizeof(g_game));

    /* band_step applies each override on its row and leaves others alone. */
    b[0].y = 0;  b[0].index = 2; b[0].rgb = 0xC11;
    b[1].y = 8;  b[1].index = 2; b[1].rgb = 0x222;
    render_set_copper_bands(b, 2);
    if (s_gband_count != 2) fails++;
    for (y = 0; y < 32; ++y) pal[y] = 0;
    pal[2] = 0xABC;
    bi = 0;
    for (y = 0; y < 16; ++y) {
        band_step(pal, s_gbands, s_gband_count, &bi, y, -1);
        if (y < 8  && pal[2] != 0xC11) fails++;    /* pulse red rows 0..7  */
        if (y >= 8 && pal[2] != 0x222) fails++;    /* snapped back at row 8 */
    }

    /* Game bands are re-armed per frame: begin_frame clears them... */
    render_begin_frame();
    if (s_gband_count != 0) fails++;
    /* ...and a hot building re-arms the alarm pulse from the status bar. */
    g_game.alarm = 200;
    render_status_bar();
    if (s_gband_count != 2 || s_gbands[0].index != 2) fails++;
    g_game.alarm = 0;
    render_begin_frame();
    if (s_gband_count != 0) fails++;

    /* The title composes its gradient sky: a full band table on index 1,
     * reaching the sodium glow (strong red) at the horizon. */
    render_static_screen(SCREEN_TITLE);
    if (s_sband_count < 10) fails++;
    if (s_sbands[0].index != 1) fails++;
    {
        int hot = 0, i;
        for (i = 0; i < s_sband_count; ++i)
            if (s_sbands[i].y >= 130 && ((s_sbands[i].rgb >> 8) & 0xF) >= 6) hot = 1;
        if (!hot) fails++;
    }
    render_begin_frame();               /* leaving drops static mode */

    return fails;
}

int render_teletype_verify(void)
{
    int fails = 0, f, k, lit;

    render_init();
    render_static_screen(SCREEN_INTRO);
    for (f = 0; f < 59; ++f) render_static_screen(SCREEN_INTRO);

    /* After ~60 frames the first line is typing (its row band has ink; the
     * header lines type in colour 15, so probe plane 0). */
    lit = 0;
    for (k = 44 * ROWB; k < 53 * ROWB; ++k)
        if (s_splanes[0][k]) { lit = 1; break; }
    if (!lit) fails++;
    /* ...but the stamp has not landed yet (its band is still dark). */
    lit = 0;
    for (k = 197 * ROWB; k < 219 * ROWB; ++k)
        if (s_splanes[0][k] | s_splanes[1][k]) { lit = 1; break; }
    if (lit) fails++;

    /* Type everything out (+ the slam delay): the stamp must be there. */
    for (f = 0; f < 460; ++f) render_static_screen(SCREEN_INTRO);
    lit = 0;
    for (k = 197 * ROWB; k < 219 * ROWB; ++k)
        if (s_splanes[0][k] | s_splanes[1][k]) { lit = 1; break; }
    if (!lit) fails++;

    render_begin_frame();
    return fails;
}

int render_marker_verify(void)
{
    static MapCell cells[16 * 16];
    int fails = 0, x, y, px, py;
    Actor *r;

    render_init();
    memset(&g_game, 0, sizeof(g_game));
    g_game.map = cells; g_game.map_w = 16; g_game.map_h = 16;
    for (y = 0; y < 16; ++y)
        for (x = 0; x < 16; ++x) {
            MapCell *c = &cells[y * 16 + x];
            c->tile = 4; c->flags = 0; c->room = 0; c->fog = FOG_LIVE;
        }
    actors_init();
    r = actor_spawn(ACTOR_ROOKIE, 5, 5);
    r->target_tx = 8; r->target_ty = 6;
    g_game.rookie.active_cmd = CMD_MOVE;
    g_game.cam_tx = 0; g_game.cam_ty = 0;

    /* First call: phase 1 -> corner inset o=1; probe the top-left corner. */
    clear_game_planes();
    render_order_marker();
    px = VIEW_X + 8 * TILE_SIZE; py = VIEW_Y + 6 * TILE_SIZE;
    if (probe_px(px + 1, py + 1) != 15) fails++;   /* white MOVE crosshair */
    if (probe_px(px + 8, py + 8) != 15) fails++;   /* centre dot           */

    /* Self-targeted verbs stay unmarked. */
    g_game.rookie.active_cmd = CMD_WAIT;
    clear_game_planes();
    render_order_marker();
    if (probe_px(px + 8, py + 8) != 0) fails++;

    /* A reached target stops flashing. */
    g_game.rookie.active_cmd = CMD_MOVE;
    r->tx = 8; r->ty = 6;
    clear_game_planes();
    render_order_marker();
    if (probe_px(px + 8, py + 8) != 0) fails++;

    return fails;
}

int render_text_verify(void)
{
    /* The byte-wise fast text path must be pixel-identical to the per-pixel
     * reference at every horizontal shift, over a non-trivial background. */
    const char *msg = "AWyj#?";
    int fails = 0, sh, i;

    render_init();
    for (sh = 0; sh < 8; ++sh) {
        clear_game_planes();
        memset(s_bg_planes[0], 0, (size_t)BPL_SIZE * BPLANES);
        pl_rect(s_planes,    40, 6, 96, 24, 9);       /* background to bleed */
        pl_rect(s_bg_planes, 40, 6, 96, 24, 9);       /* through glyph gaps  */

        pl_text(s_planes, 48 + sh, 10, msg, 13);      /* fast path           */
        for (i = 0; msg[i]; ++i)                      /* per-pixel oracle    */
            pl_glyph_slow(s_bg_planes, 48 + sh + i * 8, 10,
                          font8x8[(unsigned char)msg[i] - FONT_FIRST], 13);

        if (memcmp(s_planes[0], s_bg_planes[0],
                   (size_t)BPL_SIZE * BPLANES) != 0) fails++;
    }

    /* Edge clipping still exact: a glyph half off the right edge. */
    clear_game_planes();
    memset(s_bg_planes[0], 0, (size_t)BPL_SIZE * BPLANES);
    pl_text(s_planes, SCREEN_W - 4, 100, "M", 15);
    pl_glyph_slow(s_bg_planes, SCREEN_W - 4, 100,
                  font8x8['M' - FONT_FIRST], 15);
    if (memcmp(s_planes[0], s_bg_planes[0],
               (size_t)BPL_SIZE * BPLANES) != 0) fails++;

    return fails;
}

int render_objectives_verify(void)
{
    int fails = 0, y0 = ZM4_Y + 10;

    render_init();
    memset(&g_game, 0, sizeof(g_game));
    /* Four objectives, one hidden: the tracker shows 0,2,3 in rows 0,1,2. */
    g_game.hdr.objective_count = 4;
    g_game.objectives[0].type = OBJ_PLANT_BUG;
    g_game.objectives[0].flags = OF_REQUIRED;   g_game.objectives[0].state = 1; /* done   */
    g_game.objectives[1].type = OBJ_PHOTO;
    g_game.objectives[1].flags = OF_REQUIRED | OF_HIDDEN; g_game.objectives[1].state = 0;
    g_game.objectives[2].type = OBJ_EXTRACT;
    g_game.objectives[2].flags = OF_REQUIRED;   g_game.objectives[2].state = 2; /* failed */
    g_game.objectives[3].type = OBJ_COLLECT;
    g_game.objectives[3].flags = OF_OPTIONAL;   g_game.objectives[3].state = 0; /* pending*/

    clear_game_planes();
    render_panel_objectives();

    if (probe_px(ZM4_X + 6, y0)         != 8)  fails++;  /* row0 done box green   */
    if (probe_px(ZM4_X + 9, y0 + 3)     != 15) fails++;  /* row0 tick highlight   */
    if (probe_px(ZM4_X + 6, y0 + 8)     != 12) fails++;  /* row1 = failed (hidden */
                                                         /* obj was skipped)      */
    if (probe_px(ZM4_X + 6, y0 + 16)    != 3)  fails++;  /* row2 pending box       */
    if (probe_px(ZM4_X + 6, y0 + 24)    != 0)  fails++;  /* no 4th row drawn       */

    return fails;
}
#endif /* TARGET_HOST */

/* ========================================================================= *
 * AMIGA TARGET: chip bitplanes + copper display, double-buffered, OS takeover
 * ========================================================================= */
#ifdef TARGET_AMIGA
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/interrupts.h>
#include <graphics/gfxbase.h>
#include <graphics/view.h>
#include <hardware/custom.h>
#include <hardware/intbits.h>
#include <proto/exec.h>
#include <proto/graphics.h>

/* $DFF000 register block (vbcc has no SAS/C 'far' keyword). */
#define custom (*(volatile struct Custom *)0xDFF000)

struct GfxBase *GfxBase;
static struct View *s_oldview;
static UBYTE *s_chipmem;               /* front|back|bg, each FRAME_SIZE */
static UBYTE *s_front, *s_back, *s_bgbuf;
/* TWO game copper lists, ping-ponged every frame: the CPU only ever patches
 * the INACTIVE one (pointers, faded colours, bands) and then switches with a
 * single cop1lc write.  Rewriting the live list - what this code used to do -
 * races the copper's own fetch whenever rendering runs into the vertical
 * blank, and a torn bpl-pointer or colour word shows a garbage frame: that
 * was the flicker.  The copper never reads a list the CPU is writing now. */
static UWORD *s_cop[2];
static int    s_cop_on;                /* which list the copper is showing   */
static UWORD  s_olddma;                /* DMACON enables at takeover (restored) */
static int    s_cop_bpl, s_cop_col, s_cop_band;
static UBYTE *s_static_chip;           /* 5-plane 32-colour static buffer     */
static UWORD *s_static_cop;            /* its wider copper list (lazy-alloc'd) */
static int    s_scop_col, s_scop_band; /* colour / band offsets in the static cop */

#define COP_WORDS 160
#define STATIC_COP_WORDS 256

/* --- real-time clock: a VERTB interrupt server ---------------------------- *
 * Counts every vertical blank, whether or not the game loop kept up.  A heavy
 * frame on a 7 MHz 68000 takes 2-3 vblanks; before this counter existed the
 * game clock was tied to LOOP iterations, so rendering cost silently slowed
 * the whole game down (the "everything is in slow motion" lag).  main.c now
 * runs one logic tick per two REAL vblanks, however long a frame took. */
static volatile ULONG s_vbl_ticks;
static struct Interrupt s_vbl_is;
static u8 s_vbl_installed;

static LONG vbl_server(void)
{
    s_vbl_ticks++;
    return 0;                          /* moveq #0 sets Z: continue the chain */
}

u32 render_vblanks(void)
{
    return (u32)s_vbl_ticks;
}

/* --- the hardware-sprite mouse pointer ------------------------------------ *
 * Sprite 0 carries a showy noir pointer (Defender-of-the-Crown school): a
 * cold-white arrow with a dark rim and a red streak, swapping to a tape-reel
 * badge while the floppy grinds (render_loading_card sets busy; the first
 * live frame's render_pointer_update clears it).  Costs no CPU or blitter -
 * position updates are two chip words; both copper lists feed SPR0PT every
 * frame and park sprites 1-7 on a null sprite.  Sprite colours (17-19) are
 * set by the game list; on the 32-colour static screens those registers
 * belong to the art's palette, so the pointer simply wears the noir greys/
 * reds there - same pointer, different dress. */
static UWORD *s_sprptr;                /* sprite 0: 2 ctl + 16*2 data + 2 end */
static UWORD *s_sprnull;               /* the parked sprite for channels 1-7 */
static u8     s_ptr_busy;              /* 1 = the loading reel is showing    */
#define SPR_WORDS (2 + 16 * 2 + 2)

/* 16x16, 2 planes: '.'=transparent  1=dark rim  2=cold white  3=red. */
static const char *const k_ptr_arrow[16] = {
    "1...............",
    "11..............",
    "121.............",
    "1221............",
    "12221...........",
    "122321..........",
    "1223321.........",
    "12233221........",
    "122222221.......",
    "1222211111......",
    "121221..........",
    "11.1221.........",
    "1..1221.........",
    "....1221........",
    ".....121........",
    "......1.........",
};
static const char *const k_ptr_reel[16] = {
    "................",
    ".....111111.....",
    "...1122222211...",
    "..122211112221..",
    "..12213333122...",
    ".12221333312221.",
    ".12221133112221.",
    ".12222111122221.",
    ".12222111122221.",
    ".12221133112221.",
    ".12221333312221.",
    "..122133331221..",
    "..122211112221..",
    "...1122222211...",
    ".....111111.....",
    "................",
};

/* Pack one 16-row image into the sprite's data words (planes A/B per line). */
static void spr_set_image(const char *const *art)
{
    int r, cbit;
    if (s_sprptr == NULL) return;
    for (r = 0; r < 16; ++r) {
        UWORD a = 0, b = 0;
        for (cbit = 0; cbit < 16; ++cbit) {
            char ch = art[r][cbit];
            if (ch == '1' || ch == '3') a |= (UWORD)(0x8000 >> cbit);
            if (ch == '2' || ch == '3') b |= (UWORD)(0x8000 >> cbit);
        }
        s_sprptr[2 + r * 2]     = a;
        s_sprptr[2 + r * 2 + 1] = b;
    }
    s_sprptr[2 + 32] = 0;              /* end-of-sprite */
    s_sprptr[2 + 33] = 0;
}

void render_pointer_busy(u8 on)
{
    if (on == s_ptr_busy) return;
    s_ptr_busy = on;
    spr_set_image(on ? k_ptr_reel : k_ptr_arrow);
}

/* Reposition sprite 0.  DIW $2C81: vstart = $2C + y; horizontal is 9 bits of
 * half-colour-clock (lowres pixel) units with the display's left edge at $81,
 * so h = $81 + x (max $81+319 = 448, inside the 9-bit range). */
void render_pointer_update(int x, int y)
{
    UWORD vs, ve, h9;
    if (s_sprptr == NULL) return;
    if (s_ptr_busy) render_pointer_busy(0);   /* a live frame ends "loading" */
    if (x < 0) x = 0;
    if (x > 319) x = 319;
    if (y < 0) y = 0;
    if (y > 255) y = 255;
    vs = (UWORD)(0x2C + y);
    ve = (UWORD)(vs + 16);
    h9 = (UWORD)(0x81 + x);
    s_sprptr[0] = (UWORD)(((vs & 0xFF) << 8) | ((h9 >> 1) & 0xFF));
    s_sprptr[1] = (UWORD)(((ve & 0xFF) << 8) |
                          (((vs >> 8) & 1) << 2) |
                          (((ve >> 8) & 1) << 1) | (h9 & 1));
}

/* Feed all eight sprite pointers into a copper list (sprite 0 live, 1-7
 * parked); called by both list builders. */
static UWORD *cop_write_sprptrs(UWORD *c)
{
    int i;
    ULONG live = (ULONG)(s_sprptr != NULL ? (void *)s_sprptr
                                          : (void *)s_sprnull);
    ULONG park = (ULONG)s_sprnull;
    for (i = 0; i < 8; ++i) {
        ULONG a = (i == 0) ? live : park;
        *c++ = (UWORD)(0x120 + i * 4); *c++ = (UWORD)(a >> 16);
        *c++ = (UWORD)(0x122 + i * 4); *c++ = (UWORD)(a & 0xFFFF);
    }
    return c;
}

/* Write one band section: 'n' live WAIT/MOVE pairs (WAIT for the band's
 * scanline early in the horizontal blank, then re-colour its register),
 * remaining slots filled with the wait-forever pattern so they are inert.
 * The vertical position is display row + 0x2C (DIWSTRT top); bands are
 * documented to stay in rows 0..199, safely below the VP=255 wrap. */
static void cop_write_bands(UWORD *c, int slots, const CopperBand *bands,
                            u8 n, u8 fade)
{
    int i;
    for (i = 0; i < slots; ++i) {
        if (i < n) {
            *c++ = (UWORD)(((bands[i].y + 0x2C) << 8) | 0x07);
            *c++ = 0xFFFE;
            *c++ = (UWORD)(0x180 + bands[i].index * 2);
            *c++ = fade_rgb(bands[i].rgb, fade);
        } else {
            *c++ = 0xFFFF; *c++ = 0xFFFE;      /* wait forever: inert slot */
            *c++ = 0xFFFF; *c++ = 0xFFFE;
        }
    }
}

/* Hardware blitter: the rectangular word copy / fill that back render_begin_
 * frame and render_clear.  Channel D is the destination; a copy pulls channel
 * A from memory (minterm D=A), a fill feeds A from the BLTADAT data register
 * (USED only) so every word becomes 'value'.  Each op WaitBlits BEFORE
 * programming the registers (for the previous blit) and returns with the blit
 * still running - blit_sync() is the barrier the CPU takes before touching
 * plane memory, so blitter and 68000 overlap instead of the CPU busy-waiting
 * out every blit.  BLTSIZE packs height in bits 15..6 (0 encodes the hardware
 * maximum of 1024 lines - the whole-frame restore uses exactly that) and
 * width-in-words in bits 5..0. */
static u8 s_blit_pending;

static void blit_sync(void)
{
    if (s_blit_pending) {
        WaitBlit();
        s_blit_pending = 0;
    }
}

static void blt_copy(u8 *dst, const u8 *src, int words, int lines,
                     int dmod, int smod)
{
    WaitBlit();
    custom.bltcon0 = 0x09F0;            /* USEA|USED, minterm D = A         */
    custom.bltcon1 = 0x0000;
    custom.bltafwm = 0xFFFF;
    custom.bltalwm = 0xFFFF;
    custom.bltamod = (WORD)smod;
    custom.bltdmod = (WORD)dmod;
    custom.bltapt  = (APTR)src;
    custom.bltdpt  = (APTR)dst;
    custom.bltsize = (UWORD)(((UWORD)lines << 6) | ((UWORD)words & 0x3F));
    s_blit_pending = 1;
}

static void blt_fill(u8 *dst, u16 value, int words, int lines, int dmod)
{
    WaitBlit();
    custom.bltcon0 = 0x01F0;           /* USED only, minterm D = A (BLTADAT) */
    custom.bltcon1 = 0x0000;
    custom.bltadat = value;
    custom.bltafwm = 0xFFFF;
    custom.bltalwm = 0xFFFF;
    custom.bltdmod = (WORD)dmod;
    custom.bltdpt  = (APTR)dst;
    custom.bltsize = (UWORD)(((UWORD)lines << 6) | ((UWORD)words & 0x3F));
    s_blit_pending = 1;
}

static void cop_set_bpl(UWORD *cl, UBYTE *base)
{
    int i;
    UWORD *c = cl + s_cop_bpl;
    for (i = 0; i < BPLANES; ++i) {
        ULONG a = (ULONG)(base + i * ROWB);     /* interleaved plane bases */
        c[i * 4 + 1] = (UWORD)(a >> 16);
        c[i * 4 + 3] = (UWORD)(a & 0xFFFF);
    }
}

static void cop_build(UWORD *cl)
{
    UWORD *c = cl;
    int i;
#define MV(reg, val) do { *c++ = (UWORD)(reg); *c++ = (UWORD)(val); } while (0)
    MV(0x8E, 0x2C81);   /* DIWSTRT */
    MV(0x90, 0x2CC1);   /* DIWSTOP */
    MV(0x92, 0x0038);   /* DDFSTRT */
    MV(0x94, 0x00D0);   /* DDFSTOP */
    MV(0x100, 0x4200);  /* BPLCON0: 4 planes, colour */
    MV(0x102, 0x0000);  /* BPLCON1 */
    MV(0x108, GROWB - ROWB);  /* BPL1MOD: interleaved rows */
    MV(0x10A, GROWB - ROWB);  /* BPL2MOD */
    s_cop_bpl = (int)(c - cl);
    for (i = 0; i < BPLANES; ++i) { MV(0xE0 + i * 4, 0); MV(0xE2 + i * 4, 0); }
    s_cop_col = (int)(c - cl);
    for (i = 0; i < 16; ++i) MV(0x180 + i * 2, s_pal[i]);
    /* Pointer-sprite dress (COLOR17-19 belong to the sprite 0/1 pair) and
     * the eight SPRxPT feeds - both lists re-point them every frame. */
    MV(0x1A2, 0x0112);                  /* dark rim   */
    MV(0x1A4, 0x0EEF);                  /* cold white */
    MV(0x1A6, 0x0C22);                  /* red streak */
    c = cop_write_sprptrs(c);
    s_cop_band = (int)(c - cl);         /* scanline band slots (see end_frame) */
    cop_write_bands(c, GAME_BANDS_MAX, NULL, 0, 16);
    c += GAME_BANDS_MAX * 4;
    *c++ = 0xFFFF; *c++ = 0xFFFE;       /* end of copper list */
#undef MV
    cop_set_bpl(cl, s_front);
}

void render_set_palette(const u16 *pal, u8 count)
{
    u8 i;
    if (count > 32) count = 32;
    for (i = 0; i < count; ++i) s_pal[i] = pal[i];
    s_pal_count = count;
    /* Seed both lists; per-frame delivery happens on the inactive one. */
    if (s_cop[0] != NULL && s_cop[1] != NULL)
        for (i = 0; i < 16 && i < count; ++i) {
            s_cop[0][s_cop_col + i * 2 + 1] = pal[i];
            s_cop[1][s_cop_col + i * 2 + 1] = pal[i];
        }
}

/* Build the 5-bitplane / 32-colour copper list for the static screen.  It reads
 * the noir palette directly (s_pal32) so it never disturbs the game copper's
 * 16-colour list; the game palette survives across a title/briefing screen. */
static void static_cop_build(void)
{
    UWORD *c = s_static_cop;
    int i;
#define MV(reg, val) do { *c++ = (UWORD)(reg); *c++ = (UWORD)(val); } while (0)
    MV(0x8E, 0x2C81);   /* DIWSTRT */
    MV(0x90, 0x2CC1);   /* DIWSTOP */
    MV(0x92, 0x0038);   /* DDFSTRT */
    MV(0x94, 0x00D0);   /* DDFSTOP */
    MV(0x100, (UWORD)((SPLANES << 12) | 0x0200)); /* BPLCON0: 5 planes, colour */
    MV(0x102, 0x0000);  /* BPLCON1 */
    MV(0x108, 0x0000);  /* BPL1MOD */
    MV(0x10A, 0x0000);  /* BPL2MOD */
    for (i = 0; i < SPLANES; ++i) {
        ULONG a = (ULONG)(s_static_chip + i * BPL_SIZE);
        MV(0xE0 + i * 4, (UWORD)(a >> 16));
        MV(0xE2 + i * 4, (UWORD)(a & 0xFFFF));
    }
    s_scop_col = (int)(c - s_static_cop);
    for (i = 0; i < 32; ++i) MV(0x180 + i * 2, s_pal32[i]);
    c = cop_write_sprptrs(c);           /* pointer stays live on static pages */
    s_scop_band = (int)(c - s_static_cop);  /* gradient bands (static_band_load) */
    cop_write_bands(c, STATIC_BANDS_MAX, NULL, 0, 16);
    c += STATIC_BANDS_MAX * 4;
    *c++ = 0xFFFF; *c++ = 0xFFFE;       /* end of copper list */
#undef MV
}

/* Amiga: the faded palette is written straight into the static copper's colour
 * registers (the game copper is untouched). */
static void static_pal_load(const u16 *pal)
{
    int i;
    if (s_static_cop == NULL) return;
    for (i = 0; i < 32; ++i)
        s_static_cop[s_scop_col + i * 2 + 1] = (UWORD)pal[i];
}

/* Amiga: rewrite the static copper's band slots at the current fade level, so
 * the gradient sky fades in with the rest of the screen. */
static void static_band_load(u8 level)
{
    if (s_static_cop == NULL) return;
    cop_write_bands(s_static_cop + s_scop_band, STATIC_BANDS_MAX,
                    s_sbands, s_sband_count, level);
}

void render_static_screen(StaticScreen which)
{
    int p;
    if (s_static_chip == NULL) {        /* first use: grab chip RAM + copper */
        s_static_chip = (UBYTE *)AllocMem((ULONG)BPL_SIZE * SPLANES,
                                          MEMF_CHIP | MEMF_CLEAR);
        s_static_cop  = (UWORD *)AllocMem(STATIC_COP_WORDS * 2,
                                          MEMF_CHIP | MEMF_CLEAR);
    }
    if (s_static_chip == NULL || s_static_cop == NULL) return;
    for (p = 0; p < SPLANES; ++p) s_splanes[p] = s_static_chip + p * BPL_SIZE;
    if (!s_static_active || s_static_shown != which) {
        /* Black the palette out BEFORE the repaint: the screen is single-
         * buffered and a full compose is honest seconds of 7 MHz CPU, so
         * the viewer used to watch the old picture get wiped and the new
         * one paint in.  Behind a black palette it reads as a deliberate
         * cut; the fade-in below then brings the finished screen up. */
        s_fade = 0;
        static_fade_apply(0);
        static_compose(which);          /* portable 32-colour paint */
        static_cop_build();
        static_fade_apply(0);           /* the rebuild wrote full colours */
        s_sframe = 0; s_spark_prev = -1;
        s_static_shown = which;
        s_static_active = 1;
    }
    WaitTOF();                          /* pace at 50 Hz FIRST, so the      */
    /* Re-point the copper at OUR static list EVERY frame.  While the OS is
     * still multitasking behind us, its VBlank server reloads GfxBase->copinit
     * each frame; if we only set cop1lc once (on screen change) the OS steals
     * the display back and the screen flickers between the two copper lists -
     * exactly the "everything flickers" seen on the title/intro.  The game
     * screens already reassert theirs in render_end_frame; the static screens
     * must do the same. */
    custom.cop1lc = (ULONG)s_static_cop;
    static_animate(which);              /* animation draws at the top of the */
}                                       /* frame, ahead of the beam          */

static void static_leave(void)
{
    /* Just drop the flag: the static list stays on screen while the first
     * game frame draws off-screen, and render_end_frame's cop1lc write - a
     * freshly-patched game list with correct pointers and faded colours -
     * makes the switch.  Switching here showed one stale, unfaded frame. */
    s_static_active = 0;
}

void render_init(void)
{
    int p;
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 0);
    if (GfxBase != NULL) {
        s_oldview = GfxBase->ActiView;
        LoadView(0L);
        WaitTOF(); WaitTOF();           /* let the OS copper finish */
    }
    s_chipmem = (UBYTE *)AllocMem((ULONG)FRAME_SIZE * 3, MEMF_CHIP | MEMF_CLEAR);
    s_cop[0]  = (UWORD *)AllocMem(COP_WORDS * 2, MEMF_CHIP | MEMF_CLEAR);
    s_cop[1]  = (UWORD *)AllocMem(COP_WORDS * 2, MEMF_CHIP | MEMF_CLEAR);
    if (s_chipmem == NULL || s_cop[0] == NULL || s_cop[1] == NULL) {
        /* Chip RAM too fragmented to display: leave the OS view alone rather
         * than poke registers with NULL buffers (a guaranteed Guru). */
        if (s_chipmem) { FreeMem(s_chipmem, (ULONG)FRAME_SIZE * 3); s_chipmem = NULL; }
        if (s_cop[0])  { FreeMem(s_cop[0], COP_WORDS * 2); s_cop[0] = NULL; }
        if (s_cop[1])  { FreeMem(s_cop[1], COP_WORDS * 2); s_cop[1] = NULL; }
        if (GfxBase != NULL) { LoadView(s_oldview); WaitTOF(); }
        return;
    }
    s_front = s_chipmem;
    s_back  = s_chipmem + FRAME_SIZE;
    s_bgbuf = s_chipmem + FRAME_SIZE * 2;
    for (p = 0; p < BPLANES; ++p) {
        s_planes[p]    = s_back  + p * ROWB;    /* interleaved layout */
        s_bg_planes[p] = s_bgbuf + p * ROWB;
    }
    /* Radar plaque staging: blitter SOURCE, so it must live in chip RAM. */
    s_radar_stage = (u8 *)AllocMem(RADAR_PLAQ_BB * BPLANES * RADAR_PLAQ_MAXH,
                                   MEMF_CHIP | MEMF_CLEAR);
    s_radar_dirty = 1;
    render_set_palette(s_palette_ingame, NUM_COLORS);
    /* The pointer sprite (and the null sprite parking channels 1-7) must
     * exist before cop_build so both lists capture real SPRxPT addresses. */
    s_sprnull = (UWORD *)AllocMem(8, MEMF_CHIP | MEMF_CLEAR);
    s_sprptr  = (UWORD *)AllocMem(SPR_WORDS * 2, MEMF_CHIP | MEMF_CLEAR);
    if (s_sprnull == NULL && s_sprptr != NULL) {
        FreeMem(s_sprptr, SPR_WORDS * 2);   /* parking needs the null sprite */
        s_sprptr = NULL;
    }
    spr_set_image(k_ptr_arrow);
    render_pointer_update(160, 128);
    cop_build(s_cop[0]);                /* identical layout in both lists */
    cop_build(s_cop[1]);
    s_cop_on = 0;
    s_olddma = (UWORD)(custom.dmaconr & 0x07FF);   /* enables incl. BLTPRI */
    custom.cop1lc = (ULONG)s_cop[0];
    custom.copjmp1 = 0;
    custom.dmacon = 0x83C0;             /* SET|MASTER|RASTER|COPPER|BLITTER */
    /* Take the sprite hardware for the pointer: blank whatever data the OS
     * pointer left in the channels (so the lines idle transparent until the
     * copper's SPRxPT feed takes hold at the next vblank), then enable
     * sprite DMA - channel 0 carries the pointer, 1-7 park on the null
     * sprite.  If chip RAM was too tight for the sprites, leave the channel
     * dead: fetching SPRxPT=0 would show flickering junk from address 0. */
    for (p = 0; p < 8; ++p) {
        custom.spr[p].dataa = 0;
        custom.spr[p].datab = 0;
    }
    custom.dmacon = (UWORD)(s_sprnull != NULL ? 0x8020 : 0x0020);
    /* The real-time clock: count every vertical blank from here on. */
    s_vbl_is.is_Node.ln_Type = NT_INTERRUPT;
    s_vbl_is.is_Node.ln_Pri  = -60;
    s_vbl_is.is_Node.ln_Name = (char *)"blackwire.vbl";
    s_vbl_is.is_Code = (void (*)(void))vbl_server;
    AddIntServer(INTB_VERTB, &s_vbl_is);
    s_vbl_installed = 1;
}

void render_shutdown(void)
{
    if (s_chipmem == NULL) return;      /* init never took the display over */
    if (s_vbl_installed) {
        RemIntServer(INTB_VERTB, &s_vbl_is);
        s_vbl_installed = 0;
    }
    custom.dmacon = 0x0180;             /* clear COPPER + RASTER DMA */
    if (GfxBase != NULL) {
        custom.cop1lc = (ULONG)GfxBase->copinit;
        LoadView(s_oldview);
        /* Give the OS its DMA back exactly as found (the takeover cleared
         * sprite/raster/copper enables the OS view needs to display). */
        custom.dmacon = (UWORD)(0x8000 | s_olddma);
        WaitTOF(); WaitTOF();
        CloseLibrary((struct Library *)GfxBase);
    }
    if (s_cop[0])  FreeMem(s_cop[0], COP_WORDS * 2);
    if (s_cop[1])  FreeMem(s_cop[1], COP_WORDS * 2);
    if (s_radar_stage) FreeMem(s_radar_stage,
                               RADAR_PLAQ_BB * BPLANES * RADAR_PLAQ_MAXH);
    if (s_chipmem) FreeMem(s_chipmem, (ULONG)FRAME_SIZE * 3);
    if (s_static_cop)  FreeMem(s_static_cop, STATIC_COP_WORDS * 2);
    if (s_static_chip) FreeMem(s_static_chip, (ULONG)BPL_SIZE * SPLANES);
    if (s_sprptr)  { FreeMem(s_sprptr, SPR_WORDS * 2); s_sprptr = NULL; }
    if (s_sprnull) { FreeMem(s_sprnull, 8); s_sprnull = NULL; }
}

/* The beam's full 9-bit line number, read atomically (VPOSR:VHPOSR in one
 * 32-bit access - two separate word reads could straddle a line boundary). */
static UWORD beam_line(void)
{
    ULONG v = *(volatile ULONG *)0xDFF004;
    return (UWORD)((v >> 8) & 0x1FF);
}

void render_end_frame(void)
{
    UBYTE *t;
    UWORD *cl;
    int p, i;
    if (s_cop[0] == NULL) return;
    /* Patch the INACTIVE copper list only - the copper may be fetching the
     * live one at this very moment (rendering can run into the vertical
     * blank), and a torn pointer or colour word there is a garbage frame.
     * Pointers, faded colours and scanline bands all land in the spare list,
     * then one cop1lc write makes it the next frame's program. */
    cl = s_cop[s_cop_on ^ 1];
    for (i = 0; i < 16; ++i)            /* screen-transition fade, per frame */
        cl[s_cop_col + i * 2 + 1] = fade_rgb(s_pal[i], s_game_fade);
    cop_write_bands(cl + s_cop_band, GAME_BANDS_MAX,
                    s_gbands, s_gband_count, s_game_fade);
    cop_set_bpl(cl, s_back);            /* display the freshly-drawn buffer */
    /* COP1LC is two word writes on a 68000; if the vertical-blank strobe
     * lands between them the copper restarts on a torn pointer - one garbage
     * frame.  A heavy frame on a real 7 MHz machine routinely arrives here
     * just as the blank begins (emulators render too fast to ever hit it),
     * so hold the write while the beam is inside the wrap window. */
    while (beam_line() >= 310 || beam_line() < 1) {}
    custom.cop1lc = (ULONG)cl;          /* the vblank strobe reads this      */
    s_cop_on ^= 1;
    WaitTOF();                          /* new list + buffer latch here      */
    t = s_front; s_front = s_back; s_back = t;
    for (p = 0; p < BPLANES; ++p) s_planes[p] = s_back + p * ROWB;
    /* The old front buffer just went off-screen: kick its chrome restore NOW
     * and let the blitter run it under the next logic tick.  One 20-word x
     * 1024-line blit covers all four planes (contiguous buffers). */
    blt_copy(s_back, s_bgbuf, ROWB / 2, SCREEN_H * BPLANES, 0, 0);
    s_restored = 1;
}

/* A menu frame with nothing new to show: keep the 50 Hz pacing and keep the
 * copper pointed at OUR live list (the OS VBlank server reloads its copinit
 * every frame), but leave both buffers alone - the picture is already right.
 * A menu page is a full screen of CPU text; repainting one costs a sizeable
 * slice of a second at 7 MHz, so idle frames are what make the menus feel
 * instant on hardware. */
void render_idle_frame(void)
{
    if (s_cop[0] == NULL) return;
    WaitTOF();
    custom.cop1lc = (ULONG)s_cop[s_cop_on];
}

/* Present the "reading from disk" card NOW, synchronously: the caller is
 * about to block for seconds inside a real floppy read and nothing else
 * will reach the display until it returns. */
void render_loading_card(void)
{
    int p;
    if (s_static_chip == NULL) {        /* same lazy grab as the screens */
        s_static_chip = (UBYTE *)AllocMem((ULONG)BPL_SIZE * SPLANES,
                                          MEMF_CHIP | MEMF_CLEAR);
        s_static_cop  = (UWORD *)AllocMem(STATIC_COP_WORDS * 2,
                                          MEMF_CHIP | MEMF_CLEAR);
    }
    if (s_static_chip == NULL || s_static_cop == NULL) return;
    render_pointer_busy(1);             /* the DOTC touch: the pointer turns
                                         * into a spinning-reel badge while
                                         * the floppy grinds */
    for (p = 0; p < SPLANES; ++p) s_splanes[p] = s_static_chip + p * BPL_SIZE;
    loading_compose();
    static_cop_build();
    s_fade = 16;
    static_fade_apply(16);              /* full brightness, immediately */
    WaitTOF();
    custom.cop1lc = (ULONG)s_static_cop;
    WaitTOF();                          /* the card is on screen before the
                                         * drive starts to grind */
    s_static_active = 1;
    s_static_shown = SCREEN_NONE;       /* next static screen recomposes */
}

void render_screenshot(const char *path) { (void)path; }   /* host-only aid */
#endif /* TARGET_AMIGA */
