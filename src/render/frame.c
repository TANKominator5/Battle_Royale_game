/* Survive Royale - frame rendering (see frame.h). */
#include "render/frame.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "config.h"

#define C8(v) ((float)(v) / 255.0f)

void render_frame(const GameState *g, float alpha, int32_t w, int32_t h)
{
    glViewport(0, 0, w, h);

    /* 1. Unscissored full clear of every buffer: on a tiler this avoids
     *    reloading the previous frame from memory. Fog colour #B8C2C4. */
    glDisable(GL_SCISSOR_TEST);
    glClearColor(C8(0xB8), C8(0xC2), C8(0xC4), 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    glEnable(GL_SCISSOR_TEST);

    /* 2. Grass band below the horizon (#6F7B3F). GL's origin is bottom-left. */
    const int32_t ground_h = (int32_t)((1.0f - M1_HORIZON_FRAC) * (float)h);
    glScissor(0, 0, w, ground_h);
    glClearColor(C8(0x6F), C8(0x7B), C8(0x3F), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 3. Pacing bar, interpolated between the last two sim states. Smooth
     *    motion = good pacing; stutter = missed vsyncs or uneven steps. */
    const float x = g->bar_x_prev + (g->bar_x - g->bar_x_prev) * alpha;
    int32_t bw = (int32_t)(M1_BAR_WIDTH_FRAC * (float)w);
    if (bw < 2) bw = 2;
    glScissor((int32_t)(x * (float)w), 0, bw, h);
    glClearColor(C8(0xE8), C8(0xE4), C8(0xD8), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glDisable(GL_SCISSOR_TEST);
}

void render_end_frame(const GlCaps *caps)
{
    if (caps->discard_framebuffer) {
        static const GLenum attachments[2] = { GL_DEPTH_EXT, GL_STENCIL_EXT };
        caps->discard_framebuffer(GL_FRAMEBUFFER, 2, attachments);
    }
}
