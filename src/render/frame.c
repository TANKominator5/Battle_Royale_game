/* Survive Royale - frame rendering (see frame.h). */
#include "render/frame.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "config.h"

#define C8(v) ((float)(v) / 255.0f)

void render_frame(const GameState *g, float alpha, int32_t w, int32_t h, Batch *b)
{
    glViewport(0, 0, w, h);

    /* 1. Unscissored full clear of every buffer: on a tiler this avoids
     *    reloading the previous frame from memory. Fog colour #B8C2C4. */
    glDisable(GL_SCISSOR_TEST);
    glClearColor(C8(0xB8), C8(0xC2), C8(0xC4), 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    /* 2. Grass below a horizon that moves with camera pitch. */
    const float deg_px = (float)h / 90.0f;                     /* ~90 deg vertical span */
    float horizon = M1_HORIZON_FRAC * (float)h + g->pitch_deg * deg_px;
    if (horizon < 0.0f) horizon = 0.0f;
    if (horizon > (float)h) horizon = (float)h;
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, w, (int32_t)((float)h - horizon));         /* GL origin bottom-left */
    glClearColor(C8(0x6F), C8(0x7B), C8(0x3F), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);

    batch_set_canvas(b, (float)w, (float)h);

    /* 3. "Trees": posts every 360/N degrees, placed by camera yaw. */
    const float px_per_deg = (float)w / M3_FOV_DEG;
    const float tw = (float)w * 0.018f, th = (float)h * 0.22f;
    for (int i = 0; i < M3_TREE_COUNT; ++i) {
        float rel = (float)i * (360.0f / M3_TREE_COUNT) - g->yaw_deg;
        while (rel > 180.0f) rel -= 360.0f;
        while (rel < -180.0f) rel += 360.0f;
        if (rel < -M3_FOV_DEG * 0.6f || rel > M3_FOV_DEG * 0.6f) continue;
        const float x = (float)w * 0.5f + rel * px_per_deg;
        const uint32_t col = (i == 0) ? 0xA5532FFFu : 0x3E5A2AFFu;   /* post 0 = "north" */
        batch_rect(b, x - tw * 0.5f, horizon - th, tw, th, col);
    }

    /* 4. Joystick marker, interpolated; orange while FIRE is held, bigger on jump. */
    const float kx = (float)w / DISPLAY_REF_W, ky = (float)h / DISPLAY_REF_H;
    const float mx = (g->px_prev + (g->px - g->px_prev) * alpha) * kx;
    const float my = (g->py_prev + (g->py - g->py_prev) * alpha) * ky;
    const float ms = (g->jump_t > 0.0f ? 34.0f : 22.0f) * kx;
    batch_rect(b, mx - ms * 0.5f, my - ms * 0.5f, ms, ms, g->firing ? 0xFF9A3CFFu : 0x202326FFu);

    /* 5. Pacing bar (width fixed in render pixels: chunkier at low res). */
    const float bx = (g->bar_x_prev + (g->bar_x - g->bar_x_prev) * alpha) * (float)w;
    batch_rect(b, bx, 0.0f, (float)M1_BAR_WIDTH_PX, (float)h, 0xE8E4D8FFu);
}

void render_end_frame(const GlCaps *caps)
{
    if (caps->discard_framebuffer) {
        static const GLenum attachments[2] = { GL_DEPTH_EXT, GL_STENCIL_EXT };
        caps->discard_framebuffer(GL_FRAMEBUFFER, 2, attachments);
    }
}
