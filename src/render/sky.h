/*
 * Survive Royale - sky dome (PLAN.md 4.5): P2 unlit shader, vertex-colour
 * gradient fog-horizon -> #C9D2D6 -> #7FA0BF zenith with a warm glow around
 * the sun direction; a ring below the horizon in the fog colour so the map
 * edge and the far plane dissolve into the same colour the terrain fogs to.
 * Drawn LAST with depth = far (z = w) and LEQUAL: only uncovered pixels shade.
 *
 * The 80-vertex dome is built from a few constants at GL init (no randomness,
 * not map content); it moves into the baked props file with the other
 * non-map meshes once that pipeline exists.
 */
#ifndef SR_SKY_H
#define SR_SKY_H

#include <GLES2/gl2.h>

#include "core/mat4.h"
#include "render/gl_util.h"

typedef struct SkyGL {
    int    ready;
    GLuint prog, vbo, ibo;
    GLint  u_mvp, u_scale, u_sky;
    GLsizei index_count;
} SkyGL;

int  sky_gl_init(SkyGL *s);
void sky_gl_lost(SkyGL *s);

/* vp: projection * rotation-only view. */
void sky_render(const SkyGL *s, const Mat4 *vp, RenderCounters *rc);

#endif /* SR_SKY_H */
