/*
 * tilemap.c - Tile map, collision, line of sight, fog, and room graph.
 *
 * PORTABLE.  Implemented for real (no stubs) because every other system leans
 * on it and the host tests cover LOS and the room-graph step.  Pathing is the
 * cheap room-graph BFS, never open A* (TDD sections 10.1, 13.3).
 */
#include "tilemap.h"
#include "door.h"
#include "renderer.h"     /* render_radar_invalidate on first-time reveals */

/* Sight blockers are static. Keep the previous footprint so standing still
 * costs no ray casts, and a remote SHADOW reveal cannot leave live islands. */
static int s_eye_x, s_eye_y, s_eye_radius = -1;

void tilemap_init(void)
{
    s_eye_radius = -1;
    g_game.map_w = 0;
    g_game.map_h = 0;
    g_game.cam_tx = 0;
    g_game.cam_ty = 0;
    g_game.cam_ox = 0;
    g_game.cam_oy = 0;
}

void tilemap_set(MapCell *cells, u8 w, u8 h)
{
    /* Clamp to the backing grid: every cell lookup indexes g_game.map as
     * ty*map_w+tx against a fixed MAP_MAX_CELLS array, so a larger size here
     * is an out-of-bounds read (and, on load, an out-of-bounds write). */
    if (w > MAP_MAX_W) w = MAP_MAX_W;
    if (h > MAP_MAX_H) h = MAP_MAX_H;
    s_eye_radius = -1;
    g_game.map = cells;
    g_game.map_w = w;
    g_game.map_h = h;
}

MapCell *tilemap_cell(int tx, int ty)
{
    if (tx < 0 || ty < 0 || tx >= g_game.map_w || ty >= g_game.map_h) {
        return NULL;
    }
    return &g_game.map[ty * g_game.map_w + tx];
}

int tile_is_solid(int tx, int ty)
{
    MapCell *c = tilemap_cell(tx, ty);
    if (c == NULL) {
        return TRUE;               /* off-map counts as solid */
    }
    if (c->flags & TF_SOLID) {
        return TRUE;
    }
    /* A door tile is passable unless the door table says it is locked or
     * wedged (door.c); the map stays plain terrain. */
    if ((c->flags & TF_DOOR) && door_blocks(tx, ty)) {
        return TRUE;
    }
    return FALSE;
}

int tile_blocks_sight(int tx, int ty)
{
    MapCell *c = tilemap_cell(tx, ty);
    if (c == NULL) {
        return TRUE;
    }
    if (c->flags & TF_SOLID) {
        return TRUE;
    }
    if (c->flags & TF_COVER) {
        return TRUE;               /* crates / shelving break sight */
    }
    if (c->flags & TF_DOOR) {
        /* A closed door blocks sight; we treat doors as sight-blocking unless
         * an actor has opened them (door-open state lives in script_flags on
         * the controlling actor in the full build). */
        return TRUE;
    }
    return FALSE;
}

int tilemap_los(int ax, int ay, int bx, int by)
{
    /* Integer Bresenham; test interior cells only (endpoints are the looker
     * and the target, which are allowed to be on cover/door tiles). */
    int dx =  BW_ABS(bx - ax);
    int dy = -BW_ABS(by - ay);
    int sx = ax < bx ? 1 : -1;
    int sy = ay < by ? 1 : -1;
    int err = dx + dy;
    int x = ax, y = ay;

    for (;;) {
        if (x == bx && y == by) {
            return TRUE;           /* reached target with clear path */
        }
        if (!(x == ax && y == ay)) {
            if (tile_blocks_sight(x, y)) {
                return FALSE;
            }
        }
        {
            int e2 = err * 2;
            if (e2 >= dy) { err += dy; x += sx; }
            if (e2 <= dx) { err += dx; y += sy; }
        }
    }
}

void tilemap_reveal(int cx, int cy, int radius)
{
    int x, y;
    if (s_eye_radius == radius && cx == s_eye_x && cy == s_eye_y) return;
    for (y = s_eye_y - s_eye_radius; y <= s_eye_y + s_eye_radius; ++y) {
        for (x = s_eye_x - s_eye_radius; x <= s_eye_x + s_eye_radius; ++x) {
            MapCell *c = tilemap_cell(x, y);
            if (c != NULL && c->fog == FOG_LIVE) c->fog = FOG_DIM;
        }
    }
    s_eye_x = cx;
    s_eye_y = cy;
    s_eye_radius = radius;
    /* Pass 2: light cells within the radius that have clear LOS to (cx,cy). */
    for (y = cy - radius; y <= cy + radius; ++y) {
        for (x = cx - radius; x <= cx + radius; ++x) {
            MapCell *c = tilemap_cell(x, y);
            if (c == NULL) {
                continue;
            }
            if (bw_dist2(x, y, cx, cy) > radius * radius) {
                continue;          /* round the corners of the window */
            }
            if (tilemap_los(cx, cy, x, y)) {
                if (c->fog == FOG_UNSEEN) {
                    render_radar_invalidate();   /* new ground on the radar */
                }
                c->fog = FOG_LIVE;
            }
        }
    }
}

