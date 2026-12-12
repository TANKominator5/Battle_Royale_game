/*
 * Survive Royale - weapon visuals (M22): the gun in the soldier's hands (its
 * own model from shared/weapon_shapes.h, plus the fitted sight), muzzle flash,
 * tracers and impact puffs.
 *
 * Programs (budget 4): the held gun is lit boxes through the world program
 * (like the loot); flash and tracers are vertex-coloured quads through the
 * unlit program with blending (allowed for flash and tracer only, AGENTS.md
 * rule 5); impact puffs are opaque. One dynamic VBO, at most 3 draws.
 * Effects live in fixed rings (tracers 32, puffs 16); no allocation.
 */
#ifndef SR_FX_H
#define SR_FX_H

#include <GLES2/gl2.h>
#include <stdint.h>

#include "core/mat4.h"
#include "render/gl_util.h"
#include "render/sky.h"
#include "render/terrain.h"

#define FX_TRACERS  32
#define FX_PUFFS    16

typedef struct FxTracer { float a[3], b[3]; float t, len; } FxTracer;
typedef struct FxPuff   { float p[3]; float t; uint8_t r, g, b; } FxPuff;

typedef struct FxGL {
    int      ready;
    GLuint   vbo, ibo;
    /* effects (CPU, survive a lost context) */
    FxTracer tracer[FX_TRACERS];
    FxPuff   puff[FX_PUFFS];
    int      tracer_next, puff_next;
    float    flash_t;
    uint32_t rng;
    /* the gun in hand this frame */
    int      held_item, held_scope;
    float    held_bone[12];       /* rifle part: rest pose -> posed, model units */
    float    held_pos[3], held_yaw;
    float    reload_u;            /* user after milestone 3: reload progress (0 = none) ... */
    int      reload_shells;       /* ... shell by shell (shotguns) */
    float    lhand_bone[12];      /* ... the left forearm part: the magazine / shell in the left hand */
    float    muzzle[3], muzzle_dir[3];   /* world, from the last frame the gun was drawn */
    int      muzzle_ok;
    int      last_draws, last_tris;
} FxGL;

int  fx_gl_init(FxGL *f);
void fx_gl_lost(FxGL *f);
void fx_gl_shutdown(FxGL *f);

/* A shot: tracer from the muzzle to `to`; hit != 0 leaves a puff (surface:
 * 1 terrain dust, 2 wall / rock / wood). Also starts the muzzle flash. */
void fx_shot(FxGL *f, const float from[3], const float to[3], int hit, int surface);
void fx_flash(FxGL *f);
/* The gun to draw in the hand this frame (weapon_item 0 = none). */
void fx_set_held(FxGL *f, int weapon_item, int scope_item, const float bone[12], const float pos[3], float yaw_deg);
/* Reload progress 0..1 (0 = none) and the left forearm bone: the magazine leaves the gun for the left hand. */
void fx_set_reload(FxGL *f, float u, int shells, const float lbone[12]);
void fx_update(FxGL *f, float dt);
/* M27: a new match: no tracers, puffs or flash left over. */
void fx_clear(FxGL *f);
/* Muzzle point in the world (from the held gun pose); 0 if no gun is drawn. */
int  fx_muzzle(const FxGL *f, float out[3]);
/* vp: projection * rotation-only view (camera-relative, like the actors). */
void fx_render(FxGL *f, const TerrainGL *t, const SkyGL *s, const Mat4 *vp, const float cam[3], int draw_held,
               RenderCounters *rc);

#endif /* SR_FX_H */
