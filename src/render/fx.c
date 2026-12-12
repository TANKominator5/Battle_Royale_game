/* Survive Royale - weapon visuals (see fx.h). */
#include "render/fx.h"

#include <math.h>
#include <string.h>

#include "actorsfile.h"
#include "config.h"
#include "game/items.h"
#include "mapfile.h"
#include "render/fog.h"
#include "weapon_shapes.h"

#define VSTRIDE     16                                   /* float x, y, z + u8 rgba */
#define MAX_QUADS   320
#define HELD_BOXES  (WEAPON_SHAPE_BOXES + 2)

static uint8_t s_vb[MAX_QUADS * 4 * VSTRIDE];

/* The grip box of each gun (the right hand holds its top). */
static const uint8_t k_grip_box[WEAPON_SHAPE_COUNT] = { 2, 3, 3, 2, 7, 3, 6, 6, 1, 1, 2 };

int fx_gl_init(FxGL *f)
{
    f->ready = 0;
    static uint16_t idx[MAX_QUADS * 6];
    for (int q = 0; q < MAX_QUADS; ++q) {
        const uint16_t v = (uint16_t)(q * 4);
        uint16_t *o = &idx[q * 6];
        o[0] = v; o[1] = (uint16_t)(v + 1); o[2] = (uint16_t)(v + 2);
        o[3] = v; o[4] = (uint16_t)(v + 2); o[5] = (uint16_t)(v + 3);
    }
    glGenBuffers(1, &f->vbo);
    glGenBuffers(1, &f->ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, f->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sizeof idx, idx, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ARRAY_BUFFER, f->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof s_vb, NULL, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    f->ready = gl_check_errors("fx_gl_init") == 0;
    return f->ready;
}

void fx_gl_lost(FxGL *f)
{
    f->vbo = f->ibo = 0;
    f->ready = 0;
}

void fx_gl_shutdown(FxGL *f)
{
    if (f->vbo) glDeleteBuffers(1, &f->vbo);
    if (f->ibo) glDeleteBuffers(1, &f->ibo);
    fx_gl_lost(f);
}

static float frand(FxGL *f)
{
    uint32_t x = f->rng ? f->rng : 0x6C8E9CF5u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    f->rng = x;
    return (float)(x >> 8) / 16777216.0f;
}

void fx_flash(FxGL *f) { f->flash_t = FX_FLASH_S; }

void fx_shot(FxGL *f, const float from[3], const float to[3], int hit, int surface)
{
    FxTracer *t = &f->tracer[f->tracer_next];
    f->tracer_next = (f->tracer_next + 1) % FX_TRACERS;
    memcpy(t->a, from, sizeof t->a);
    memcpy(t->b, to, sizeof t->b);
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    t->len = sqrtf(dx * dx + dy * dy + dz * dz);
    t->t = 0.0f;
    if (hit) {
        FxPuff *p = &f->puff[f->puff_next];
        f->puff_next = (f->puff_next + 1) % FX_PUFFS;
        memcpy(p->p, to, sizeof p->p);
        p->t = 0.001f;
        if (surface == 1) { p->r = 0x8A; p->g = 0x7A; p->b = 0x5C; }   /* dust */
        else              { p->r = 0x9A; p->g = 0x96; p->b = 0x8E; }   /* chips */
    }
}

void fx_set_held(FxGL *f, int weapon_item, int scope_item, const float bone[12], const float pos[3], float yaw_deg)
{
    f->held_item = weapon_item;
    f->held_scope = scope_item;
    if (!weapon_item) return;
    memcpy(f->held_bone, bone, sizeof f->held_bone);
    memcpy(f->held_pos, pos, sizeof f->held_pos);
    f->held_yaw = yaw_deg;
}

void fx_set_reload(FxGL *f, float u, int shells, const float lbone[12])
{
    f->reload_u = u;
    f->reload_shells = shells;
    if (u > 0.0f) memcpy(f->lhand_bone, lbone, sizeof f->lhand_bone);
}

void fx_clear(FxGL *f)
{
    memset(f->tracer, 0, sizeof f->tracer);
    memset(f->puff, 0, sizeof f->puff);
    f->tracer_next = f->puff_next = 0;
    f->flash_t = 0.0f;
    f->muzzle_ok = 0;
}

void fx_update(FxGL *f, float dt)
{
    if (f->flash_t > 0.0f) f->flash_t -= dt;
    for (int i = 0; i < FX_TRACERS; ++i)
        if (f->tracer[i].len > 0.0f) {
            f->tracer[i].t += dt;
            if (f->tracer[i].t * FX_TRACER_MPS - FX_TRACER_LEN_M > f->tracer[i].len) f->tracer[i].len = 0.0f;
        }
    for (int i = 0; i < FX_PUFFS; ++i)
        if (f->puff[i].t > 0.0f) {
            f->puff[i].t += dt;
            if (f->puff[i].t > FX_PUFF_S) f->puff[i].t = 0.0f;
        }
}

int fx_muzzle(const FxGL *f, float out[3])
{
    if (!f->muzzle_ok) return 0;
    memcpy(out, f->muzzle, sizeof f->muzzle);
    return 1;
}

/* ---- held gun ---------------------------------------------------------------- */

/* Shape point (sx along the gun, sy up, sz across) -> world, camera-relative. */
typedef struct HeldXf { Mat4 model; const float *b; float gx, gy; } HeldXf;

static void held_point(const HeldXf *h, float sx, float sy, float sz, float out[3])
{
    /* Rest pose: the rifle part hangs from the right hand, pointing down (-y); its
     * magazine side is +z. The grip top sits at the hand pivot. */
    const float U = ACTORS_MESH_UNITS;
    const float px = (0.225f + sz) * U, py = (0.88f - (sx - h->gx)) * U, pz = (-(sy - h->gy)) * U;
    const float *b = h->b;
    const float qx = b[0] * px + b[1] * py + b[2] * pz + b[3];
    const float qy = b[4] * px + b[5] * py + b[6] * pz + b[7];
    const float qz = b[8] * px + b[9] * py + b[10] * pz + b[11];
    const float *m = h->model.m;
    out[0] = m[0] * qx + m[4] * qy + m[8] * qz + m[12];
    out[1] = m[1] * qx + m[5] * qy + m[9] * qz + m[13];
    out[2] = m[2] * qx + m[6] * qy + m[10] * qz + m[14];
}

static uint8_t *quad_lit(uint8_t *v, const float c[4][3], uint8_t r, uint8_t g, uint8_t b)
{
    const float u[3] = { c[1][0] - c[0][0], c[1][1] - c[0][1], c[1][2] - c[0][2] };
    const float w[3] = { c[3][0] - c[0][0], c[3][1] - c[0][1], c[3][2] - c[0][2] };
    float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
    const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    float ndl = 0.0f;
    if (l > 1e-12f) ndl = fabsf(n[0] * MAP_SUN_X + n[1] * MAP_SUN_Y + n[2] * MAP_SUN_Z) / l;   /* two-sided */
    const float k = 0.62f + 0.62f * ndl;
    const float rgb[3] = { r * k, g * k, b * k };
    for (int i = 0; i < 4; ++i, v += VSTRIDE) {
        memcpy(v, c[i], 12);
        for (int j = 0; j < 3; ++j) v[12 + j] = (uint8_t)(rgb[j] > 255.0f ? 255.0f : rgb[j]);
        v[15] = 0;                                         /* no detail texture */
    }
    return v;
}

/* Box around a rest-pose point of the left forearm part (metres; rest: arm hanging, -y down the hand). */
static uint8_t *lhand_box(uint8_t *v, const FxGL *f, const Mat4 *model, const float c[3], const float hs[3],
                          uint8_t r, uint8_t g, uint8_t b)
{
    float q[8][3];
    const float *B = f->lhand_bone, *m = model->m, U = ACTORS_MESH_UNITS;
    for (int k = 0; k < 8; ++k) {
        const float p[3] = { (c[0] + ((k & 1) ? hs[0] : -hs[0])) * U, (c[1] + ((k & 2) ? hs[1] : -hs[1])) * U,
                             (c[2] + ((k & 4) ? hs[2] : -hs[2])) * U };
        const float t0 = B[0] * p[0] + B[1] * p[1] + B[2] * p[2] + B[3];
        const float t1 = B[4] * p[0] + B[5] * p[1] + B[6] * p[2] + B[7];
        const float t2 = B[8] * p[0] + B[9] * p[1] + B[10] * p[2] + B[11];
        q[k][0] = m[0] * t0 + m[4] * t1 + m[8] * t2 + m[12];
        q[k][1] = m[1] * t0 + m[5] * t1 + m[9] * t2 + m[13];
        q[k][2] = m[2] * t0 + m[6] * t1 + m[10] * t2 + m[14];
    }
    static const uint8_t fc[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
    for (int i = 0; i < 6; ++i) {
        const float qq[4][3] = { { q[fc[i][0]][0], q[fc[i][0]][1], q[fc[i][0]][2] }, { q[fc[i][1]][0], q[fc[i][1]][1], q[fc[i][1]][2] },
                                 { q[fc[i][2]][0], q[fc[i][2]][1], q[fc[i][2]][2] }, { q[fc[i][3]][0], q[fc[i][3]][1], q[fc[i][3]][2] } };
        v = quad_lit(v, qq, r, g, b);
    }
    return v;
}

static uint8_t *held_box(uint8_t *v, const HeldXf *h, float x0, float x1, float y0, float y1, float t,
                         uint8_t r, uint8_t g, uint8_t b)
{
    float c[8][3];
    for (int k = 0; k < 8; ++k)
        held_point(h, (k & 1) ? x1 : x0, (k & 2) ? y1 : y0, (k & 4) ? t * 0.5f : -t * 0.5f, c[k]);
    static const uint8_t f[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
    for (int i = 0; i < 6; ++i) {
        const float q[4][3] = { { c[f[i][0]][0], c[f[i][0]][1], c[f[i][0]][2] }, { c[f[i][1]][0], c[f[i][1]][1], c[f[i][1]][2] },
                                { c[f[i][2]][0], c[f[i][2]][1], c[f[i][2]][2] }, { c[f[i][3]][0], c[f[i][3]][1], c[f[i][3]][2] } };
        v = quad_lit(v, q, r, g, b);
    }
    return v;
}

static int build_held(FxGL *f, const float cam[3], uint8_t **pv)
{
    if (f->held_item == ITEM_KNIFE || f->held_item == ITEM_ELECTROLYTE) {   /* user after milestone 3: in the fist */
        HeldXf h;
        const Mat4 t = mat4_translate_scale(f->held_pos[0] - cam[0], f->held_pos[1] - cam[1], f->held_pos[2] - cam[2],
                                            1.0f / ACTORS_MESH_UNITS);
        const Mat4 r = mat4_rotate_y(-f->held_yaw);
        h.model = mat4_mul(&t, &r);
        h.b = f->held_bone;
        h.gx = 0.0f; h.gy = 0.0f;
        uint8_t *v = *pv;
        int boxes;
        if (f->held_item == ITEM_KNIFE) {                  /* +x runs down the hand: blade out of the bottom of the fist */
            v = held_box(v, &h, -0.05f, 0.05f, -0.016f, 0.016f, 0.026f, 0x2E, 0x26, 0x20);      /* handle */
            v = held_box(v, &h, 0.05f, 0.065f, -0.03f, 0.03f, 0.034f, 0x3C, 0x3E, 0x40);       /* guard */
            v = held_box(v, &h, 0.065f, 0.24f, -0.004f, 0.026f, 0.006f, 0xD0, 0xD4, 0xD8);     /* blade */
            boxes = 3;
        } else {
            v = held_box(v, &h, -0.065f, 0.065f, -0.033f, 0.033f, 0.066f, 0x2E, 0x6C, 0xC8);   /* the can */
            v = held_box(v, &h, -0.02f, 0.02f, -0.034f, 0.034f, 0.068f, 0xF2, 0xF4, 0xF6);     /* white band */
            boxes = 2;
        }
        f->muzzle_ok = 0;
        *pv = v;
        return boxes * 6;
    }
    const int w = item_weapon_index(f->held_item);
    if (w < 0) { f->muzzle_ok = 0; return 0; }
    const WeaponShape *ws = &k_weapon_shapes[w];
    const WBox *gb = &ws->b[k_grip_box[w]];
    HeldXf h;
    const Mat4 t = mat4_translate_scale(f->held_pos[0] - cam[0], f->held_pos[1] - cam[1], f->held_pos[2] - cam[2],
                                        1.0f / ACTORS_MESH_UNITS);
    const Mat4 r = mat4_rotate_y(-f->held_yaw);
    h.model = mat4_mul(&t, &r);
    h.b = f->held_bone;
    h.gx = (gb->x0 + gb->x1) * 0.5f;
    h.gy = gb->y1 - 0.025f;
    uint8_t *v = *pv;
    int boxes = 0;
    float mx = -1.0f, my = 0.0f, top = 0.06f;
    /* reload (user after milestone 3): the magazine is out of the gun while the left hand changes it */
    static const int8_t k_mag[WEAPON_SHAPE_COUNT][2] = { { -1, -1 }, { -1, -1 }, { 2, -1 }, { 2, -1 }, { 5, 6 }, { 2, -1 },
                                                         { 5, -1 }, { 3, -1 }, { -1, -1 }, { -1, -1 }, { 7, -1 } };
    const float ru = f->reload_u;
    const int has_mag = w != 1 && w != 8 && w != 9;                      /* not the revolver or the shotguns */
    const int mag_out = has_mag && !f->reload_shells && ru > 0.13f && ru < 0.62f;
    for (int i = 0; i < ws->n; ++i) {
        const WBox *b = &ws->b[i];
        if (mag_out && (i == k_mag[w][0] || i == k_mag[w][1])) continue;
        v = held_box(v, &h, b->x0, b->x1, b->y0, b->y1, b->t, b->r, b->g, b->b);
        ++boxes;
        if (b->x1 > mx) { mx = b->x1; my = (b->y0 + b->y1) * 0.5f; }
        if (b->x0 < 0.05f && b->x1 > -0.05f && b->y1 > top && b->y1 < 0.1f) top = b->y1;
    }
    /* The fitted sight on top of the receiver. */
    if (f->held_scope == ITEM_SCOPE_RD) {
        v = held_box(v, &h, -0.035f, 0.025f, top, top + 0.012f, 0.024f, 0x2E, 0x30, 0x32);
        v = held_box(v, &h, 0.000f, 0.022f, top + 0.012f, top + 0.050f, 0.034f, 0x26, 0x28, 0x2A);
        boxes += 2;
    } else if (f->held_scope == ITEM_SCOPE_2X || f->held_scope == ITEM_SCOPE_4X) {
        const float hl = f->held_scope == ITEM_SCOPE_2X ? 0.085f : 0.125f;
        v = held_box(v, &h, -hl, hl, top + 0.010f, top + 0.054f, 0.044f, 0x2C, 0x30, 0x2E);
        v = held_box(v, &h, -0.03f, 0.03f, top, top + 0.012f, 0.026f, 0x3C, 0x3E, 0x40);
        boxes += 2;
    }
    if (mag_out) {                                     /* in the left hand: hanging from the palm */
        float len = 0.11f, wid = 0.045f, th = 0.028f;
        if (k_mag[w][0] >= 0) {
            const WBox *mb = &ws->b[k_mag[w][0]];
            len = mb->y1 - mb->y0; wid = mb->x1 - mb->x0; th = mb->t;
            if (k_mag[w][1] >= 0) len += ws->b[k_mag[w][1]].y1 - ws->b[k_mag[w][1]].y0;
        }
        const float c[3] = { -0.227f, 0.845f - len * 0.5f, -0.012f }, hs[3] = { th * 0.5f, len * 0.5f, wid * 0.5f };
        v = lhand_box(v, f, &h.model, c, hs, 0x2E, 0x30, 0x32);
        ++boxes;
    } else if (f->reload_shells && ru > 0.0f && w >= 8) {   /* a shell in the fingers */
        const float c[3] = { -0.227f, 0.825f, -0.020f }, hs[3] = { 0.010f, 0.022f, 0.010f };
        v = lhand_box(v, f, &h.model, c, hs, 0xB8, 0x30, 0x28);
        ++boxes;
    }
    held_point(&h, mx + 0.02f, my, 0.0f, f->muzzle);
    float back[3];
    held_point(&h, mx - 0.30f, my, 0.0f, back);
    for (int i = 0; i < 3; ++i) { f->muzzle[i] += cam[i]; back[i] += cam[i]; }
    const float dx = f->muzzle[0] - back[0], dy = f->muzzle[1] - back[1], dz = f->muzzle[2] - back[2];
    const float dl = sqrtf(dx * dx + dy * dy + dz * dz);
    if (dl > 1e-4f) { f->muzzle_dir[0] = dx / dl; f->muzzle_dir[1] = dy / dl; f->muzzle_dir[2] = dz / dl; }
    f->muzzle_ok = 1;
    *pv = v;
    return boxes * 6;
}

/* ---- flash, tracers, puffs ------------------------------------------------------- */

static uint8_t *quad_col(uint8_t *v, const float c[4][3], uint32_t rgba)
{
    for (int i = 0; i < 4; ++i, v += VSTRIDE) {
        memcpy(v, c[i], 12);
        v[12] = (uint8_t)(rgba >> 24); v[13] = (uint8_t)(rgba >> 16); v[14] = (uint8_t)(rgba >> 8); v[15] = (uint8_t)rgba;
    }
    return v;
}

/* Quad along a -> b (camera-relative), facing the camera, half-width w. */
static uint8_t *strip(uint8_t *v, const float a[3], const float b[3], float w, uint32_t ca, uint32_t cb)
{
    const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const float m[3] = { (a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f };
    float s[3] = { d[1] * m[2] - d[2] * m[1], d[2] * m[0] - d[0] * m[2], d[0] * m[1] - d[1] * m[0] };
    const float l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (l < 1e-9f) return v;
    for (int i = 0; i < 3; ++i) s[i] *= w / l;
    const float q0[3] = { a[0] - s[0], a[1] - s[1], a[2] - s[2] }, q1[3] = { a[0] + s[0], a[1] + s[1], a[2] + s[2] };
    const float q2[3] = { b[0] + s[0], b[1] + s[1], b[2] + s[2] }, q3[3] = { b[0] - s[0], b[1] - s[1], b[2] - s[2] };
    memcpy(v, q0, 12); v[12] = (uint8_t)(ca >> 24); v[13] = (uint8_t)(ca >> 16); v[14] = (uint8_t)(ca >> 8); v[15] = (uint8_t)ca; v += VSTRIDE;
    memcpy(v, q1, 12); v[12] = (uint8_t)(ca >> 24); v[13] = (uint8_t)(ca >> 16); v[14] = (uint8_t)(ca >> 8); v[15] = (uint8_t)ca; v += VSTRIDE;
    memcpy(v, q2, 12); v[12] = (uint8_t)(cb >> 24); v[13] = (uint8_t)(cb >> 16); v[14] = (uint8_t)(cb >> 8); v[15] = (uint8_t)cb; v += VSTRIDE;
    memcpy(v, q3, 12); v[12] = (uint8_t)(cb >> 24); v[13] = (uint8_t)(cb >> 16); v[14] = (uint8_t)(cb >> 8); v[15] = (uint8_t)cb; v += VSTRIDE;
    return v;
}

/* Camera-facing square of half-size r at c (camera-relative). */
static uint8_t *billboard(uint8_t *v, const float c[3], float r, uint32_t rgba)
{
    float d = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    if (d < 1e-4f) return v;
    const float f[3] = { c[0] / d, c[1] / d, c[2] / d };
    float rt[3] = { -f[2], 0.0f, f[0] };                 /* right = up x forward (horizontal) */
    float rl = sqrtf(rt[0] * rt[0] + rt[2] * rt[2]);
    if (rl < 1e-4f) { rt[0] = 1.0f; rt[2] = 0.0f; rl = 1.0f; }
    rt[0] /= rl; rt[2] /= rl;
    const float up[3] = { f[1] * rt[2] - f[2] * rt[1], f[2] * rt[0] - f[0] * rt[2], f[0] * rt[1] - f[1] * rt[0] };
    float q[4][3];
    for (int k = 0; k < 4; ++k) {
        const float sx = (k == 1 || k == 2) ? r : -r, sy = k >= 2 ? r : -r;
        for (int i = 0; i < 3; ++i) q[k][i] = c[i] + rt[i] * sx + up[i] * sy;
    }
    return quad_col(v, q, rgba);
}

void fx_render(FxGL *f, const TerrainGL *t, const SkyGL *s, const Mat4 *vp, const float cam[3], int draw_held,
               RenderCounters *rc)
{
    f->last_draws = f->last_tris = 0;
    f->muzzle_ok = 0;
    if (!f->ready) return;
    uint8_t *v = s_vb;
    int held_quads = 0;
    if (draw_held && f->held_item && t->ready) held_quads = build_held(f, cam, &v);
    /* blended: flash + tracers */
    uint8_t *vb0 = v;
    if (f->flash_t > 0.0f && f->muzzle_ok) {
        const float k = f->flash_t / FX_FLASH_S;
        const float m[3] = { f->muzzle[0] - cam[0], f->muzzle[1] - cam[1], f->muzzle[2] - cam[2] };
        const float e[3] = { m[0] + f->muzzle_dir[0] * 0.38f, m[1] + f->muzzle_dir[1] * 0.38f, m[2] + f->muzzle_dir[2] * 0.38f };
        const uint32_t a = (uint32_t)(220.0f * k);
        v = billboard(v, m, 0.13f + 0.07f * frand(f), 0xFFD27A00u | a);
        v = strip(v, m, e, 0.09f, 0xFFE6A000u | a, 0xFFD27A00u | (a >> 2));
    }
    for (int i = 0; i < FX_TRACERS && (v - s_vb) / (4 * VSTRIDE) < MAX_QUADS - 20; ++i) {
        const FxTracer *tr = &f->tracer[i];
        if (tr->len <= 0.0f) continue;
        float head = tr->t * FX_TRACER_MPS, tail = head - FX_TRACER_LEN_M;
        if (head > tr->len) head = tr->len;
        if (tail < 0.0f) tail = 0.0f;
        if (head <= tail) continue;
        const float inv = 1.0f / tr->len;
        float pa[3], pb[3];
        for (int k = 0; k < 3; ++k) {
            const float d = (tr->b[k] - tr->a[k]) * inv;
            pa[k] = tr->a[k] + d * tail - cam[k];
            pb[k] = tr->a[k] + d * head - cam[k];
        }
        const float dist = sqrtf(pb[0] * pb[0] + pb[1] * pb[1] + pb[2] * pb[2]);
        const float w = dist * FX_TRACER_PX_W < 0.015f ? 0.015f : dist * FX_TRACER_PX_W;
        v = strip(v, pa, pb, w, 0xFFE6A040u, 0xFFF4C8FFu);
    }
    const int blend_quads = (int)((v - vb0) / (4 * VSTRIDE));
    /* opaque: puffs */
    uint8_t *vp0 = v;
    for (int i = 0; i < FX_PUFFS && (v - s_vb) / (4 * VSTRIDE) < MAX_QUADS - 2; ++i) {
        const FxPuff *p = &f->puff[i];
        if (p->t <= 0.0f) continue;
        const float k = p->t / FX_PUFF_S;
        const float c[3] = { p->p[0] - cam[0], p->p[1] + 0.25f * k - cam[1], p->p[2] - cam[2] };
        const float r = FX_PUFF_R * (1.0f - k) + 0.01f;
        v = billboard(v, c, r, ((uint32_t)p->r << 24) | ((uint32_t)p->g << 16) | ((uint32_t)p->b << 8) | 0xFFu);
    }
    const int puff_quads = (int)((v - vp0) / (4 * VSTRIDE));
    const int total = (int)((v - s_vb) / (4 * VSTRIDE));
    if (!total) return;
    glBindBuffer(GL_ARRAY_BUFFER, f->vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t)total * 4 * VSTRIDE), s_vb);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, f->ibo);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    glVertexAttribPointer(ATTR_POS, 3, GL_FLOAT, GL_FALSE, VSTRIDE, (const void *)0);
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, VSTRIDE, (const void *)12);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    if (held_quads) {
        glDisable(GL_CULL_FACE);                           /* box winding is not normalised: draw both sides */
        glUseProgram(t->prog);
        glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, vp->m);
        glUniform3f(t->u_cam, 0.0f, 0.0f, 0.0f);
        glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), 1.0f, 0.0f);
        glDrawElements(GL_TRIANGLES, held_quads * 6, GL_UNSIGNED_SHORT, 0);
        f->last_draws++;
        f->last_tris += held_quads * 2;
    }
    if (blend_quads || puff_quads) {
        glDisable(GL_CULL_FACE);
        glUseProgram(s->prog);
        glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, vp->m);
        glUniform1f(s->u_scale, 1.0f);
        glUniform1f(s->u_sky, 0.0f);
        const int first_blend = held_quads, first_puff = held_quads + blend_quads;
        if (puff_quads) {
            glDrawElements(GL_TRIANGLES, puff_quads * 6, GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)((size_t)first_puff * 12u));
            f->last_draws++;
            f->last_tris += puff_quads * 2;
        }
        if (blend_quads) {                                 /* flash + tracers: additive, no depth writes */
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            glDepthMask(GL_FALSE);
            glDrawElements(GL_TRIANGLES, blend_quads * 6, GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)((size_t)first_blend * 12u));
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
            f->last_draws++;
            f->last_tris += blend_quads * 2;
        }
    }
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glEnable(GL_CULL_FACE);
    rc->draws += (uint32_t)f->last_draws;
    rc->tris += (uint32_t)f->last_tris;
}
