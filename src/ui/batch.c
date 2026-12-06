/* Survive Royale - 2D quad batcher (see batch.h). */
#include "ui/batch.h"

#include <stddef.h>
#include <string.h>

#include "platform/log.h"
#include "ui/font.h"

#define VBO_BYTES ((GLsizeiptr)(BATCH_MAX_QUADS * 4 * sizeof(UiVertex)))

_Static_assert(sizeof(UiVertex) == 12, "UiVertex must stay 12 bytes");
_Static_assert(BATCH_MAX_QUADS * 4 <= 65536, "16-bit indices");

static uint16_t to_unorm16(float t)
{
    if (t <= 0.0f) return 0;
    if (t >= 1.0f) return 65535;
    return (uint16_t)(t * 65535.0f + 0.5f);
}

static int16_t to_q4(float v)
{
    float q = v * 4.0f;
    if (q > 32767.0f) q = 32767.0f;
    if (q < -32768.0f) q = -32768.0f;
    return (int16_t)(q < 0.0f ? q - 0.5f : q + 0.5f);
}

int batch_gl_init(Batch *b, GLuint prog, GLuint tex, int tex_w, int tex_h, float white_u, float white_v)
{
    static uint16_t indices[BATCH_MAX_QUADS * 6];   /* static: built once, no heap */
    for (uint32_t q = 0; q < BATCH_MAX_QUADS; ++q) {
        const uint16_t v = (uint16_t)(q * 4);
        uint16_t *i = &indices[q * 6];
        i[0] = v; i[1] = (uint16_t)(v + 2); i[2] = (uint16_t)(v + 1);
        i[3] = (uint16_t)(v + 1); i[4] = (uint16_t)(v + 2); i[5] = (uint16_t)(v + 3);
    }

    b->prog = prog;
    b->tex = tex;
    b->tex_w = (float)tex_w;
    b->tex_h = (float)tex_h;
    b->white_u = to_unorm16(white_u / (float)tex_w);
    b->white_v = to_unorm16(white_v / (float)tex_h);
    b->loc_xform = glGetUniformLocation(prog, "u_xform");
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "u_tex"), 0);

    glGenBuffers(DYN_RING, b->vbo);
    for (int i = 0; i < DYN_RING; ++i) {
        glBindBuffer(GL_ARRAY_BUFFER, b->vbo[i]);
        glBufferData(GL_ARRAY_BUFFER, VBO_BYTES, NULL, GL_DYNAMIC_DRAW);
    }
    glGenBuffers(1, &b->ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sizeof indices, indices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    b->ring = 0;
    b->ring_used = 0;
    b->quads = 0;
    b->canvas_w = (float)DISPLAY_REF_W;
    b->canvas_h = (float)DISPLAY_REF_H;
    b->gl_ready = 1;
    LOGI("batch ready: %d quads/frame, %d x %ld-byte VBO ring, IBO %u bytes",
         BATCH_MAX_QUADS, DYN_RING, (long)VBO_BYTES, (unsigned)sizeof indices);
    return 1;
}

void batch_gl_lost(Batch *b)
{
    memset(b->vbo, 0, sizeof b->vbo);
    b->ibo = 0;
    b->gl_ready = 0;
}

void batch_gl_shutdown(Batch *b)
{
    if (b->gl_ready) {
        glDeleteBuffers(DYN_RING, b->vbo);
        glDeleteBuffers(1, &b->ibo);
    }
    batch_gl_lost(b);
}

void batch_frame_begin(Batch *b)
{
    b->ring = (b->ring + 1) % DYN_RING;
    b->ring_used = 0;
    b->quads = 0;
}

void batch_set_canvas(Batch *b, float w, float h)
{
    if (w == b->canvas_w && h == b->canvas_h) return;
    if (b->quads) LOGW("batch_set_canvas with %u pending quads (flush first)", b->quads);
    b->canvas_w = w;
    b->canvas_h = h;
}

