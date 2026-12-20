/*
 * Survive Royale - renderer: owns every GL object (programs, textures,
 * buffers) and their lifetime across context creation/loss/shutdown.
 *
 *   renderer_gl_init      after a context is created (or recreated)
 *   renderer_gl_lost      after EGL_CONTEXT_LOST: forget handles, no GL calls
 *   renderer_gl_shutdown  before the context is destroyed: delete objects
 */
#ifndef SR_RENDERER_H
#define SR_RENDERER_H

#include <GLES2/gl2.h>

#include "config.h"
#include "platform/gl_info.h"
#include "render/gl_util.h"
#include "render/actors.h"
#include "render/detail_tex.h"
#include "render/doors.h"
#include "render/fx.h"
#include "render/loot_markers.h"
#include "render/sky.h"
#include "render/terrain.h"
#include "ui/batch.h"
#if SR_DEV_TOOLS
#include "test/m4_scene.h"
#endif

typedef struct Renderer {
    int            ready;
    GLuint         prog_ui;
    GLuint         tex_ui;          /* font + white cell (M2); HUD icons later */
    Batch          batch;
    TerrainGL      terrain;         /* baked map terrain (M6) */
    SkyGL          sky;             /* sky dome (M7) */
    DetailTex      detail;          /* terrain detail texture from props.bin (M8) */
    ActorsGL       actors;          /* the soldier from actors.bin (M15) */
    DoorsGL        doors;           /* dynamic door leaves (M13b) */
    LootGL         loot;            /* loot on the ground (M16) */
    FxGL           fx;              /* gun in hand, flash, tracers, puffs (M22) */
    GLuint         tex_sight;       /* iron sights of the gun in hand (M22c, sights.bin; texture 3 of 3) */
    int            sight_loaded;    /* which gun's picture is in tex_sight (-1 none) */
    struct AAsset *sights_asset;    /* sights.bin, kept open (mapped, uncompressed in the APK) */
    const uint8_t *sights_index;    /* SIGHT_COUNT x (offset, size) into sights_runs, or NULL */
    const uint8_t *sights_runs;     /* run-length pictures (shared/sightsfile.h v5) */
#if SR_DEV_TOOLS
    M4Scene        m4;              /* calibration scene (M4) */
#endif
    RenderCounters counters;        /* current frame */
    RenderCounters last;            /* previous frame (for display) */
} Renderer;

#include <android/asset_manager.h>
int  renderer_gl_init(Renderer *r, const GlCaps *caps, AAssetManager *am);
void renderer_gl_lost(Renderer *r);

/* Terrain upload from the baked map; call after renderer_gl_init. */
int  renderer_terrain_init(Renderer *r, World *w, AAssetManager *am, const GlCaps *caps, int force_565);
void renderer_gl_shutdown(Renderer *r);

/* M22c: makes tex_sight hold weapon w's iron sights (uploads on a change). 0 if unavailable. */
int  renderer_sight_use(Renderer *r, int w);

void renderer_frame_begin(Renderer *r);
void renderer_frame_end(Renderer *r);

#endif /* SR_RENDERER_H */
