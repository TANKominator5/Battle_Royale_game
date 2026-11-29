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

static void draw_dev_indicators(const DevIndicators *d, int32_t w, int32_t h)
{
    (void)w;
    int32_t u = h / 24;                 /* square size, ~same physical size at any resolution */
    if (u < 4) u = 4;
    const int32_t gap = u / 3 + 1;
    const int32_t y = h - u - gap;      /* top row (GL origin bottom-left) */
    int32_t x = gap;

    fill_rect(0, y - gap, (u + gap) * 11 + gap, u + 2 * gap, 0x20, 0x22, 0x24);   /* backing strip */
    for (int i = 0; i < 5; ++i, x += u + gap) {
        if (i < d->res_level) fill_rect(x, y, u, u, 0xF0, 0xF0, 0xF0);
        else fill_rect(x, y, u, u, 0x50, 0x52, 0x55);
    }
    x += gap;
    if (d->pace_half) fill_rect(x, y, u, u, 0xE0, 0xA0, 0x30);
    else              fill_rect(x, y, u, u, 0x4C, 0xAF, 0x50);
    x += u + 2 * gap;
    for (int i = 0; i < 2; ++i, x += u + gap) {
        if (i < d->load_level) fill_rect(x, y, u, u, 0xD0, 0x30, 0x30);
        else fill_rect(x, y, u, u, 0x50, 0x52, 0x55);
    }
}

void render_frame(const GameState *g, float alpha, int32_t w, int32_t h, const DevIndicators *dev)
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
    /*    Width is fixed in render pixels, so lower resolutions show a visibly
     *    chunkier bar (resolution feedback). */
    const float x = g->bar_x_prev + (g->bar_x - g->bar_x_prev) * alpha;
    fill_rect((int32_t)(x * (float)w), 0, M1_BAR_WIDTH_PX, h, 0xE8, 0xE4, 0xD8);

    if (dev && dev->enabled) draw_dev_indicators(dev, w, h);

    glDisable(GL_SCISSOR_TEST);
}

void render_end_frame(const GlCaps *caps)
{
    if (caps->discard_framebuffer) {
        static const GLenum attachments[2] = { GL_DEPTH_EXT, GL_STENCIL_EXT };
        caps->discard_framebuffer(GL_FRAMEBUFFER, 2, attachments);
    }
}
