/*
 * Survive Royale - terrain renderer (PLAN.md 4.3). Draws baked chunk meshes
 * from map.bin with the P0 world shader: one static VBO + IBO for the whole
 * map, per-draw attribute offsets (no base-vertex in ES 2.0), camera-relative
 * MVP per chunk, per-vertex fog.
 *
 * M6: picks the TERRAIN_MAX_DRAWS nearest chunks within the view distance
 * (no frustum culling yet: M7), LOD0 within TERRAIN_LOD0_DIST. Face culling
 * is off for terrain so the skirts work from either side.
 */
#ifndef SR_TERRAIN_H
#define SR_TERRAIN_H

#include <GLES2/gl2.h>
#include <android/asset_manager.h>

#include "render/gl_util.h"
#include "world/map.h"

typedef struct TerrainView {
    float cam[3];                /* metres, world space */
    float yaw_deg, pitch_deg, fov_deg;
    float view_dist, lod0_dist;
    int   max_draws;
} TerrainView;

typedef struct TerrainStats {
    int draws, lod0, tris;
} TerrainStats;

typedef struct TerrainGL {
    int    ready;
    GLuint prog;
    GLint  u_mvp, u_cam, u_fog, u_uv, u_fogcol;
    GLuint vbo, ibo;
    uint32_t upload_bytes;
    float  upload_ms;
    TerrainStats last;
} TerrainGL;

/* Uploads from the World's acquired geometry (reacquires the asset if
 * needed) and releases the mapping afterwards. */
int  terrain_gl_init(TerrainGL *t, World *w, AAssetManager *am);
void terrain_gl_lost(TerrainGL *t);

/* Clears colour + depth and draws the terrain. tex: any bound-able texture
 * (M6 meshes have detail weight 0..255; M8 brings the real detail texture). */
void terrain_render(TerrainGL *t, const World *w, const TerrainView *v, int32_t width, int32_t height,
                    GLuint tex, RenderCounters *rc);

#endif /* SR_TERRAIN_H */
