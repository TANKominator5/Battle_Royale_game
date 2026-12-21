/* Survive Royale - door leaves (see doors.h). */
#include "render/doors.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "render/fog.h"
#include "game/game.h"
#include "platform/log.h"

#define VERTS_PER_DOOR  24
#define IDX_PER_DOOR    36

static uint8_t s_verts[DOORS_MAX_DRAWN * VERTS_PER_DOOR * MAP_VERTEX_STRIDE];   /* scratch, no malloc */

int doors_gl_init(DoorsGL *d)
{
    memset(d, 0, sizeof *d);
    static uint16_t idx[DOORS_MAX_DRAWN * IDX_PER_DOOR];
    for (int b = 0; b < DOORS_MAX_DRAWN; ++b)
        for (int f = 0; f < 6; ++f) {
            const uint16_t v = (uint16_t)(b * VERTS_PER_DOOR + f * 4);
            uint16_t *o = &idx[b * IDX_PER_DOOR + f * 6];
            o[0] = v; o[1] = (uint16_t)(v + 1); o[2] = (uint16_t)(v + 2);
            o[3] = v; o[4] = (uint16_t)(v + 2); o[5] = (uint16_t)(v + 3);
        }
    glGenBuffers(3, d->vbo);
    glGenBuffers(1, &d->ibo);
    for (int i = 0; i < 3; ++i) {
        glBindBuffer(GL_ARRAY_BUFFER, d->vbo[i]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof s_verts, NULL, GL_STREAM_DRAW);
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, d->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sizeof idx, idx, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    d->ready = gl_check_errors("doors_gl_init") == 0;
    return d->ready;
}

void doors_gl_lost(DoorsGL *d) { memset(d, 0, sizeof *d); }

void doors_gl_shutdown(DoorsGL *d)
{
    if (d->vbo[0]) glDeleteBuffers(3, d->vbo);
    if (d->ibo) glDeleteBuffers(1, &d->ibo);
    memset(d, 0, sizeof *d);
}

static int16_t q(float v)
{
    v *= MAP_POS_UNITS;
    v = v < 0.0f ? v - 0.5f : v + 0.5f;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (int16_t)v;
}

static uint8_t *face(uint8_t *v, const float p[4][3], float nx, float ny, float nz, const float cam[3])
{
    static const float wood[3] = { 0x74, 0x52, 0x34 };
    float ndl = nx * MAP_SUN_X + ny * MAP_SUN_Y + nz * MAP_SUN_Z;
    if (ndl < 0.0f) ndl = 0.0f;
    const float l = 0.62f + 0.75f * ndl;
    for (int k = 0; k < 4; ++k, v += MAP_VERTEX_STRIDE) {
        const int16_t x = q(p[k][0] - cam[0]), y = q(p[k][1] - cam[1]), z = q(p[k][2] - cam[2]);
        v[0] = (uint8_t)x; v[1] = (uint8_t)((uint16_t)x >> 8);
        v[2] = (uint8_t)y; v[3] = (uint8_t)((uint16_t)y >> 8);
        v[4] = (uint8_t)z; v[5] = (uint8_t)((uint16_t)z >> 8);
        v[6] = 0; v[7] = 0;
        for (int c = 0; c < 3; ++c) {
            const float o = wood[c] * l;
            v[8 + c] = (uint8_t)(o > 255.0f ? 255.0f : o);
        }
        v[11] = 0;
    }
    return v;
}

void doors_render(DoorsGL *d, const TerrainGL *t, const World *w, const float *angles, const Mat4 *vp,
                  const float cam[3], RenderCounters *rc)
{
    d->last_drawn = 0;
    if (!d->ready || !t->ready || !w->ndoors) return;
    uint8_t *v = s_verts;
    int n = 0;
    const float th = MAP_DOOR_THICK_M * 0.5f;
    for (int i = 0; i < w->ndoors && n < DOORS_MAX_DRAWN; ++i) {
        const MapDoor *dr = &w->doors[i];
        const float ex = dr->hx - cam[0], ez = dr->hz - cam[2];
        if (ex * ex + ez * ez > DOORS_DRAW_DIST_M * DOORS_DRAW_DIST_M) continue;
        float ux, uz;
        door_leaf_dir(dr, angles[i], &ux, &uz);
        const float px = -uz, pz = ux;                    /* across the leaf */
        const float y0 = dr->y, y1 = dr->y + dr->h;
        float c[8][3];                                    /* bit0 along, bit1 across (+), bit2 up */
        for (int k = 0; k < 8; ++k) {
            const float a = (k & 1) ? dr->w : 0.0f, b = (k & 2) ? th : -th;
            c[k][0] = dr->hx + ux * a + px * b;
            c[k][1] = (k & 4) ? y1 : y0;
            c[k][2] = dr->hz + uz * a + pz * b;
        }
#define P4(a, b, cc, dd) { { c[a][0], c[a][1], c[a][2] }, { c[b][0], c[b][1], c[b][2] }, { c[cc][0], c[cc][1], c[cc][2] }, { c[dd][0], c[dd][1], c[dd][2] } }
        const float f0[4][3] = P4(2, 3, 7, 6), f1[4][3] = P4(1, 0, 4, 5);       /* faces (+across, -across) */
        const float f2[4][3] = P4(3, 1, 5, 7), f3[4][3] = P4(0, 2, 6, 4);       /* free edge, hinge edge */
        const float f4[4][3] = P4(4, 5, 7, 6), f5[4][3] = P4(0, 1, 3, 2);       /* top, bottom */
#undef P4
        uint8_t *panels = v;
        v = face(v, f0, px, 0, pz, cam);
        v = face(v, f1, -px, 0, -pz, cam);
        /* Mirror the reverse face so both handles meet at the free edge. */
        for (int k = 0; k < 8; ++k, panels += MAP_VERTEX_STRIDE) {
            const int edge = ((k & 3) == 1 || (k & 3) == 2) ^ (k >= 4);
            le_wr16(panels + 6, (uint16_t)MAP_SURFACE_UV(edge ? 62 : 2, (k & 2) ? 126 : 66));
            panels[11] = 255;
        }
        v = face(v, f2, ux, 0, uz, cam);
        v = face(v, f3, -ux, 0, -uz, cam);
        v = face(v, f4, 0, 1, 0, cam);
        v = face(v, f5, 0, -1, 0, cam);
        ++n;
    }
    if (!n) return;
    const Mat4 m = mat4_translate_scale(0.0f, 0.0f, 0.0f, 1.0f / MAP_POS_UNITS);
    const Mat4 mvp = mat4_mul(vp, &m);
    d->ring = (d->ring + 1) % 3;
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo[d->ring]);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(v - s_verts), s_verts);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, d->ibo);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glUseProgram(t->prog);
    glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
    glUniform3f(t->u_cam, 0.0f, 0.0f, 0.0f);
    glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), 1.0f / MAP_POS_UNITS, 0.0f);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, MAP_VERTEX_STRIDE, (const void *)0);
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, MAP_VERTEX_STRIDE, (const void *)8);
    glDrawElements(GL_TRIANGLES, n * IDX_PER_DOOR, GL_UNSIGNED_SHORT, 0);
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    rc->draws++;
    rc->tris += (uint32_t)(n * 12);
    d->last_drawn = n;
}
