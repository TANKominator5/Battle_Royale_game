/*
 * Survive Royale - terrain renderer (PLAN.md 4.3/4.4). Draws baked chunk
 * meshes from map.bin with the P0 world shader: one static VBO + IBO for the
 * whole map, per-draw attribute offsets (no base-vertex in ES 2.0),
 * camera-relative MVP per chunk, per-vertex fog to the sky's horizon colour.
 *
 * M7: chunk AABBs (baked min/max height incl. skirts) are frustum-culled in
 * camera-relative space and distance-culled at the far plane; the nearest
 * TERRAIN_MAX_DRAWS survivors are drawn front to back. LOD per chunk with
 * hysteresis (LOD0 within TERRAIN_LOD0_M - TERRAIN_LOD0_HYST_M, LOD1 beyond + it; M31: a smaller radius in the air).
 * Face culling stays off for terrain so skirts close LOD seams from any side.
 */
#ifndef SR_TERRAIN_H
#define SR_TERRAIN_H

#include <GLES2/gl2.h>
#include <android/asset_manager.h>

#include "core/mat4.h"
#include "render/gl_util.h"
#include "render/props_mesh.h"
#include "world/map.h"

typedef struct TerrainView {
    float cam[3];                /* metres, world space */
    Mat4  vp;                    /* projection * rotation-only view */
    float view_dist;
    int   max_draws;
    int   tri_budget;            /* ground: reserve room for the minimum visible actor cost */
    float lod0_m;                /* M31: full-detail radius (0 = TERRAIN_LOD0_M); smaller in the air */
} TerrainView;

typedef struct TerrainStats {
    int draws, lod0, tris;
    int reduced;                 /* actor reserve forced a lower chunk LOD */
    int in_range;                /* chunks within view distance */
    int visible;                 /* ... that passed the frustum test */
    int capped;                  /* visible chunks dropped by max_draws (pop-in risk) */
} TerrainStats;

typedef struct TerrainGL {
    int    ready;
    GLuint prog;
    GLint  u_mvp, u_cam, u_fog, u_uv, u_fogcol;
    GLuint vbo, ibo;
    GLuint apron_vbo, apron_ibo;  /* sea beyond the map edge (M10), one draw */
    GLsizei apron_icount;
    int    apron_drawn;          /* last frame */
    uint32_t upload_bytes;
    float  upload_ms;
    uint8_t lod_state[MAP_CHUNK_COUNT * MAP_CHUNK_COUNT];   /* current LOD per chunk (hysteresis) */
    TerrainStats last;
    int    capped_frames;        /* frames where the cap dropped a visible chunk (since reset) */
    int    max_visible;
} TerrainGL;

/* Uploads from the World's acquired geometry (reacquires the asset if
 * needed) and releases the mapping afterwards. */
int  terrain_gl_init(TerrainGL *t, World *w, AAssetManager *am);
void terrain_gl_lost(TerrainGL *t);

/* Clears colour + depth (to the fog colour) and draws the visible terrain.
 * tex: bound as the detail texture (weight 0 until M8). */
void terrain_render(TerrainGL *t, const World *w, const TerrainView *v, int32_t width, int32_t height,
                    GLuint tex, RenderCounters *rc);

/* Draws a baked props mesh (PROPS_MESH_UNITS per metre, origin at the feet,
 * facing -Z) with the terrain's world program: depth-tested, back faces
 * culled, fogged like the terrain. Call after terrain_render. */
void terrain_draw_mesh(const TerrainGL *t, const PropsMesh *m, const Mat4 *vp, const float cam[3],
                       const float pos[3], float yaw_deg, RenderCounters *rc);

#endif /* SR_TERRAIN_H */