void camera_center_on(int tx, int ty)
{
    int nx = tx - VIEW_TILES_W / 2;
    int ny = ty - VIEW_TILES_H / 2;
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    g_game.cam_tx = (u8)nx;
    g_game.cam_ty = (u8)ny;
    camera_clamp();
}

void camera_clamp(void)
{
    int max_tx = g_game.map_w - VIEW_TILES_W;
    int max_ty = g_game.map_h - VIEW_TILES_H;
    if (max_tx < 0) max_tx = 0;
    if (max_ty < 0) max_ty = 0;
    if (g_game.cam_tx > max_tx) g_game.cam_tx = (u8)max_tx;
    if (g_game.cam_ty > max_ty) g_game.cam_ty = (u8)max_ty;
}

void room_graph_build(void)
{
    /* The on-disk map already tags each cell with its room id and the loader
     * fills rooms[].neighbours.  This hook exists so a future build can derive
     * adjacency from door tiles instead of trusting the data; for now it
     * validates that neighbour ids are in range. */
    u8 r, n;
    for (r = 0; r < MAX_ROOMS; ++r) {
        Room *room = &g_game.rooms[r];
        if (room->neighbour_count > 6) {
            room->neighbour_count = 6;
        }
        for (n = 0; n < room->neighbour_count; ++n) {
            if (room->neighbours[n] >= MAX_ROOMS) {
                room->neighbours[n] = ID_NONE;
            }
        }
    }
}

u8 room_at(int tx, int ty)
{
    MapCell *c = tilemap_cell(tx, ty);
    return c ? c->room : ID_NONE;
}

/* Find the doorway that links room 'a' to room 'b': a TF_DOOR tile on a's
 * edge whose far side lies in b.  The room graph knows rooms are connected;
 * this is where the agent must actually WALK to get between them.  Scans only
 * a's bounding box plus a one-tile border, so it is cheap enough to run on a
 * room change.  Returns TRUE and fills (tx,ty) if a link was found. */
int room_link_tile(u8 a, u8 b, u8 *tx, u8 *ty)
{
    Room *ra;
    int x, y, x0, y0, x1, y1;
    if (a >= MAX_ROOMS || b >= MAX_ROOMS || tx == NULL || ty == NULL) {
        return FALSE;
    }
    ra = &g_game.rooms[a];
    x0 = (int)ra->x - 1;  y0 = (int)ra->y - 1;
    x1 = (int)ra->x + (int)ra->w;  y1 = (int)ra->y + (int)ra->h;
    for (y = y0; y <= y1; ++y) {
        for (x = x0; x <= x1; ++x) {
            MapCell *c = tilemap_cell(x, y);
            if (c == NULL || !(c->flags & TF_DOOR)) continue;
            /* A door sits between two rooms: accept it when one of its four
             * neighbours is in b (and it is on a's edge or inside a). */
            if (room_at(x + 1, y) == b || room_at(x - 1, y) == b ||
                room_at(x, y + 1) == b || room_at(x, y - 1) == b ||
                c->room == b) {
                *tx = (u8)x; *ty = (u8)y;
                return TRUE;
            }
        }
    }
    return FALSE;
}

u8 room_path_first(u8 from_room, u8 to_room)
{
    /* Breadth-first search over the <=32-node room graph.  Returns the id of
     * the first room to step into on a shortest route, or ID_NONE.  This is
     * the entire "pathfinding" budget for the game. */
    u8 queue[MAX_ROOMS];
    u8 came_from[MAX_ROOMS];
    u8 visited[MAX_ROOMS];
    u8 head = 0, tail = 0;
    u8 i;

    if (from_room >= MAX_ROOMS || to_room >= MAX_ROOMS) {
        return ID_NONE;
    }
    if (from_room == to_room) {
        return from_room;
    }
    for (i = 0; i < MAX_ROOMS; ++i) {
        visited[i] = FALSE;
        came_from[i] = ID_NONE;
    }

    visited[from_room] = TRUE;
    queue[tail++] = from_room;

    while (head != tail) {
        u8 cur = queue[head++];
        Room *room = &g_game.rooms[cur];
        u8 n;
        for (n = 0; n < room->neighbour_count; ++n) {
            u8 nb = room->neighbours[n];
            if (nb >= MAX_ROOMS || visited[nb]) {
                continue;
            }
            visited[nb] = TRUE;
            came_from[nb] = cur;
            if (nb == to_room) {
                /* Walk the chain back to the room adjacent to 'from_room'. */
                u8 step = nb;
                while (came_from[step] != from_room) {
                    step = came_from[step];
                    if (step == ID_NONE) {
                        return ID_NONE;   /* defensive: broken chain */
                    }
                }
                return step;
            }
            queue[tail++] = nb;
        }
    }
    return ID_NONE;               /* unreachable */
}
