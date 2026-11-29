/* Survive Royale - GL helpers: program build, error polling, frame counters. */
#ifndef SR_GL_UTIL_H
#define SR_GL_UTIL_H

#include <GLES2/gl2.h>
#include <stdint.h>

/* Fixed attribute locations shared by every program (bound before link). */
enum { ATTR_POS = 0, ATTR_UV = 1, ATTR_COLOR = 2 };

/* Compiles + links; logs the info log and returns 0 on failure. */
GLuint gl_build_program(const char *name, const char *vs_src, const char *fs_src);

/* Drains glGetError, logging up to a few errors with a context label.
 * Returns the number of errors seen. Call sparingly (dev: once per second). */
int gl_check_errors(const char *where);

/* Per-frame GPU work counters (draw calls, triangles), reset every frame. */
typedef struct RenderCounters {
    uint32_t draws;
    uint32_t tris;
} RenderCounters;

#endif /* SR_GL_UTIL_H */
