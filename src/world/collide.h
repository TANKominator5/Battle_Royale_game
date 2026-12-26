/*
 * Survive Royale - collision queries on the baked colliders + terrain (M12).
 *
 * Characters are vertical cylinders (radius, feet .. feet + height) pushed
 * out of MOVE colliders found through the 31.25 m grid. Colliders whose top
 * is within COLL_STEP_M of the feet are stepped over.
 *
 * Rays: Amanatides-Woo DDA over a fine 7.8 m ray grid derived at load (each
 * collider tested once per query via a stamp) and a hierarchical terrain
 * march: 15.6 m blocks are skipped while the ray stays above the block's
 * highest sample; inside a block the step follows the ray's clearance above
 * the ground (safe for slopes up to COLL_RAY_MAX_SLOPE), then the crossing is
 * bisected.
 * No allocation; all scratch is fixed-size.
 */
#ifndef SR_COLLIDE_H
#define SR_COLLIDE_H

#include <stdint.h>

#include "world/map.h"

#define RAY_HIT_NONE      0
#define RAY_HIT_TERRAIN   1
#define RAY_HIT_COLLIDER  2

typedef struct RayHit {
    int      kind;               /* RAY_HIT_* */
    float    t;                  /* distance along the (unit) direction */
    float    pos[3], normal[3];
    int      collider;           /* index when kind == RAY_HIT_COLLIDER */
} RayHit;

enum ImpactSurface { IMPACT_NONE, IMPACT_DIRT, IMPACT_STONE, IMPACT_WOOD, IMPACT_METAL, IMPACT_CLOTH };
int impact_surface(const World *w, const RayHit *hit);

/* Nearest hit along a unit direction within max_t. flags: colliders with any
 * of these MAP_COLL_* flags are tested (0 = none); terrain: also test the
 * ground. Colliders containing the origin are ignored. Returns hit->kind. */
int  world_raycast(const World *w, const float o[3], const float d[3], float max_t, unsigned flags, int terrain,
                   RayHit *hit);

/* Highest walkable FLOOR top under (x, z) that is not above `limit`
 * (upper floors, stair steps). Returns -1e9 if there is none. */
float collide_floor_top(const World *w, float x, float z, float limit);

/* Roofs (baked SHOT | CAMERA boxes of a building). Flat roof slabs become
 * walkable floors at load (landing from the parachute, walking on them). */
void collider_mark_roof(Collider *c);
/* Gable roof surface under (x, z): returns 1 and its height plus the
 * horizontal downhill direction (dx, dz) - a falling player slides off. */
int  collide_gable_roof(const World *w, float x, float z, float *top, float *dx, float *dz);

/* Window vault (user after M21c, reworked after M31). A window is its baked
 * camera-only pane (MAP_COLL_CAMERA alone, owned by a building). Finds one
 * the character at feet (x, feet_y, z) facing yaw_deg can climb through:
 * sill within reach, opening tall and wide enough, the pane close ahead
 * (searched in every grid cell the reach touches), the way over the sill
 * free and room to stand on the floor or ground beyond. */
typedef struct WindowHit {
    float to[3];                 /* landing point: x, ground/floor height beyond, z */
    float sill, top;             /* opening bottom and top */
    float nx, nz;                /* unit direction of the climb (across the wall) */
    int   pane;                  /* collider index of the pane */
} WindowHit;
int  collide_find_window(const World *w, float x, float feet_y, float z, float yaw_deg, WindowHit *out);

/* Pushes a character cylinder out of MOVE colliders. Returns 1 if moved. */
int  collide_resolve(const World *w, float *x, float *z, float feet_y, float height, float radius);

/* Terrain block maxima and steepest gradients (WORLD_BLOCK_N^2 each) from a heightmap. */
void collide_block_max(const uint16_t *heights, float *out_max, float *out_slope);

/* Builds a grid for a collider list (tests / tools): fills first/count
 * (MAP_GRID_COUNT^2 each) and idx; returns the index count or -1 if idx_cap
 * is too small. */
int  collide_build_grid(const Collider *c, uint32_t n, uint16_t *first, uint16_t *count, uint16_t *idx,
                        uint32_t idx_cap);
/* Same for the fine ray grid (WORLD_RGRID_N^2 cells). Derived acceleration
 * data only: the colliders themselves are baked. With groups (coll_group[i]
 * = building index or -1), a building enters the grid once by its box
 * (entry 0x8000 | group) and a ray tests its pieces only when it enters that
 * box. coll_group may be NULL (every collider listed on its own). */
/* Splits each building group's colliders into runs with a joint box; returns the
 * number of blocks, or -1 if cap is too small. */
int  collide_build_ray_blocks(const Collider *c, const uint16_t *group_first, const uint16_t *group_count, int ngroups,
                              RayBlock *blk, uint16_t *blk_first, uint16_t *blk_count, uint32_t cap);
int  collide_build_ray_grid(const Collider *c, uint32_t n, const int16_t *coll_group, const float *group_box,
                            int ngroups, uint16_t *first, uint16_t *count, uint16_t *idx_scratch, RayEntry *ent,
                            uint32_t cap);

/* Fills the derived fields of a collider from its bounds. */
void collider_finish(Collider *c);

#endif /* SR_COLLIDE_H */
