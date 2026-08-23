/*
 * mission.c - Mission load/unload, run, scripted events, objectives, result.
 *
 * The loader streams a BWAD container (docs/FILE_FORMATS.md) produced by
 * tools/bwmission from the .mission + .map sources, parsing each payload into
 * g_game.  Multi-byte on-disk fields are big-endian; they are read explicitly
 * so the loader is correct on both the 68000 (native BE) and a little-endian
 * test host.  The success/partial/fail evaluation and the event/objective
 * machinery are portable and unit-testable (TDD sections 11 and 16).
 *
 * File I/O is the only platform-specific part (behind TARGET_AMIGA): on the
 * Amiga it uses dos.library, on the host stdio.
 */
#include "mission.h"
#include "input.h"
#include "actors.h"
#include "tilemap.h"
#include "evidence.h"
#include "wire.h"
#include "vanheat.h"
#include "counts.h"
#include "sparrow.h"
#include "combat.h"
#include "difficulty.h"
#include "door.h"
#include "sound.h"
#include "escort.h"
#include "camera.h"
#include "exfil.h"
#include "ai_rookie.h"
#include "ai_guard.h"
#include "audio.h"
#include "renderer.h"

#ifdef TARGET_HOST
#include <stdio.h>
#else
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#endif

/* Load scratch for a compiled mission BWAD.  For the reference loader the whole
 * container (logic tables + embedded TILE/MOD/SFX) is read here; the DMA-visible
 * payloads are then copied to chip RAM (chip_bind below).  128 KB gives
 * comfortable headroom now the shared SFX bank (gunshot + murmur, doc 10) puts
 * a full mission around 70 KB. */
static u8 s_load_buf[131072];

/* Radio/dialogue string pool loaded from the DLG payload. */
static char s_dlg_pool[1024];
static u16  s_dlg_start[32];
static u8   s_dlg_count;

/* --- Chip-stream: copy DMA-visible payloads (TILE/MOD/SFX) to CHIP RAM ----- *
 * On Amiga the blitter (tiles) and Paula (MOD/SFX samples) can only read chip
 * RAM, but the BWAD is loaded into slow RAM; so those payloads are copied to
 * chip allocations bound to the renderer/audio.  On the host there is no chip/
 * slow distinction, so the slow-RAM payload is bound directly (no copy). */
#ifdef TARGET_AMIGA
static void *s_chip[6];
static u32   s_chip_len[6];
#endif
static u8    s_chip_n;

static const void *chip_bind(const u8 *src, u32 len)
{
#ifdef TARGET_AMIGA
    void *m = (void *)AllocMem(len, MEMF_CHIP);
    if (m != NULL) {
        u32 i;
        for (i = 0; i < len; ++i) {
            ((u8 *)m)[i] = src[i];
        }
        if (s_chip_n < 6) {
            s_chip[s_chip_n] = m;
            s_chip_len[s_chip_n] = len;
            s_chip_n++;
        }
        return m;
    }
    return src;                     /* out of chip RAM: best-effort fallback */
#else
    (void)len;
    return src;                     /* host: no chip/slow distinction */
#endif
}

static void mission_free_chip(void)
{
#ifdef TARGET_AMIGA
    u8 i;
    for (i = 0; i < s_chip_n; ++i) {
        if (s_chip[i] != NULL) {
            FreeMem(s_chip[i], s_chip_len[i]);
        }
    }
#endif
    s_chip_n = 0;
    /* Drop bindings so nothing points at freed or stale memory. */
    render_set_tiles(NULL, 0);
    render_set_sprites(NULL, 0);
    render_set_portraits(NULL, 0);
    audio_set_module(NULL);
    audio_set_sfx_bank(NULL, 0);
}

/* ------------------------------------------------------------------------- *
 * Small helpers: big-endian readers and a byte copy (no libc dependency).
 * ------------------------------------------------------------------------- */
