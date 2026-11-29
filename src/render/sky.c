/* Survive Royale - sky dome (see sky.h). */
#include "render/sky.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "platform/log.h"
#include "render/shaders.h"

#define SEG    16
#define RINGS  6
typedef struct SkyV { int16_t x, y, z, w; uint8_t r, g, b, a; } SkyV;

static uint8_t c8(float v) { return (uint8_t)(v < 0.0f ? 0 : (v > 255.0f ? 255 : v + 0.5f)); }

int sky_gl_init(SkyGL *s)
{
    memset(s, 0, sizeof *s);
    s->prog = gl_build_program("sky", k_unlit_vs, k_unlit_fs);
    if (!s->prog) return 0;
    s->u_mvp = glGetUniformLocation(s->prog, "u_mvp");
    s->u_scale = glGetUniformLocation(s->prog, "u_pos_scale");
    s->u_sky = glGetUniformLocation(s->prog, "u_sky");

    /* Elevation rings (degrees) and their base colours. */
    static const float elev[RINGS] = { -30.0f, 0.0f, 5.0f, 14.0f, 32.0f, 62.0f };
    static const float col[RINGS][3] = {
        { SKY_FOG_R, SKY_FOG_G, SKY_FOG_B }, { SKY_FOG_R, SKY_FOG_G, SKY_FOG_B },
        { 0xC9, 0xD2, 0xD6 }, { 0xB4, 0xC5, 0xD3 }, { 0x98, 0xB2, 0xCA }, { 0x84, 0xA4, 0xC2 } };
    const float sa = SUN_AZIMUTH_DEG * 3.14159265f / 180.0f, se = SUN_ELEVATION_DEG * 3.14159265f / 180.0f;
    const float sun[3] = { sinf(sa) * cosf(se), sinf(se), -cosf(sa) * cosf(se) };

    SkyV v[RINGS * SEG + 1];
    uint16_t idx[(RINGS - 1) * SEG * 6 + SEG * 3];
    int nv = 0, ni = 0;
    for (int r = 0; r < RINGS; ++r) {
        const float e = elev[r] * 3.14159265f / 180.0f;
        for (int k = 0; k < SEG; ++k) {
            const float a = (float)k * 6.2831853f / SEG;
            const float d[3] = { sinf(a) * cosf(e), sinf(e), -cosf(a) * cosf(e) };
            float glow = d[0] * sun[0] + d[1] * sun[1] + d[2] * sun[2];
            glow = glow > 0.0f ? glow * glow * glow * glow : 0.0f;          /* ^4 */
            if (r == 0) glow = 0.0f;                                       /* below horizon: pure fog */
            SkyV *o = &v[nv++];
            o->x = (int16_t)(d[0] * 16384.0f); o->y = (int16_t)(d[1] * 16384.0f); o->z = (int16_t)(d[2] * 16384.0f);
            o->w = 0;
            o->r = c8(col[r][0] + glow * 46.0f); o->g = c8(col[r][1] + glow * 36.0f); o->b = c8(col[r][2] + glow * 14.0f);
            o->a = 255;
        }
    }
    SkyV *apex = &v[nv++];
    apex->x = 0; apex->y = 16384; apex->z = 0; apex->w = 0;
    apex->r = 0x7F; apex->g = 0xA0; apex->b = 0xBF; apex->a = 255;
    for (int r = 0; r < RINGS - 1; ++r)
        for (int k = 0; k < SEG; ++k) {
            const uint16_t a = (uint16_t)(r * SEG + k), b = (uint16_t)(r * SEG + (k + 1) % SEG);
            idx[ni++] = a; idx[ni++] = b; idx[ni++] = (uint16_t)(a + SEG);
            idx[ni++] = b; idx[ni++] = (uint16_t)(b + SEG); idx[ni++] = (uint16_t)(a + SEG);
        }
    for (int k = 0; k < SEG; ++k) {
        idx[ni++] = (uint16_t)((RINGS - 1) * SEG + k);
        idx[ni++] = (uint16_t)((RINGS - 1) * SEG + (k + 1) % SEG);
        idx[ni++] = (uint16_t)(nv - 1);
    }
    glGenBuffers(1, &s->vbo);
    glGenBuffers(1, &s->ibo);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * (int)sizeof(SkyV)), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2), idx, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    s->index_count = (GLsizei)ni;
    s->ready = gl_check_errors("sky_gl_init") == 0;
    LOGI("sky dome: %d vertices, %d triangles", nv, ni / 3);
    return s->ready;
}

void sky_gl_lost(SkyGL *s) { memset(s, 0, sizeof *s); }

void sky_render(const SkyGL *s, const Mat4 *vp, RenderCounters *rc)
{
    if (!s->ready) return;
    glUseProgram(s->prog);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);              /* depth = far: only where nothing was drawn */
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, vp->m);
    glUniform1f(s->u_scale, 100.0f / 16384.0f);
    glUniform1f(s->u_sky, 1.0f);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, sizeof(SkyV), (const void *)offsetof(SkyV, x));
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(SkyV), (const void *)offsetof(SkyV, r));
    glDrawElements(GL_TRIANGLES, s->index_count, GL_UNSIGNED_SHORT, 0);
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_DEPTH_TEST);
    rc->draws++;
    rc->tris += (uint32_t)s->index_count / 3u;
}
