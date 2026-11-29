/* Survive Royale - frame rendering (see frame.h). */
#include "render/frame.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "config.h"

#define C8(v) ((float)(v) / 255.0f)

static void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, int r, int g, int b)
{
    glScissor(x, y, w, h);
    glClearColor(C8(r), C8(g), C8(b), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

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
    fill_rect(0, 0, w, ground_h, 0x6F, 0x7B, 0x3F);

    /* 3. Pacing bar, interpolated between the last two sim states. Width is
     *    fixed in render pixels, so lower resolutions look chunkier. */
    const float x = g->bar_x_prev + (g->bar_x - g->bar_x_prev) * alpha;
    fill_rect((int32_t)(x * (float)w), 0, M1_BAR_WIDTH_PX, h, 0xE8, 0xE4, 0xD8);

    glDisable(GL_SCISSOR_TEST);
}

void render_end_frame(const GlCaps *caps)
{
    if (caps->discard_framebuffer) {
        static const GLenum attachments[2] = { GL_DEPTH_EXT, GL_STENCIL_EXT };
        caps->discard_framebuffer(GL_FRAMEBUFFER, 2, attachments);
    }
}