static void push_quad(Batch *b, float x0, float y0, float x1, float y1,
                      uint16_t u0, uint16_t v0, uint16_t u1, uint16_t v1, uint32_t rgba)
{
    const uint32_t used_quads = b->ring_used / (uint32_t)(4 * sizeof(UiVertex));
    if (b->quads + used_quads >= BATCH_MAX_QUADS) {
        b->dropped++;
        return;
    }
    UiVertex *v = &b->verts[b->quads * 4];
    const uint8_t r = (uint8_t)(rgba >> 24), g = (uint8_t)(rgba >> 16);
    const uint8_t bl = (uint8_t)(rgba >> 8), a = (uint8_t)rgba;
    const int16_t qx0 = to_q4(x0), qy0 = to_q4(y0), qx1 = to_q4(x1), qy1 = to_q4(y1);

    v[0] = (UiVertex){ qx0, qy0, u0, v0, r, g, bl, a };
    v[1] = (UiVertex){ qx1, qy0, u1, v0, r, g, bl, a };
    v[2] = (UiVertex){ qx0, qy1, u0, v1, r, g, bl, a };
    v[3] = (UiVertex){ qx1, qy1, u1, v1, r, g, bl, a };
    b->quads++;
}

void batch_quad4(Batch *b, const float x[4], const float y[4], const uint32_t rgba[4])
{
    const uint32_t used_quads = b->ring_used / (uint32_t)(4 * sizeof(UiVertex));
    if (b->quads + used_quads >= BATCH_MAX_QUADS) {
        b->dropped++;
        return;
    }
    UiVertex *v = &b->verts[b->quads * 4];
    for (int i = 0; i < 4; ++i) {
        const uint32_t c = rgba[i];
        v[i] = (UiVertex){ to_q4(x[i]), to_q4(y[i]), b->white_u, b->white_v,
                           (uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
    }
    b->quads++;
}

void batch_rect(Batch *b, float x, float y, float w, float h, uint32_t rgba)
{
    push_quad(b, x, y, x + w, y + h, b->white_u, b->white_v, b->white_u, b->white_v, rgba);
}

void batch_textured(Batch *b, float x, float y, float w, float h,
                    float tx0, float ty0, float tx1, float ty1, uint32_t rgba)
{
    push_quad(b, x, y, x + w, y + h,
              to_unorm16(tx0 / b->tex_w), to_unorm16(ty0 / b->tex_h),
              to_unorm16(tx1 / b->tex_w), to_unorm16(ty1 / b->tex_h), rgba);
}

void batch_shape(Batch *b, int shape, float cx, float cy, float radius, uint32_t rgba)
{
    float x0, y0, x1, y1;
    font_shape_rect(shape, &x0, &y0, &x1, &y1);
    /* The texture's shape spans SHAPE_SIZE with a 2 px margin; scale the quad
     * so the visible edge lands on `radius`. */
    const float half = radius * (SHAPE_SIZE * 0.5f) / (SHAPE_SIZE * 0.5f - 2.0f);
    batch_textured(b, cx - half, cy - half, 2.0f * half, 2.0f * half, x0, y0, x1, y1, rgba);
}

void batch_outline(Batch *b, float x, float y, float w, float h, float t, uint32_t rgba)
{
    batch_rect(b, x, y, w, t, rgba);
    batch_rect(b, x, y + h - t, w, t, rgba);
    batch_rect(b, x, y + t, t, h - 2.0f * t, rgba);
    batch_rect(b, x + w - t, y + t, t, h - 2.0f * t, rgba);
}

float batch_text_width(float scale, const char *text)
{
    return (float)strlen(text) * FONT_ADVANCE * scale;
}

float batch_text(Batch *b, float x, float y, float scale, uint32_t rgba, const char *text)
{
    for (const char *p = text; *p; ++p) {
        if (*p != ' ') {
            int x0, y0, x1, y1;
            font_glyph_rect(*p, &x0, &y0, &x1, &y1);
            batch_textured(b, x, y, FONT_GLYPH_W * scale, FONT_GLYPH_H * scale,
                           (float)x0, (float)y0, (float)x1, (float)y1, rgba);
        }
        x += FONT_ADVANCE * scale;
    }
    return x;
}

void batch_image(Batch *b, RenderCounters *rc, GLuint tex, int tw, int th, float x, float y, float w, float h,
                 float u0, float v0, float u1, float v1, uint32_t rgba)
{
    batch_flush(b, rc);
    const GLuint t0 = b->tex;
    const float w0 = b->tex_w, h0 = b->tex_h;
    b->tex = tex;
    b->tex_w = (float)tw;
    b->tex_h = (float)th;
    batch_textured(b, x, y, w, h, u0, v0, u1, v1, rgba);
    batch_flush(b, rc);
    b->tex = t0;
    b->tex_w = w0;
    b->tex_h = h0;
}

void batch_set_texture(Batch *b, GLuint tex, int tex_w, int tex_h, float white_u, float white_v)
{
    b->tex = tex;
    b->tex_w = (float)tex_w;
    b->tex_h = (float)tex_h;
    b->white_u = to_unorm16(white_u / (float)tex_w);
    b->white_v = to_unorm16(white_v / (float)tex_h);
}

float batch_hud_text(Batch *b, float x, float y, float cap, uint32_t rgba, const char *text)
{
    if (!b->hud_ready) return batch_text(b, x, y, cap / FONT_GLYPH_H, rgba, text);
    const float s = cap / (float)UI_FONT_CAP_PX;
    for (const char *p = text; *p; ++p) {
        int c = (unsigned char)*p - UI_GLYPH_FIRST;
        if (c < 0 || c >= UI_GLYPH_COUNT) c = '?' - UI_GLYPH_FIRST;
        const int16_t *g = b->hud[c];
        if (g[2] > 0)
            batch_textured(b, x + g[4] * s, y + g[5] * s, g[2] * s, g[3] * s, (float)g[0], (float)g[1],
                           (float)(g[0] + g[2]), (float)(g[1] + g[3]), rgba);
        x += g[6] * s;
    }
    return x;
}

void batch_icon(Batch *b, int i, float x, float y, float w, float h, uint32_t rgba)
{
    if (!b->hud_ready || i < 0 || i >= UI_ICON_COUNT) return;
    const int16_t *r = b->icon[i];
    const float s = w / (float)r[2] < h / (float)r[3] ? w / (float)r[2] : h / (float)r[3];
    const float iw = (float)r[2] * s, ih = (float)r[3] * s;
    batch_textured(b, x + (w - iw) * 0.5f, y + (h - ih) * 0.5f, iw, ih, (float)r[0], (float)r[1],
                   (float)(r[0] + r[2]), (float)(r[1] + r[3]), rgba);
}

float batch_hud_text_width(const Batch *b, float cap, const char *text)
{
    if (!b->hud_ready) return batch_text_width(cap / FONT_GLYPH_H, text);
    const float s = cap / (float)UI_FONT_CAP_PX;
    float w = 0.0f;
    for (const char *p = text; *p; ++p) {
        int c = (unsigned char)*p - UI_GLYPH_FIRST;
        if (c < 0 || c >= UI_GLYPH_COUNT) c = '?' - UI_GLYPH_FIRST;
        w += b->hud[c][6] * s;
    }
    return w;
}

void batch_flush(Batch *b, RenderCounters *rc)
{
    if (!b->gl_ready || b->quads == 0) return;

    const GLsizeiptr bytes = (GLsizeiptr)(b->quads * 4 * sizeof(UiVertex));
    const GLintptr offset = (GLintptr)b->ring_used;

    glBindBuffer(GL_ARRAY_BUFFER, b->vbo[b->ring]);
    glBufferSubData(GL_ARRAY_BUFFER, offset, bytes, b->verts);

    glUseProgram(b->prog);
    /* ndc = q4 * (2 / (4w), -2 / (4h)) + (-1, 1) */
    glUniform4f(b->loc_xform, 0.5f / b->canvas_w, -0.5f / b->canvas_h, -1.0f, 1.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, b->tex);

    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_UV);
    glEnableVertexAttribArray(ATTR_COLOR);
    const char *base = (const char *)(intptr_t)offset;
    glVertexAttribPointer(ATTR_POS, 2, GL_SHORT, GL_FALSE, sizeof(UiVertex), base + offsetof(UiVertex, x));
    glVertexAttribPointer(ATTR_UV, 2, GL_UNSIGNED_SHORT, GL_TRUE, sizeof(UiVertex), base + offsetof(UiVertex, u));
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(UiVertex), base + offsetof(UiVertex, r));

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b->ibo);
    glDrawElements(GL_TRIANGLES, (GLsizei)(b->quads * 6), GL_UNSIGNED_SHORT, 0);

    glDisable(GL_BLEND);
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_UV);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    if (rc) {
        rc->draws++;
        rc->tris += b->quads * 2;
    }
    b->ring_used += (uint32_t)bytes;
    b->quads = 0;
}