static u16 rd16(const u8 *p) { return (u16)(((u16)p[0] << 8) | p[1]); }
static s16 rds16(const u8 *p) { return (s16)rd16(p); }
static u32 rd32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}
static void copyb(u8 *d, const u8 *s, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        d[i] = s[i];
    }
}
static void zerob(u8 *d, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        d[i] = 0;
    }
}
static int str_prefix(const char *s, const char *pre)
{
    int i;
    for (i = 0; pre[i]; ++i) {
        if (s[i] != pre[i]) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Radio line by index, or "" if out of range. */
static const char *dlg_line(u8 idx)
{
    if (idx >= s_dlg_count) {
        return "";
    }
    return &s_dlg_pool[s_dlg_start[idx]];
}

/* ------------------------------------------------------------------------- *
 * Platform file read: whole file into buf, returns length or -1.
 * ------------------------------------------------------------------------- */
static long bw_read_file(const char *path, u8 *buf, long maxlen)
{
#ifdef TARGET_HOST
    FILE *f = fopen(path, "rb");
    long n;
    if (f == NULL) {
        return -1;
    }
    n = (long)fread(buf, 1, (unsigned long)maxlen, f);
    fclose(f);
    return n;
#else
    BPTR fh;
    long n;
    input_os_reclaim();                /* hand PORTS back so the disk can spin */
    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (fh == 0) {
        input_os_release();
        return -1;
    }
    n = Read(fh, buf, maxlen);
    Close(fh);
    input_os_release();                /* re-take the keyboard */
    return n;
#endif
}

/* Platform file write: write 'len' bytes to 'path'.  Returns TRUE on success. */
static int bw_write_file(const char *path, const u8 *buf, long len)
{
#ifdef TARGET_HOST
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return FALSE;
    }
    fwrite(buf, 1, (unsigned long)len, f);
    fclose(f);
    return TRUE;
#else
    BPTR fh;
    input_os_reclaim();                /* hand PORTS back so the disk can spin */
    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (fh == 0) {
        input_os_release();
        return FALSE;
    }
    Write(fh, (void *)buf, len);
    Close(fh);
    input_os_release();                /* re-take the keyboard */
    return TRUE;
#endif
}

/* ------------------------------------------------------------------------- *
 * Payload parsers (each takes a pointer to the payload body).
 * ------------------------------------------------------------------------- */

static void parse_header(const u8 *p)
{
    copyb((u8 *)g_game.hdr.id, p, 16);
    copyb((u8 *)g_game.hdr.title, p + 16, 24);
    copyb((u8 *)g_game.hdr.map_name, p + 40, 16);
    g_game.hdr.time_limit = rd16(p + 56);
    g_game.hdr.rng_seed = rd16(p + 58);
    g_game.hdr.tileset_id = p[60];
    g_game.hdr.mod_id = p[61];
    g_game.hdr.actor_count = p[62];
    g_game.hdr.objective_count = p[63];
    g_game.hdr.event_count = p[64];
    g_game.hdr.evidence_count = p[65];
    g_game.hdr.route_count = p[66];
    g_game.hdr.room_count = p[67];
    g_game.hdr.warrant_secs = rd16(p + 68);   /* legality window (0 = none) */
}

static void parse_pal(const u8 *p)
{
    u16 pal[32];
    u8 count = p[0];
    u8 i;
    if (count > 32) count = 32;
    for (i = 0; i < count; ++i) {
        pal[i] = rd16(p + 2 + i * 2);
    }
    render_set_palette(pal, count);
}

static void parse_map(const u8 *p, u32 len, int rle)
{
    u8 w = p[0], h = p[1];
    int ncells = (int)w * (int)h;
    MapCell *dst = g_game.map;
    int idx = 0;

    if (rle) {
        const u8 *q = p + 2;
        const u8 *end = p + len;
        while (q + 5 <= end && idx < ncells) {
            u8 cnt = q[0];
            u8 tile = q[1], flags = q[2], room = q[3], fog = q[4];
            q += 5;
            while (cnt-- > 0 && idx < ncells) {
                dst[idx].tile = tile;
                dst[idx].flags = flags;
                dst[idx].room = room;
                dst[idx].fog = fog;
                idx++;
            }
        }
    } else {
        const u8 *q = p + 2;
        for (idx = 0; idx < ncells; ++idx) {
            dst[idx].tile = q[idx * 4 + 0];
            dst[idx].flags = q[idx * 4 + 1];
            dst[idx].room = q[idx * 4 + 2];
            dst[idx].fog = q[idx * 4 + 3];
        }
    }
    tilemap_set(g_game.map, w, h);
}

static void parse_rooms(const u8 *p)
{
    u8 count = p[0], i;
    for (i = 0; i < count && i < MAX_ROOMS; ++i) {
        copyb((u8 *)&g_game.rooms[i], p + 2 + i * 16, 16);
    }
    g_game.hdr.room_count = count;
}

static void parse_actors(const u8 *p)
{
    u8 count = p[0], i;
    g_game.rookie_id = ID_NONE;
    for (i = 0; i < count && i < MAX_ACTORS; ++i) {
        const u8 *b = p + 2 + i * 64;
        Actor *a = &g_game.actors[i];
        a->id = b[0];
        a->type = b[1];
        a->state = b[2];
        a->dir = b[3];
        a->tx = b[4];
        a->ty = b[5];
        a->ox = rds16(b + 6);
        a->oy = rds16(b + 8);
        a->room = b[10];
        a->route = b[11];
        a->wp = b[12];
        a->wait = b[13];
        a->suspicion = b[14];
        a->alert_target = b[15];
        a->timer = rds16(b + 16);
        a->vision_range = b[18];
        a->vision_arc = b[19];
        a->hearing = b[20];
        a->speed = b[21];
        a->script_flags = rd16(b + 22);
        a->inv_flags = rd16(b + 24);
        a->target_tx = b[26];
        a->target_ty = b[27];
        a->hp = b[28];
        a->anim = b[29];
        zerob(a->reserved, 34);
        if (a->type == ACTOR_ROOKIE) {
            g_game.rookie_id = a->id;
        }
    }
    g_game.hdr.actor_count = count;
}

static void parse_routes(const u8 *p)
{
    u8 count = p[0], i;
    for (i = 0; i < count && i < MAX_ROUTES; ++i) {
        copyb((u8 *)&g_game.routes[i], p + 2 + i * 36, 36);
    }
    g_game.hdr.route_count = count;
}

static void parse_evidence(const u8 *p)
{
    u8 count = p[0], i;
    for (i = 0; i < count && i < MAX_EVIDENCE; ++i) {
        const u8 *b = p + 2 + i * 32;
        Evidence *e = &g_game.evidence[i];
        e->evidence_id = b[0];
        e->type = b[1];
        e->mission_id = b[2];
        e->source_actor = b[3];
        e->source_room = b[4];
        e->legal_value = b[5];
        e->reliability = b[6];
        e->risk = b[7];
        e->tags = rd16(b + 8);
        e->chain_valid = b[10];
        e->collected = b[11];
        e->collected_tick_hi = b[12];
        e->collected_tick_lo = b[13];
        zerob(e->reserved, 18);
    }
    g_game.hdr.evidence_count = count;
}

static void parse_objectives(const u8 *p)
{
    u8 count = p[0], i;
    for (i = 0; i < count && i < MAX_OBJECTIVES; ++i) {
        copyb((u8 *)&g_game.objectives[i], p + 2 + i * 8, 8);
    }
    g_game.hdr.objective_count = count;
}

static void parse_events(const u8 *p)
{
    u8 count = p[0], i;
    for (i = 0; i < count && i < MAX_EVENTS; ++i) {
        const u8 *b = p + 2 + i * 8;
        MissionEvent *e = &g_game.events[i];
        e->when = rd16(b + 0);
        e->trigger = b[2];
        e->cond_a = b[3];
        e->action = b[4];
        e->arg_a = b[5];
        e->arg_b = b[6];
        e->fired = b[7];
    }
    g_game.hdr.event_count = count;
}

static void parse_dlg(const u8 *p)
{
    u8 count = p[0], i;
    const u8 *q = p + 2;
    int off = 0;
    s_dlg_count = 0;
    for (i = 0; i < count && i < 32; ++i) {
        u8 len = q[0];
        q++;
        if (off + len + 1 > (int)sizeof(s_dlg_pool)) {
            break;
        }
        s_dlg_start[i] = (u16)off;
        copyb((u8 *)&s_dlg_pool[off], q, len);
        off += len;
        s_dlg_pool[off++] = 0;
        q += len;
        s_dlg_count++;
    }
}

/* ------------------------------------------------------------------------- *
 * BWAD container dispatch.
 * ------------------------------------------------------------------------- */
static int tag_is(const u8 *p, const char *t)
{
    return p[0] == t[0] && p[1] == t[1] && p[2] == t[2] && p[3] == t[3];
}

static int parse_bwad(const u8 *buf, long n)
{
    u16 count;
    u16 i;

    if (n < 8 || !tag_is(buf, "BWAD")) {
        bw_log("BWAD: bad magic.");
        return FALSE;
    }
    count = rd16(buf + 6);

    /* Clear the per-mission tables so unused slots read as empty. */
    zerob((u8 *)g_game.rooms, sizeof(g_game.rooms));
    zerob((u8 *)g_game.actors, sizeof(g_game.actors));
    zerob((u8 *)g_game.evidence, sizeof(g_game.evidence));
    zerob((u8 *)g_game.routes, sizeof(g_game.routes));
    zerob((u8 *)g_game.objectives, sizeof(g_game.objectives));
    zerob((u8 *)g_game.events, sizeof(g_game.events));
    wire_reset();      /* a mission without a WIRE payload has no console */
    door_reset();      /* no locked doors unless the mission says so */
    vanheat_reset();   /* cold van */

    for (i = 0; i < count; ++i) {
        const u8 *ent = buf + 8 + i * 16;
        u32 off = rd32(ent + 4);
        u32 len = rd32(ent + 8);
        u8 flags = ent[12];
        const u8 *pl = buf + off;
        if (off + len > (u32)n) {
            bw_log("BWAD: payload out of bounds.");
            return FALSE;
        }
        if      (tag_is(ent, "HDR ")) parse_header(pl);
        else if (tag_is(ent, "PAL ")) parse_pal(pl);
        else if (tag_is(ent, "TILE")) render_set_tiles(chip_bind(pl, len), pl[0]);
        else if (tag_is(ent, "SPGR")) render_set_sprites(chip_bind(pl, len), pl[0]);
        else if (tag_is(ent, "PORT")) render_set_portraits(pl, pl[0]);
        else if (tag_is(ent, "MAP ")) parse_map(pl, len, flags & 1);
        else if (tag_is(ent, "ROOM")) parse_rooms(pl);
        else if (tag_is(ent, "ACTR")) parse_actors(pl);
        else if (tag_is(ent, "ROUT")) parse_routes(pl);
        else if (tag_is(ent, "EVID")) parse_evidence(pl);
        else if (tag_is(ent, "OBJV")) parse_objectives(pl);
        else if (tag_is(ent, "EVNT")) parse_events(pl);
        else if (tag_is(ent, "WIRE")) wire_load(pl, len);
        else if (tag_is(ent, "DOOR")) door_load(pl, len);
        else if (tag_is(ent, "DLG ")) parse_dlg(pl);
        else if (tag_is(ent, "SFX ")) audio_set_sfx_bank(chip_bind(pl, len), (u16)len);
        else if (tag_is(ent, "MOD ")) audio_set_module(chip_bind(pl, len));
        /* chip_bind copies the DMA-visible payloads to chip RAM on Amiga so
         * Paula/the blitter can read them; on host it binds them directly. */
    }
    return TRUE;
}

/* ------------------------------------------------------------------------- *
 * Load / unload.
 * ------------------------------------------------------------------------- */

/* Map a mission id to its compiled BWAD basename.  M01 is the hand-authored
 * showcase ("m01_cermak"); M02..M12 follow the "mNN" campaign convention. */
static const char *bwad_file_for(const char *id)
{
    static char buf[16];
    if (str_prefix(id, "M01")) {
        return "m01_cermak.bwad";
    }
    if (id[0] == 'M' && id[1] >= '0' && id[1] <= '9' &&
        id[2] >= '0' && id[2] <= '9') {
        buf[0] = 'm'; buf[1] = id[1]; buf[2] = id[2];
        buf[3] = '.'; buf[4] = 'b'; buf[5] = 'w'; buf[6] = 'a'; buf[7] = 'd';
        buf[8] = 0;
        return buf;                  /* e.g. "m07.bwad" */
    }
    return NULL;                     /* unknown mission */
}

static void frontend_assets_ensure(void);   /* shared sprite/portrait banks */

int mission_load(const char *id)
{
    static const char *dirs[] = { "build/", "data/missions/", "", NULL };
    const char *file = bwad_file_for(id);
    char path[64];
    int d;

    if (file == NULL) {
        bw_log("Unknown mission id.");
        return FALSE;
    }
    mission_free_chip();            /* release the previous mission's chip RAM */
    /* Bind the shared actor/portrait banks (loaded once, from the disk root -
     * they are identical for every mission, so they live outside the BWADs to
     * keep each ~20 KB smaller and the floppy loads that much faster).  A BWAD
     * that carried its own SPGR/PORT would override these below. */
    frontend_assets_ensure();

    for (d = 0; dirs[d] != NULL; ++d) {
        long n;
        int i = 0, j = 0;
        while (dirs[d][i] && j < 60) { path[j++] = dirs[d][i++]; }
        i = 0;
        while (file[i] && j < 63) { path[j++] = file[i++]; }
        path[j] = 0;

        n = bw_read_file(path, s_load_buf, (long)sizeof(s_load_buf));
        if (n >= 8 && parse_bwad(s_load_buf, n)) {
            room_graph_build();
            /* Rookie persistent stats are campaign-save data (not in the BWAD):
             * carry the grown rookie across missions. */
            g_game.rookie = g_campaign.rookie;
            bw_log("Mission loaded.");
            return TRUE;
        }
    }
    bw_log("BWAD not found. Run 'make missions'.");
    return FALSE;
}

void mission_unload(void)
{
    audio_stop_mod();
    mission_free_chip();            /* free the streamed TILE/MOD/SFX chip RAM */
    frontend_audio_bind();          /* menu music + UI SFX available again     */
}

/* ------------------------------------------------------------------------- *
 * Front-end (title / case-files) audio: a persistent SFX bank + menu module,
 * loaded once at boot so the menus have UI sounds and a music bed before any
 * mission is streamed, and rebound whenever a mission unloads.  The host audio
 * layer is trace-only, so the data load is an Amiga concern (best-effort:
 * missing files simply leave the menu silent).
 * ------------------------------------------------------------------------- */
#ifdef TARGET_AMIGA
static u8  *s_fe_sfx;
static u16  s_fe_sfx_len;
static u8  *s_fe_mod;

static u8 *fe_load_mem(const char *path, u16 *outlen, ULONG memf)
{
    long n = bw_read_file(path, s_load_buf, (long)sizeof(s_load_buf));
    u8 *m;
    long i;
    if (outlen) *outlen = 0;
    if (n <= 0) return NULL;
    m = (u8 *)AllocMem((ULONG)n, memf);
    if (m == NULL) return NULL;
    for (i = 0; i < n; ++i) m[i] = s_load_buf[i];
    if (outlen) *outlen = (u16)n;
    return m;
}

/* Paula/blitter payloads (SFX/MOD) must be in chip RAM. */
static u8 *fe_load(const char *path, u16 *outlen)
{
    return fe_load_mem(path, outlen, MEMF_CHIP);
}
#endif

void frontend_audio_load(void)
{
#ifdef TARGET_AMIGA
    s_fe_sfx = fe_load("sfx.bank", &s_fe_sfx_len);
    /* The menu bed: "bw_menu_01", a real quiet noir loop (plucked bass,
     * brushed ticks, e-piano over a beating pad - tools/genmod.py --song
     * menu).  The old drone that forced the bed silent is gone. */
    {
        u16 ml = 0;
        s_fe_mod = fe_load("bw_menu_01.mod", &ml);
    }
#endif
}

void frontend_audio_bind(void)
{
#ifdef TARGET_AMIGA
    audio_set_sfx_bank(s_fe_sfx, s_fe_sfx_len);
    audio_set_module(s_fe_mod);
#endif
    /* host: trace-only audio needs no data bound */
}

/* Shared actor + portrait banks: identical for every mission, so they live at
 * the disk root (actors.bwsprites / portraits.bwport) and load ONCE - not in
 * each BWAD.  That trims ~20 KB off every mission (faster floppy loads) and
 * saves chip RAM (one shared sprite copy, not ten).  mission_load rebinds them
 * after freeing the previous mission's chip (which unbinds everything).  The
 * sprite bank is a blitter source -> chip RAM; portraits are CPU chunky -> any. */
static u8 *s_fe_sprites;
static u8 *s_fe_portraits;
static u8 *s_fe_icons;
#ifdef TARGET_AMIGA
static u8 *s_fe_mission_mod;           /* shared in-mission music (chip) */
#endif
static u8  s_fe_assets_loaded;

static void frontend_assets_ensure(void)
{
    if (!s_fe_assets_loaded) {
#ifdef TARGET_HOST
        /* Sized ABOVE the real banks (sprites 17282, portraits 11266 bytes):
         * a bank silently truncated by a small buffer draws its tail sprites/
         * faces as zeros - invisible figures and a garbage CAM portrait. */
        static u8 spr[24576];
        static u8 por[16384];
        static u8 ico[2048];
        long ns = bw_read_file("build/actors.bwsprites", spr, (long)sizeof(spr));
        long np = bw_read_file("build/portraits.bwport", por, (long)sizeof(por));
        long ni = bw_read_file("build/icons.bank", ico, (long)sizeof(ico));
        s_fe_sprites   = (ns > 2) ? spr : 0;
        s_fe_portraits = (np > 2) ? por : 0;
        s_fe_icons     = (ni > 2) ? ico : 0;
#else
        u16 sl = 0, pl = 0, il = 0, ml = 0;
        s_fe_sprites   = fe_load("actors.bwsprites", &sl);           /* chip */
        s_fe_portraits = fe_load_mem("portraits.bwport", &pl,
                                     MEMF_PUBLIC | MEMF_ANY);        /* CPU  */
        s_fe_icons     = fe_load_mem("icons.bank", &il,
                                     MEMF_PUBLIC | MEMF_ANY);        /* CPU  */
        /* The in-mission bed is identical for every op, so like the SFX
         * bank it lives at the disk root and loads ONCE (Paula -> chip).
         * A BWAD carrying its own MOD chunk still overrides in parse. */
        s_fe_mission_mod = fe_load("bw_tension_01.mod", &ml);
#endif
        s_fe_assets_loaded = 1;
    }
    if (s_fe_sprites)   render_set_sprites(s_fe_sprites, s_fe_sprites[0]);
    if (s_fe_portraits) render_set_portraits(s_fe_portraits, s_fe_portraits[0]);
    if (s_fe_icons)     render_set_icons(s_fe_icons, s_fe_icons[0]);
#ifdef TARGET_AMIGA
    if (s_fe_mission_mod) audio_set_module(s_fe_mission_mod);
#endif
}

/* Baked backdrops: full-screen .bwimg hero art (tools/gensplash.py,
 * tools/genbrief.py) bound to static screens - the boot splash, and the
 * briefing folder the live mission text composites over.  Each is CPU-read
 * only (the renderer copies it into the display buffer at compose), so on the
 * Amiga it may sit in slow RAM and on the host in a plain static buffer.  A
 * missing or malformed file just leaves that screen on its procedural paint. */
#define BW_BWIMG_BYTES (76 + 5 * BPL_SIZE)    /* 51276: header + 5 bitplanes  */

static int bw_is_bwimg(const u8 *b) {
    return b[0] == 'B' && b[1] == 'W' && b[2] == 'I' && b[3] == 'M';
}

/* Load one backdrop file and bind it to 'which'.  hostbuf is the persistent
 * host-side store (unused on Amiga, where fe_load allocs a lasting copy). */
static void bw_load_backdrop(const char *path, StaticScreen which,
                             u8 *hostbuf, long buflen)
{
#ifdef TARGET_HOST
    long n = bw_read_file(path, hostbuf, buflen);
    if (n >= (long)BW_BWIMG_BYTES && bw_is_bwimg(hostbuf))
        render_set_static_image(which, hostbuf);
#else
    /* A backdrop is CPU-read only (copied into the display buffer at compose),
     * so it need not sit in scarce chip RAM - take it from public/fast RAM and
     * leave chip for the frame buffers, tiles and samples. */
    u16 len = 0;
    u8 *blob = fe_load_mem(path, &len, MEMF_PUBLIC | MEMF_ANY);
    (void)hostbuf; (void)buflen;
    if (blob != NULL && len >= (u16)BW_BWIMG_BYTES && bw_is_bwimg(blob))
        render_set_static_image(which, blob);
#endif
}

void frontend_art_load(void)
{
#ifdef TARGET_HOST
    static u8 s_splash[BW_BWIMG_BYTES];
    static u8 s_brief[BW_BWIMG_BYTES];
    static u8 s_ending[BW_BWIMG_BYTES];
    static u8 s_defeat[BW_BWIMG_BYTES];
    bw_load_backdrop("build/splash.bwimg", SCREEN_SPLASH, s_splash, sizeof(s_splash));
    bw_load_backdrop("build/brief.bwimg",  SCREEN_BRIEF,  s_brief,  sizeof(s_brief));
    bw_load_backdrop("build/ending.bwimg", SCREEN_ENDING, s_ending, sizeof(s_ending));
    bw_load_backdrop("build/defeat.bwimg", SCREEN_DEFEAT, s_defeat, sizeof(s_defeat));
#else
    bw_load_backdrop("splash.bwimg", SCREEN_SPLASH, 0, 0);
    bw_load_backdrop("brief.bwimg",  SCREEN_BRIEF,  0, 0);
    bw_load_backdrop("ending.bwimg", SCREEN_ENDING, 0, 0);
    bw_load_backdrop("defeat.bwimg", SCREEN_DEFEAT, 0, 0);
#endif
}

/* ------------------------------------------------------------------------- *
 * Run.
 * ------------------------------------------------------------------------- */

void mission_start(void)
{
    Actor *rk;
    g_rng = g_game.hdr.rng_seed ? g_game.hdr.rng_seed : 0xACE1u;
    g_game.rng = g_rng;
    g_game.mission_clock = 0;
    g_game.time_limit_ticks = (u16)(g_game.hdr.time_limit * TICKS_PER_SEC);
    g_game.suspicion = 0;
    g_game.alarm = 0;
    g_game.corrupt_timer = 0;
    g_game.legal_heat = 0;
    g_game.civ_harm = 0;
    g_game.evidence_score = 0;
    g_game.result = RESULT_RUNNING;
    g_game.fail_reason = FAIL_NONE;
    g_game.flags &= (u8)~(GF_ACTION_MODE | GF_PAUSED | GF_TRACE_LEFT);

    zerob(g_game.cmd_uses, CMD_COUNT);   /* fresh play-style histogram */
    evidence_init();
    wire_start();                        /* rewind the reel, REC off, CH-1 */
    vanheat_start();                     /* cold van, no blackout */
    sparrow_reset();                     /* fresh voice, cooldowns clear */
    combat_reset();                      /* no shots fired yet */
    sound_reset();
    escort_reset();                      /* no rescue lost yet */
    camera_reset();                      /* not on any camera yet */
    exfil_reset();                       /* not carrying the box */
    warrant_start(g_game.hdr.warrant_secs);   /* the legality window, if any */
    wire_scale_tape(difficulty_tape_pct());   /* mode tape allowance */
    {   /* mode guard perception: scale every hunter's sight range */
        u16 vp = difficulty_vision_pct();
        u8 i;
        for (i = 0; i < g_game.hdr.actor_count && i < MAX_ACTORS; ++i) {
            Actor *a = &g_game.actors[i];
            if (a->type == ACTOR_GUARD || a->type == ACTOR_CORRUPT_COP) {
                int v = ((int)a->vision_range * vp) / 100;
                a->vision_range = (u8)BW_CLAMP(v, 1, 20);
            }
        }
    }
    ai_rookie_init(&g_game.rookie);

    rk = actor_rookie();
    if (rk != NULL) {
        camera_center_on(rk->tx, rk->ty);
        g_game.sel_tx = rk->tx;
        g_game.sel_ty = rk->ty;
    }
    render_anim_reset();                 /* everyone starts standing */
    audio_play_mod(g_game.hdr.mod_id);
    bw_log("Comms check. Rookie, you read me?");
}

/* --- The legality window (doc 05, M06) ----------------------------------- */

static u8  s_has_warrant;      /* this op is under a warrant                    */
static u16 s_warrant_ticks;    /* ticks of legal window left                    */

void warrant_start(u16 secs)
{
    s_has_warrant = (u8)(secs > 0);
    s_warrant_ticks = (u16)(secs * TICKS_PER_SEC);
}

void warrant_step(void)
{
    if (s_has_warrant && s_warrant_ticks > 0) {
        s_warrant_ticks--;
        if (s_warrant_ticks == 0) {
            bw_radio("WARRANT'S EXPIRED. ANYTHING NOW IS A BURGLARY.");
        } else if (s_warrant_ticks == 60 * TICKS_PER_SEC) {
            bw_radio("ONE MINUTE ON THE WARRANT. THEN IT'S ILLEGAL.");
        }
    }
}

int warrant_active(void)     { return s_has_warrant; }
int warrant_valid(void)      { return !s_has_warrant || s_warrant_ticks > 0; }
u16 warrant_secs_left(void)  { return (u16)(s_warrant_ticks / TICKS_PER_SEC); }

void mission_step(void)
{
    Actor *rk;

    if (g_game.result != RESULT_RUNNING) {
        return;
    }
    g_game.mission_clock++;
    warrant_step();           /* burn down the legality window, warn on lapse */
    mission_events_step();
    evidence_total_score();   /* keep the EV meter (g_game.evidence_score) live */

    /* --- Fail conditions ------------------------------------------------- */
    rk = actor_rookie();
    if (rk == NULL || rk->state == ST_DEAD) {
        g_game.result = RESULT_FAIL;
        g_game.fail_reason = FAIL_AGENT_DOWN;
        bw_log("Agent is down. We pull out. Now.");
        return;
    }
    if (evidence_key_lost()) {
        g_game.result = RESULT_FAIL;
        g_game.fail_reason = FAIL_EVIDENCE;
        bw_log("Key evidence destroyed. The case is dead.");
        return;
    }
    if (escort_lost()) {
        g_game.result = RESULT_FAIL;
        g_game.fail_reason = FAIL_ESCORT_LOST;
        bw_log("The informant's dead. The rescue failed.");
        return;
    }
    if (g_game.mission_clock >= g_game.time_limit_ticks) {
        g_game.result = RESULT_FAIL;
        g_game.fail_reason = FAIL_TIME;
        bw_log("Out of time. Window's closed.");
        return;
    }
    {
        /* A failed REQUIRED objective ends the night (e.g. the meet went by
         * with nothing on tape - the window only opens once). */
        u8 i;
        for (i = 0; i < g_game.hdr.objective_count; ++i) {
            Objective *o = &g_game.objectives[i];
            if ((o->flags & OF_REQUIRED) && o->state == 2) {
                g_game.result = RESULT_FAIL;
                g_game.fail_reason = FAIL_EVIDENCE;
                bw_log("We missed it. The case walked out.");
                return;
            }
        }
    }

    /* --- Success / partial ---------------------------------------------- */
    if (mission_objectives_done(TRUE)) {
        int clean = (g_game.civ_harm == 0) &&
                    (g_game.legal_heat < 100) &&
                    (g_game.alarm < SUSPICION_ALARM);
        g_game.result = clean ? RESULT_SUCCESS : RESULT_PARTIAL;
        bw_log(clean ? "Clean exfil. The case holds."
                     : "He's out, but this one will be challenged.");

        /* Cross-mission learning: grow the stat the player leaned on, more for
         * a clean case than a messy one (TDD section 9.5). */
        {
            u8 best = CMD_WAIT, i;
            u16 top = 0;
            for (i = 1; i < CMD_COUNT; ++i) {
                if (g_game.cmd_uses[i] > top) {
                    top = g_game.cmd_uses[i];
                    best = i;
                }
            }
            rookie_award_xp((u8)(clean ? 100 : 40), best);
        }
    }
}

u8 mission_result(void)
{
    return g_game.result;
}

const char *mission_result_name(u8 result)
{
    static const char *k[4] = { "IN PROGRESS", "SUCCESS", "PARTIAL", "FAILED" };
    return result < 4 ? k[result] : "?";
}

/* ------------------------------------------------------------------------- *
 * Campaign persistence (save/load).  The save file is a 4-byte 'BWSV' magic
 * followed by the CampaignState.
 * ------------------------------------------------------------------------- */
#define SAVE_PATH "blackwire.sav"

void campaign_reset(void)
{
    zerob((u8 *)&g_campaign, sizeof(g_campaign));
    g_campaign.version = SAVE_VERSION;
    g_campaign.unlocked = 1;
    g_campaign.selected = 0;
    /* a fresh, green rookie (the slice-default stats) */
    g_campaign.rookie.nerve = 140; g_campaign.rookie.obedience = 170;
    g_campaign.rookie.instinct = 150; g_campaign.rookie.stealth = 130;
    g_campaign.rookie.search = 140; g_campaign.rookie.street_sense = 120;
    g_campaign.rookie.trust = 160; g_campaign.rookie.xp = 0;
    g_campaign.mode = DIFF_DETECTIVE;    /* the intended game, by default */
    g_campaign.retries_used = 0;
    g_campaign.is_wren = 0;
    counts_reset();                 /* a fresh, empty indictment */
}

int campaign_load(void)
{
    u8 buf[4 + sizeof(CampaignState)];
    long n = bw_read_file(SAVE_PATH, buf, (long)sizeof(buf));
    if (n >= (long)(4 + sizeof(CampaignState)) &&
        buf[0] == 'B' && buf[1] == 'W' && buf[2] == 'S' && buf[3] == 'V' &&
        buf[4] == SAVE_VERSION) {
        copyb((u8 *)&g_campaign, buf + 4, (int)sizeof(CampaignState));
        if (g_campaign.unlocked < 1) g_campaign.unlocked = 1;
        if (g_campaign.selected >= g_campaign.unlocked)
            g_campaign.selected = (u8)(g_campaign.unlocked - 1);
        return TRUE;
    }
    campaign_reset();
    return FALSE;
}

void campaign_save(void)
{
    u8 buf[4 + sizeof(CampaignState)];
    g_campaign.version = SAVE_VERSION;
    buf[0] = 'B'; buf[1] = 'W'; buf[2] = 'S'; buf[3] = 'V';
    copyb(buf + 4, (const u8 *)&g_campaign, (int)sizeof(CampaignState));
    bw_write_file(SAVE_PATH, buf, (long)(4 + sizeof(CampaignState)));
}

/* ------------------------------------------------------------------------- *
 * Case codes - period-correct password saves.
 *
 * Disk saves need a writable disk; a 1991 player with a write-protected
 * original expects a CODE.  CODE_CHARS symbols from a 32-glyph alphabet with
 * no ambiguous shapes (no I/O/U/0), padded to a 5-bit boundary:
 *     4 bits  unlocked mission count
 *   2*N bits  MissionResult per mission (2 bits each; 0 = unplayed)
 *   2*N bits  Verdict per mission       (2 bits each)
 *    32 bits  the rookie's 8 persistent stats, quantised to 4 bits
 *   pad bits  0..4, to land the checksum on a symbol boundary (CODE_PAD_BITS)
 *     6 bits  checksum over every field above
 * where N = CAMPAIGN_COUNT (ten ops -> 82+3 = 85 bits / 17 chars).
 * ------------------------------------------------------------------------- */
static const char k_code_alpha[33] = "ABCDEFGHJKLMNPQRSTVWXYZ123456789";

static int code_alpha_index(char c)
{
    int i;
    for (i = 0; i < 32; ++i)
        if (k_code_alpha[i] == c) return i;
    return -1;
}

/* 5-bit symbol writer/reader + running 6-bit checksum over field values. */
typedef struct { u32 acc; int nbits; int pos; u8 cs; } CodeStream;

static void code_put(CodeStream *s, char *out, u32 v, int n)
{
    s->cs = (u8)((s->cs * 31u + v + (u32)n * 7u) & 0x3F);
    s->acc = (s->acc << n) | (v & (u32)((1u << n) - 1u));
    s->nbits += n;
    while (s->nbits >= 5) {
        out[s->pos++] = k_code_alpha[(s->acc >> (s->nbits - 5)) & 31u];
        s->nbits -= 5;
    }
}

static u32 code_get(CodeStream *s, const char *in, int n, int *bad)
{
    u32 v;
    while (s->nbits < n) {
        int ix = code_alpha_index(in[s->pos]);
        if (ix < 0) { *bad = TRUE; return 0; }
        s->pos++;
        s->acc = (s->acc << 5) | (u32)ix;
        s->nbits += 5;
    }
    v = (s->acc >> (s->nbits - n)) & (u32)((1u << n) - 1u);
    s->nbits -= n;
    s->cs = (u8)((s->cs * 31u + v + (u32)n * 7u) & 0x3F);
    return v;
}

void campaign_code_make(char *out)
{
    CodeStream s;
    const u8 *stats = &g_campaign.rookie.nerve;   /* 8 persistent stats */
    int i;
    s.acc = 0; s.nbits = 0; s.pos = 0; s.cs = 0x2B;   /* salted */
    code_put(&s, out, g_campaign.unlocked & 0x0F, 4);
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        code_put(&s, out, g_campaign.results[i] & 3u, 2);
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        code_put(&s, out, g_campaign.verdicts[i] & 3u, 2);
    for (i = 0; i < 8; ++i)
        code_put(&s, out, (u32)(stats[i] >> 4), 4);
    /* Carry the persistent campaign fields the reset would otherwise drop. */
    code_put(&s, out, g_campaign.mode & 3u, 2);
    code_put(&s, out, g_campaign.rookie_injured & 1u, 1);
    code_put(&s, out, g_campaign.cflags & 0x1Fu, 5);
    if (CODE_PAD_BITS) code_put(&s, out, 0u, CODE_PAD_BITS);  /* 5-bit align */
    code_put(&s, out, s.cs, 6);          /* checksum lands on a symbol boundary */
    out[CODE_CHARS] = 0;
}

int campaign_code_apply(const char *in)
{
    CodeStream s;
    u8 unlocked, results[CAMPAIGN_COUNT], verdicts[CAMPAIGN_COUNT], q[8], want;
    u8 mode, injured, cfl;
    int i, bad = FALSE;
    s.acc = 0; s.nbits = 0; s.pos = 0; s.cs = 0x2B;
    unlocked = (u8)code_get(&s, in, 4, &bad);
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        results[i] = (u8)code_get(&s, in, 2, &bad);
    for (i = 0; i < CAMPAIGN_COUNT; ++i)
        verdicts[i] = (u8)code_get(&s, in, 2, &bad);
    for (i = 0; i < 8; ++i)
        q[i] = (u8)code_get(&s, in, 4, &bad);
    mode    = (u8)code_get(&s, in, 2, &bad);
    injured = (u8)code_get(&s, in, 1, &bad);
    cfl     = (u8)code_get(&s, in, 5, &bad);
    if (CODE_PAD_BITS) (void)code_get(&s, in, CODE_PAD_BITS, &bad);  /* skip pad */
    want = s.cs;                          /* checksum of the decoded fields */
    if ((u8)code_get(&s, in, 6, &bad) != want || bad) return FALSE;
    if (unlocked < 1 || unlocked > CAMPAIGN_COUNT) return FALSE;

    /* Valid: rebuild the campaign from it. */
    campaign_reset();
    g_campaign.unlocked = unlocked;
    g_campaign.selected = (u8)(unlocked - 1);
    for (i = 0; i < CAMPAIGN_COUNT; ++i) {
        g_campaign.results[i] = results[i];
        g_campaign.verdicts[i] = verdicts[i];
    }
    {
        u8 *stats = &g_campaign.rookie.nerve;
        for (i = 0; i < 8; ++i)
            stats[i] = (u8)((q[i] << 4) | 0x08);   /* mid-bucket restore */
    }
    /* Restore the persistent fields the code carries (see campaign_code_make);
     * a code is never issued in INTERNAL AFFAIRS, so mode is always a coded one. */
    g_campaign.mode = (u8)(mode < DIFF_COUNT ? mode : DIFF_DETECTIVE);
    g_campaign.rookie_injured = injured;
    g_campaign.cflags = cfl;
    return TRUE;
}

/* ------------------------------------------------------------------------- *
 * Scripting.
 * ------------------------------------------------------------------------- */

void mission_events_step(void)
{
    u8 i;
    u16 seconds = (u16)(g_game.mission_clock / TICKS_PER_SEC);
    for (i = 0; i < g_game.hdr.event_count; ++i) {
        MissionEvent *e = &g_game.events[i];
        int trip = FALSE;
        if (e->fired) {
            continue;
        }
        switch (e->trigger) {
            case TRG_AT_TIME:      trip = (seconds >= e->when); break;
            case TRG_ON_ALARM:     trip = (g_game.alarm >= e->when); break;
            case TRG_ON_OBJECTIVE: {
                u8 j;
                for (j = 0; j < g_game.hdr.objective_count; ++j) {
                    if (g_game.objectives[j].type == e->when &&
                        g_game.objectives[j].state == 1) {
                        trip = TRUE;
                        break;
                    }
                }
                break;
            }
            case TRG_ON_FLAG:      trip = FALSE; /* STUB M4: global flags */ break;
            default: break;
        }
        if (trip) {
            mission_event_fire(i);
        }
    }
}

void mission_event_fire(u8 idx)
{
    MissionEvent *e;
    if (idx >= g_game.hdr.event_count) {
        return;
    }
    e = &g_game.events[idx];
    e->fired = 1;
    switch (e->action) {
        case ACT_RADIO_LINE:
            bw_radio(dlg_line(e->arg_a));    /* logged + typed on the wire */
            break;
        case ACT_CORRUPT_ARRIVE:
            if (g_game.corrupt_timer == 0) {
                /* Honour the scripted grace period: the compiler stores the
                 * 'after Ns' delay in arg_a (seconds); 0 means immediately. */
                g_game.corrupt_timer = (u16)(e->arg_a
                    ? (u16)e->arg_a * TICKS_PER_SEC : 1);
            }
            break;
        case ACT_UNLOCK_EVIDENCE: {
            Evidence *ev = evidence_get(e->arg_a);
            if (ev != NULL) {
                ev->tags &= (u16)~ETAG_LOCKED;   /* now on the board */
                bw_log("Bug audio is recording. Keep him talking.");
            }
            break;
        }
        case ACT_RAISE_ALARM:
            alarm_raise(e->arg_a);
            break;
        case ACT_SPAWN_ACTOR:
            /* STUB M4: spawn from a template at an entry point. */
            break;
        case ACT_SET_FLAG:
            /* STUB M4: set a global script flag. */
            break;
        case ACT_SWEEP:
            /* A bug-sweep of a room (arg_a) for arg_b seconds: any channel still
             * carrying there when it ends is burned unless taken dark first. */
            wire_sweep_begin(e->arg_a, (u16)e->arg_b);
            break;
        default:
            break;
    }
}

/* ------------------------------------------------------------------------- *
 * Objectives.
 * ------------------------------------------------------------------------- */

/*
 * resolve_notrace - settle any no-trace objective (OBJ_AVOID_ALARM) as the
 * agent leaves (doc 05, M03): a clean exit (the block never turned) certifies
 * it; a raised alarm is a trace the Firm re-papers over.  Optional by design -
 * a trace is a soft consequence, never a hard fail.
 */
static void resolve_notrace(void)
{
    u8 i;
    for (i = 0; i < g_game.hdr.objective_count; ++i) {
        Objective *o = &g_game.objectives[i];
        if (o->type != OBJ_AVOID_ALARM || o->state != 0) {
            continue;
        }
        if (g_game.flags & GF_TRACE_LEFT) {
            o->state = 2;                      /* trace left: they will know */
            bw_log("You left a trace. They'll re-paper the whole file.");
        } else {
            o->state = 1;
            bw_log("Clean. Nothing moved, nobody the wiser.");
        }
    }
}

void objective_complete(u8 type, u8 param)
{
    u8 i;
    for (i = 0; i < g_game.hdr.objective_count; ++i) {
        Objective *o = &g_game.objectives[i];
        if (o->state != 0 || o->type != type) {
            continue;
        }
        if (o->param_a == ID_NONE || o->param_a == param || type == OBJ_EXTRACT) {
            o->state = 1;
            audio_sfx(SFX_OBJECTIVE);          /* the motif: one box ticked */
            bw_log("Objective complete.");
            if (type == OBJ_EXTRACT) {
                resolve_notrace();             /* the no-trace beat settles on exit */
            }
            return;
        }
    }
}

void objective_fail(u8 type, u8 param)
{
    u8 i;
    for (i = 0; i < g_game.hdr.objective_count; ++i) {
        Objective *o = &g_game.objectives[i];
        if (o->state != 0 || o->type != type) {
            continue;
        }
        if (o->param_a == ID_NONE || o->param_a == param) {
            o->state = 2;
            bw_log("Objective failed.");
            return;
        }
    }
}

int mission_objectives_done(int required_only)
{
    u8 i;
    for (i = 0; i < g_game.hdr.objective_count; ++i) {
        Objective *o = &g_game.objectives[i];
        if (required_only && !(o->flags & OF_REQUIRED)) {
            continue;
        }
        if (o->state != 1) {
            return FALSE;
        }
    }
    return TRUE;
}
