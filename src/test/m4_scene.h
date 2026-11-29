/*
 * Survive Royale - M4 calibration test scene (dev builds only).
 *
 * A synthetic worst case built with the planned rendering paths:
 *   P0 world shader (12-byte packed vertex, camera-relative MVP per draw,
 *      per-vertex fog, one detail texture): terrain chunks (LOD0 16x16 quads,
 *      LOD1 8x8, both with skirts) + tree/rock clusters
 *   P1 character shader (per-part rotation + tint uniform arrays)
 *   P2 unlit sky dome at the far plane
 *   (P3 UI batch is drawn on top by the caller)
 * At load 100 %: 5 LOD0 + 17 LOD1 terrain, 24 object, 12 character draws
 * + sky = 59 draws (60 with the UI batch), ~12k triangles. Everything is
 * built at 2x and the load dial draws a prefix of each near-to-far list.
 *
 * Geometry and textures are generated at GL init: allowed only because this
 * is calibration code. The game proper loads baked data (AGENTS.md rule 2).
 */
#ifndef SR_M4_SCENE_H
#define SR_M4_SCENE_H

#include <GLES2/gl2.h>
#include <stdint.h>

#include "platform/gl_info.h"
#include "render/gl_util.h"

#define M4_MAX_LOD0    10
#define M4_MAX_CHUNKS  44
#define M4_MAX_OBJ     48
#define M4_MAX_CHAR    24

typedef struct M4Params {
    int load_pct;        /* 25..200: share of the draw lists rendered */
    int fill_layers;     /* extra full-screen textured layers (fill-rate test) */
    int use_etc1;        /* detail texture: ETC1 (1) or RGB565 (0) */
    int back_to_front;   /* 1 = worst-case draw order (defeats early-Z) */
    /* Player-driven camera (look-drag / joystick / ADS), set every frame. */
    float yaw_deg, pitch_deg;
    float cam_x, cam_z;  /* metres from the scene origin (kept within ~40 m) */
    float fov_deg;
} M4Params;

typedef struct M4Draw {
    float    ox, oy, oz;         /* world origin of the draw (metres) */
    float    scale;              /* metres per model unit */
    float    yaw;                /* model rotation (degrees) */
    float    dist;               /* distance from the camera, for sorting */
    uint32_t vbo_offset;         /* bytes into the class VBO */
    uint32_t ibo_offset;         /* bytes into the class IBO */
    uint32_t index_count;
} M4Draw;

typedef struct M4Scene {
    int    ready;
    GLuint prog_world, prog_char, prog_unlit;
    GLint  w_mvp, w_cam, w_fog, w_uv, w_fogcol;
    GLint  c_mvp, c_cam, c_fog, c_part, c_tint, c_fogcol;
    GLint  u_mvp, u_scale, u_sky;
    GLuint vbo[5], ibo[5];       /* terrain LOD0, terrain LOD1, objects, characters, sky+quad */
    GLuint tex_565, tex_etc1;

    M4Draw lod0[M4_MAX_LOD0];
    M4Draw lod1[M4_MAX_CHUNKS];
    M4Draw obj[M4_MAX_OBJ];
    M4Draw chr[M4_MAX_CHAR];
    uint32_t sky_index_count, quad_ibo_offset;
    float  cam_y;
} M4Scene;

int  m4_scene_gl_init(M4Scene *s, const GlCaps *caps);
void m4_scene_gl_lost(M4Scene *s);

/* Clears colour/depth, renders the 3D scene, leaves depth test + culling off
 * for the UI batch. Counts draws/tris into rc. */
void m4_scene_render(M4Scene *s, const M4Params *p, float t_s, int32_t w, int32_t h, RenderCounters *rc);

#endif /* SR_M4_SCENE_H */
