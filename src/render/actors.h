/*
 * Survive Royale - soldier renderer (M15). Loads actors.bin (skeleton + three
 * detail levels) into static buffers and draws each soldier in ONE draw with
 * the P1 program: per-part 3x4 matrices from game/anim, gear tints, one fog
 * value per soldier. Program budget: UI, world, unlit, char = 4.
 */
#ifndef SR_ACTORS_H
#define SR_ACTORS_H

#include <GLES2/gl2.h>
#include <android/asset_manager.h>

#include "core/mat4.h"
#include "game/anim.h"
#include "render/gl_util.h"

typedef struct ActorLod {
    GLuint   vbo, ibo;
    GLsizei  icount;
} ActorLod;

typedef struct ActorsGL {
    int          ready;
    GLuint       prog;
    GLint        u_mvp, u_bone, u_tint, u_fog_amt, u_fog_col, u_cloth;
    ActorLod     lod[3];
    ActorLod     heli;              /* helicopter (M20) */
    int          heli_tris;
    ActorLod     chute;             /* parachute (M21) */
    int          chute_tris;
    AnimSkeleton skel;       /* survives context loss (copied from the file) */
    int          lod_tris[3];
} ActorsGL;

enum { ACTOR_SOLDIER = 0, ACTOR_HELI = 1, ACTOR_CHUTE = 2 };

/* One soldier (or the helicopter) to draw. */
typedef struct ActorDraw {
    int   mesh;              /* ACTOR_SOLDIER (LOD by distance) or ACTOR_HELI */
    float pos[3];            /* feet, world metres */
    float yaw_deg;           /* facing (game convention: 0 = -Z, clockwise) */
    float pitch_deg;         /* body tilt forward (freefall), degrees */
    int   two_sided;         /* no back-face culling (the parachute) */
    const float *bones;      /* ACT_PART_COUNT * 12 */
    const float *tint;       /* ACT_PART_COUNT * 4 */
    int   keep_detail;       /* the player: never lowered by the triangle governor */
} ActorDraw;

int  actors_gl_init(ActorsGL *a, AAssetManager *am);
void actors_gl_lost(ActorsGL *a);
void actors_gl_shutdown(ActorsGL *a);

/* Picks the detail level by distance; returns the triangles drawn. */
/* tri_budget: triangles the soldiers may use this frame (heavy views); other soldiers drop a level,
 * farthest first, until they fit (the player keeps the near model). <= 0: no limit. */
int  actors_render(ActorsGL *a, const ActorDraw *list, int n, const Mat4 *vp, const float cam[3], int tri_budget, GLuint detail, RenderCounters *rc);

/* Gear tint table: level 0..3 of helmet / vest / backpack (0 = not worn). */
void actors_gear_tint(float tint[ACT_PART_COUNT * 4], int helmet, int vest, int pack);

#endif /* SR_ACTORS_H */
