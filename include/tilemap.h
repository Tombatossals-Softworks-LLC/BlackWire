/*
 * tilemap.h - Tile map, collision, line of sight, fog of war, room graph.
 *
 * PORTABLE.  No hardware access; compiles in both targets.  The map is a flat
 * MAP_MAX_W x MAP_MAX_H array of MapCell in slow RAM, pointed to by g_game.map.
 * Pathing uses the precomputed room graph (BFS over <=32 rooms), never open
 * A* (TDD sections 10.1 and 13.3).
 */
#ifndef BW_TILEMAP_H
#define BW_TILEMAP_H

#include "blackwire.h"

/* --- Setup --------------------------------------------------------------- */

/*
 * tilemap_init - reset the tilemap module (clears the camera and any cached
 * room-graph state).  Called at mission load before tilemap_set.
 */
void tilemap_init(void);

/*
 * tilemap_set - bind a loaded map: cells array plus tile dimensions.  The
 * pointer is stored in g_game.map; the array is owned by the mission loader.
 */
void tilemap_set(MapCell *cells, u8 w, u8 h);

/* --- Cell access --------------------------------------------------------- */

/*
 * tilemap_cell - return the cell at (tx,ty), or NULL if out of bounds.
 */
MapCell *tilemap_cell(int tx, int ty);

/*
 * tile_is_solid - TRUE if movement is blocked at (tx,ty) (wall, closed door,
 * or off-map).
 */
int tile_is_solid(int tx, int ty);

/*
 * tile_blocks_sight - TRUE if line of sight is blocked at (tx,ty).
 */
int tile_blocks_sight(int tx, int ty);

/* --- Line of sight & fog ------------------------------------------------- */

/*
 * tilemap_los - TRUE if an unobstructed straight line exists between tile A and
 * tile B (Bresenham walk, stops on the first sight-blocking tile).
 */
int tilemap_los(int ax, int ay, int bx, int by);

/*
 * tilemap_reveal - update fog around (cx,cy) out to 'radius' tiles: live tiles
 * become FOG_LIVE, previously-live tiles outside the radius decay to FOG_DIM.
 */
void tilemap_reveal(int cx, int cy, int radius);

/* --- Camera -------------------------------------------------------------- */

/*
 * camera_center_on - centre the MON 1 viewport on tile (tx,ty), then clamp to
 * the map bounds.
 */
void camera_center_on(int tx, int ty);

/*
 * camera_clamp - keep the camera's top-left within valid map range.
 */
void camera_clamp(void);

/* --- Room graph ---------------------------------------------------------- */

/*
 * room_graph_build - compute room adjacency from doors after a map loads.
 */
void room_graph_build(void);

/*
 * room_at - room id covering tile (tx,ty), or ID_NONE for exterior/off-map.
 */
u8 room_at(int tx, int ty);

/*
 * room_path_first - BFS the room graph from 'from_room' toward 'to_room' and
 * return the id of the first room to step into, or ID_NONE if unreachable.
 * This is the cheap substitute for open-grid pathfinding.
 */
u8 room_path_first(u8 from_room, u8 to_room);

/*
 * room_link_tile - the doorway tile linking room 'a' to room 'b' (a TF_DOOR
 * on a's edge whose far side is in b).  TRUE if found; (tx,ty) receive it.
 * This is what turns the room-graph route into somewhere to actually walk.
 */
int room_link_tile(u8 a, u8 b, u8 *tx, u8 *ty);

#endif /* BW_TILEMAP_H */
