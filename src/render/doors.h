/*
 * Survive Royale - door leaves (M13b). Doors move, so they are not baked into
 * the chunk meshes: every frame the leaves within DOORS_DRAW_DIST_M are built
 * as small boxes (camera-relative, MAP_POS_UNITS) into a ring of 3 VBOs and
 * drawn in ONE draw with the terrain's world program (no extra shader).
 */
#ifndef SR_DOORS_H
#define SR_DOORS_H

#include <GLES2/gl2.h>

#include "core/mat4.h"
#include "render/gl_util.h"
#include "render/terrain.h"
#include "world/map.h"

#define DOORS_MAX_DRAWN    40
#define DOORS_DRAW_DIST_M  60.0f

typedef struct DoorsGL {
    int    ready;
    GLuint vbo[3], ibo;
    int    ring;
    int    last_drawn;
} DoorsGL;

int  doors_gl_init(DoorsGL *d);
void doors_gl_lost(DoorsGL *d);
void doors_gl_shutdown(DoorsGL *d);

/* angles: per door, degrees (0 closed .. 90 open). */
void doors_render(DoorsGL *d, const TerrainGL *t, const World *w, const float *angles, const Mat4 *vp,
                  const float cam[3], RenderCounters *rc);

#endif /* SR_DOORS_H */
