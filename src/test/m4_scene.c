/* Survive Royale - M4 calibration scene (see m4_scene.h). Dev builds only. */
#include "config.h"

#if SR_DEV_TOOLS

#include "test/m4_scene.h"

#include <GLES2/gl2ext.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "core/mat4.h"
#include "platform/log.h"
#include "render/shaders.h"

/* ---- Vertex format (the planned 12-byte world/char vertex) ------------------- */

typedef struct V12 { int16_t x, y, z, w; uint8_t r, g, b, a; } V12;
_Static_assert(sizeof(V12) == 12, "V12 must be 12 bytes");

#define TERRAIN_UNITS   128.0f      /* model units per metre (terrain, objects) */
#define CHAR_UNITS      1024.0f     /* model units per metre (characters) */
#define CHUNK_M         62.5f
#define FOG_START_M     60.0f
#define FOG_END_M       240.0f
#define FAR_M           250.0f
#define NEAR_M          0.5f
#define DETAIL_REPEAT_M 8.0f        /* one detail-texture tile per 8 m */

/* Static build storage (dev spike only). Sizes cover the 2x load set. */
#define LOD0_V ((17 * 17) + 4 * 17)
#define LOD0_I ((16 * 16 * 2 + 4 * 16 * 2) * 3)
#define LOD1_V ((9 * 9) + 4 * 9)
#define LOD1_I ((8 * 8 * 2 + 4 * 8 * 2) * 3)
#define OBJ_V  256                  /* 4 pines x (box 24 + 3 cones x 10) + rock 24 = 240 */
#define OBJ_I  (160 * 3)
#define CHR_V  (13 * 24)
#define CHR_I  (13 * 12 * 3)
#define SKY_SEG 16
#define SKY_V  (SKY_SEG * 4 + 1 + 4)
#define SKY_I  ((SKY_SEG * 3 * 2 + SKY_SEG) * 3 + 6)

static V12      s_vtx[M4_MAX_CHUNKS * LOD1_V > M4_MAX_OBJ * OBJ_V ? M4_MAX_CHUNKS * LOD1_V : M4_MAX_OBJ * OBJ_V];
static uint16_t s_idx[M4_MAX_LOD0 * LOD0_I > M4_MAX_OBJ * OBJ_I ? M4_MAX_LOD0 * LOD0_I : M4_MAX_OBJ * OBJ_I];
static uint32_t s_nv, s_ni;                /* fill level of the current class */
static uint32_t s_draw_v0;                 /* first vertex of the current draw */

static uint32_t s_rng = 0x2545F491u;
static float frand(void)                   /* [0,1) */
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (float)(s_rng >> 8) / 16777216.0f;
}

static float terrain_h(float x, float z)
{
    return 6.0f * sinf(x * 0.020f) * cosf(z * 0.017f) + 3.0f * sinf((x + z) * 0.045f) +
           1.5f * sinf(x * 0.11f) * sinf(z * 0.09f);
}

static uint8_t clamp8(float v) { return (uint8_t)(v < 0.0f ? 0 : (v > 255.0f ? 255 : v + 0.5f)); }
static int16_t q16(float v)
{
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

static void begin_class(void) { s_nv = 0; s_ni = 0; }
static void begin_draw(void)  { s_draw_v0 = s_nv; }

static uint16_t put_v(float x, float y, float z, int w, float r, float g, float b, float a)
{
    V12 *v = &s_vtx[s_nv];
    v->x = q16(x); v->y = q16(y); v->z = q16(z); v->w = (int16_t)w;
    v->r = clamp8(r); v->g = clamp8(g); v->b = clamp8(b); v->a = clamp8(a);
    return (uint16_t)(s_nv++ - s_draw_v0);   /* indices are relative to the draw */
}

static void put_tri(uint16_t a, uint16_t b, uint16_t c) { s_idx[s_ni++] = a; s_idx[s_ni++] = b; s_idx[s_ni++] = c; }

/* Lambert + ambient for a unit normal, low warm sun. */
static float shade(float nx, float ny, float nz)
{
    const float sx = 0.55f, sy = 0.45f, sz = 0.70f;            /* ~25 deg elevation */
    float d = nx * sx + ny * sy + nz * sz;
    if (d < 0.0f) d = 0.0f;
    return 0.48f + 0.62f * d;
}

/* ---- Terrain chunks ---------------------------------------------------------- */

static void build_chunk(float ox, float oz, int n)
{
    begin_draw();
    const float step = CHUNK_M / (float)n;
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const float x = ox + i * step, z = oz + j * step;
            const float hh = terrain_h(x, z);
            const float dx = terrain_h(x + 1.0f, z) - terrain_h(x - 1.0f, z);
            const float dz = terrain_h(x, z + 1.0f) - terrain_h(x, z - 1.0f);
            const float nl = sqrtf(dx * dx * 0.25f + 1.0f + dz * dz * 0.25f);
            const float s = shade(-dx * 0.5f / nl, 1.0f / nl, -dz * 0.5f / nl);
            const float dry = 0.5f + 0.5f * sinf(x * 0.031f + z * 0.027f);   /* grass <-> dry grass */
            const float r = (0x6F + (0xA8 - 0x6F) * dry * 0.6f) * s;
            const float g = (0x7B + (0x9A - 0x7B) * dry * 0.6f) * s;
            const float b = (0x3F + (0x55 - 0x3F) * dry * 0.6f) * s;
            put_v(i * step * TERRAIN_UNITS, hh * TERRAIN_UNITS, j * step * TERRAIN_UNITS, 0, r, g, b, 255.0f);
        }
    }
    const int row = n + 1;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const uint16_t a = (uint16_t)(j * row + i), b = (uint16_t)(a + 1);
            const uint16_t c = (uint16_t)(a + row), d = (uint16_t)(c + 1);
            put_tri(a, c, b);
            put_tri(b, c, d);
        }
    /* Skirts: a second ring 2 m lower around the edge hides LOD cracks. */
    static const int edge_dir[4][4] = { {0, 0, 1, 0}, {0, 0, 0, 1}, {1, 0, 0, 1}, {0, 1, 1, 0} };
    for (int e = 0; e < 4; ++e) {
        uint16_t prev_top = 0, prev_bot = 0;
        for (int k = 0; k <= n; ++k) {
            int i, j;
            if (e == 0)      { i = k; j = 0; }
            else if (e == 1) { i = 0; j = k; }
            else if (e == 2) { i = n; j = k; }
            else             { i = k; j = n; }
            const uint16_t top = (uint16_t)(j * row + i);
            const V12 *tv = &s_vtx[s_draw_v0 + top];
            const uint16_t bot = put_v(tv->x, tv->y - 2.0f * TERRAIN_UNITS, tv->z, 0,
                                       tv->r * 0.8f, tv->g * 0.8f, tv->b * 0.8f, 255.0f);
            if (k > 0) {
                if (edge_dir[e][0] || edge_dir[e][3]) { put_tri(prev_top, prev_bot, top); put_tri(top, prev_bot, bot); }
                else { put_tri(prev_top, top, prev_bot); put_tri(top, bot, prev_bot); }
            }
            prev_top = top;
            prev_bot = bot;
        }
    }
}

/* ---- Box / cone primitives (flat-shaded faces) ------------------------------------ */

static void put_quad_face(const float p[4][3], int w, float r, float g, float b, float a, float units)
{
    const float ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
    const float vx = p[3][0] - p[0][0], vy = p[3][1] - p[0][1], vz = p[3][2] - p[0][2];
    float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const float nl = sqrtf(nx * nx + ny * ny + nz * nz) + 1e-6f;
    const float s = shade(nx / nl, ny / nl, nz / nl);
    uint16_t i[4];
    for (int k = 0; k < 4; ++k) i[k] = put_v(p[k][0] * units, p[k][1] * units, p[k][2] * units, w, r * s, g * s, b * s, a);
    put_tri(i[0], i[1], i[2]);
    put_tri(i[0], i[2], i[3]);
}

/* Axis-aligned box [x0,x1]x[y0,y1]x[z0,z1] (metres), outward CCW faces. */
static void put_box(float x0, float y0, float z0, float x1, float y1, float z1, int w,
                    float r, float g, float b, float units)
{
    const float f[6][4][3] = {
        { {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1} },   /* +z */
        { {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0} },   /* -z */
        { {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1} },   /* +x */
        { {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0} },   /* -x */
        { {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0} },   /* +y */
        { {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1} },   /* -y */
    };
    for (int k = 0; k < 6; ++k) put_quad_face(f[k], w, r, g, b, 0.0f, units);
}

static void put_cone(float cx, float cy, float cz, float radius, float height, float r, float g, float b)
{
    const uint16_t apex = put_v(cx * TERRAIN_UNITS, (cy + height) * TERRAIN_UNITS, cz * TERRAIN_UNITS, 0,
                                r * 1.05f, g * 1.05f, b * 1.05f, 0.0f);
    uint16_t ring[9];
    for (int k = 0; k <= 8; ++k) {
        const float a = (float)k * 6.2831853f / 8.0f;
        const float nx = cosf(a), nz = sinf(a);
        const float s = shade(nx * 0.8f, 0.55f, nz * 0.8f);
        ring[k] = put_v((cx + nx * radius) * TERRAIN_UNITS, cy * TERRAIN_UNITS, (cz + nz * radius) * TERRAIN_UNITS,
                        0, r * s, g * s, b * s, 0.0f);
    }
    for (int k = 0; k < 8; ++k) put_tri(apex, ring[k + 1], ring[k]);
}

static void build_cluster(void)
{
    begin_draw();
    for (int t = 0; t < 4; ++t) {                    /* 4 pines: trunk + 3 cones = 36 tris */
        const float x = (frand() - 0.5f) * 14.0f, z = (frand() - 0.5f) * 14.0f;
        const float y = 0.0f, k = 0.8f + frand() * 0.5f;
        put_box(x - 0.18f, y, z - 0.18f, x + 0.18f, y + 1.8f * k, z + 0.18f, 0, 0x4A, 0x3A, 0x2A, TERRAIN_UNITS);
        put_cone(x, y + 1.4f * k, z, 2.3f * k, 2.4f * k, 0x3E, 0x5A, 0x2A);
        put_cone(x, y + 2.7f * k, z, 1.8f * k, 2.2f * k, 0x44, 0x60, 0x2E);
        put_cone(x, y + 3.9f * k, z, 1.2f * k, 2.0f * k, 0x4A, 0x66, 0x32);
    }
    const float rx = (frand() - 0.5f) * 10.0f, rz = (frand() - 0.5f) * 10.0f;
    put_box(rx - 0.8f, -0.2f, rz - 0.6f, rx + 0.8f, 0.9f, rz + 0.6f, 0, 0x77, 0x74, 0x6C, TERRAIN_UNITS);
}

/* Soldier proxy: 13 boxes = 156 tris; part ids drive the limb swing. */
enum { P_TORSO, P_HEAD, P_HELMET, P_VEST, P_PACK, P_LUA, P_LLA, P_RUA, P_RLA, P_LUL, P_LLL, P_RUL, P_RLL };
static void build_soldier(void)
{
    begin_draw();
    const float u = CHAR_UNITS;
    put_box(-0.20f, 0.95f, -0.12f, 0.20f, 1.48f, 0.12f, P_TORSO, 0x5B, 0x61, 0x47, u);
    put_box(-0.11f, 1.50f, -0.11f, 0.11f, 1.72f, 0.11f, P_HEAD,  0xC3, 0x9A, 0x7A, u);
    put_box(-0.14f, 1.66f, -0.14f, 0.14f, 1.80f, 0.14f, P_HELMET, 0xFF, 0xFF, 0xFF, u);
    put_box(-0.23f, 1.05f, -0.15f, 0.23f, 1.42f, 0.15f, P_VEST,  0xFF, 0xFF, 0xFF, u);
    put_box(-0.17f, 1.02f, 0.15f, 0.17f, 1.45f, 0.32f, P_PACK,   0xFF, 0xFF, 0xFF, u);
    put_box(-0.33f, 1.18f, -0.07f, -0.21f, 1.46f, 0.07f, P_LUA,  0x5B, 0x61, 0x47, u);
    put_box(-0.33f, 0.92f, -0.07f, -0.21f, 1.18f, 0.07f, P_LLA,  0xC3, 0x9A, 0x7A, u);
    put_box(0.21f, 1.18f, -0.07f, 0.33f, 1.46f, 0.07f, P_RUA,    0x5B, 0x61, 0x47, u);
    put_box(0.21f, 0.92f, -0.07f, 0.33f, 1.18f, 0.07f, P_RLA,    0xC3, 0x9A, 0x7A, u);
    put_box(-0.18f, 0.50f, -0.09f, -0.02f, 0.95f, 0.09f, P_LUL,  0x4B, 0x4F, 0x55, u);
    put_box(-0.18f, 0.00f, -0.09f, -0.02f, 0.50f, 0.11f, P_LLL,  0x3A, 0x34, 0x2C, u);
    put_box(0.02f, 0.50f, -0.09f, 0.18f, 0.95f, 0.09f, P_RUL,    0x4B, 0x4F, 0x55, u);
    put_box(0.02f, 0.00f, -0.09f, 0.18f, 0.50f, 0.11f, P_RLL,    0x3A, 0x34, 0x2C, u);
}

/* Sky dome (unit directions * 16384) + a full-screen quad for the fill test. */
static void build_sky_and_quad(M4Scene *s)
{
    begin_draw();
    static const float elev[4] = { -5.0f, 10.0f, 30.0f, 60.0f };
    for (int ring = 0; ring < 4; ++ring) {
        const float e = elev[ring] * 3.14159265f / 180.0f;
        const float t = (float)ring / 4.0f;
        for (int k = 0; k < SKY_SEG; ++k) {
            const float a = (float)k * 6.2831853f / SKY_SEG;
            const float glow = 0.5f + 0.5f * cosf(a - 0.67f);              /* sun side */
            const float r = 0xC9 + (0x7F - 0xC9) * t + glow * 18.0f * (1.0f - t);
            const float g = 0xD2 + (0xA0 - 0xD2) * t + glow * 14.0f * (1.0f - t);
            const float b = 0xD6 + (0xBF - 0xD6) * t + glow * 6.0f * (1.0f - t);
            put_v(cosf(a) * cosf(e) * 16384.0f, sinf(e) * 16384.0f, sinf(a) * cosf(e) * 16384.0f, 0, r, g, b, 255.0f);
        }
    }
    const uint16_t apex = put_v(0.0f, 16384.0f, 0.0f, 0, 0x7F, 0xA0, 0xBF, 255.0f);
    for (int ring = 0; ring < 3; ++ring)
        for (int k = 0; k < SKY_SEG; ++k) {
            const uint16_t a = (uint16_t)(ring * SKY_SEG + k), b = (uint16_t)(ring * SKY_SEG + (k + 1) % SKY_SEG);
            put_tri(a, b, (uint16_t)(a + SKY_SEG));
            put_tri(b, (uint16_t)(b + SKY_SEG), (uint16_t)(a + SKY_SEG));
        }
    for (int k = 0; k < SKY_SEG; ++k)
        put_tri((uint16_t)(3 * SKY_SEG + k), (uint16_t)(3 * SKY_SEG + (k + 1) % SKY_SEG), apex);
    s->sky_index_count = s_ni;

    /* Fill-test quad: x,y in clip space * 16384, z = y so the detail UV varies. */
    s->quad_ibo_offset = s_ni * 2u;
    const uint16_t q0 = put_v(-16384, -16384, -16384, 0, 200, 200, 200, 255);
    const uint16_t q1 = put_v(16384, -16384, -16384, 0, 200, 200, 200, 255);
    const uint16_t q2 = put_v(16384, 16384, 16384, 0, 200, 200, 200, 255);
    const uint16_t q3 = put_v(-16384, 16384, 16384, 0, 200, 200, 200, 255);
    put_tri(q0, q1, q2);
    put_tri(q0, q2, q3);
}

/* Uploads the current class arrays into vbo/ibo slot k. */
static void upload_class(M4Scene *s, int k)
{
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[k]);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_nv * sizeof(V12)), s_vtx, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[k]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(s_ni * 2u), s_idx, GL_STATIC_DRAW);
}

static void record(M4Draw *d, uint32_t v0, uint32_t i0)
{
    d->vbo_offset = v0 * (uint32_t)sizeof(V12);
    d->ibo_offset = i0 * 2u;
    d->index_count = s_ni - i0;
}

/* ---- Textures ------------------------------------------------------------------- */

static GLuint make_texture_565(void)
{
    static uint16_t px[256 * 256];
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) {
            const float n = frand() * 0.6f + 0.2f * (0.5f + 0.5f * sinf(x * 0.2f) * cosf(y * 0.23f));
            const int v = (int)(96.0f + n * 80.0f);
            px[y * 256 + x] = (uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
        }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, px);
    glGenerateMipmap(GL_TEXTURE_2D);
    return t;
}

/* Any 64-bit pattern is a valid ETC1 block; build grey noise in
 * "individual" mode (diff bit 0) so no encoder is needed for the spike. */
static GLuint make_texture_etc1(void)
{
    static uint8_t blocks[64 * 64 * 8];
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    for (int level = 0, size = 256; size >= 1; ++level, size >>= 1) {
        const int bw = (size + 3) / 4, bh = (size + 3) / 4, n = bw * bh;
        for (int i = 0; i < n; ++i) {
            uint8_t *b = &blocks[i * 8];
            const int c1 = 6 + (int)(frand() * 4.0f), c2 = 6 + (int)(frand() * 4.0f);   /* 4-bit greys */
            b[0] = (uint8_t)((c1 << 4) | c2);                       /* R1 R2 */
            b[1] = b[0];                                            /* G1 G2 */
            b[2] = b[0];                                            /* B1 B2 */
            b[3] = (uint8_t)(((int)(frand() * 3.0f) << 5) | ((int)(frand() * 3.0f) << 2));   /* tables, diff=0, flip=0 */
            for (int k = 4; k < 8; ++k) b[k] = (uint8_t)(frand() * 256.0f);
        }
        glCompressedTexImage2D(GL_TEXTURE_2D, level, GL_ETC1_RGB8_OES, size, size, 0, n * 8, blocks);
    }
    return t;
}

static void set_tex_params(void)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

/* ---- Init ------------------------------------------------------------------------ */

typedef struct Cand { float x, z, dist; } Cand;

static int cmp_dist(const void *a, const void *b)
{
    const float da = ((const Cand *)a)->dist, db = ((const Cand *)b)->dist;
    return (da > db) - (da < db);
}

static void place_on_arc(M4Draw *d, float dmin, float dmax, float half_angle_deg, float frac)
{
    const float dist = dmin + (dmax - dmin) * frac;
    const float a = (frand() * 2.0f - 1.0f) * half_angle_deg * 3.14159265f / 180.0f;
    d->ox = sinf(a) * dist;
    d->oz = -cosf(a) * dist;
    d->oy = terrain_h(d->ox, d->oz);
    d->dist = dist;
    d->yaw = frand() * 360.0f;
}

int m4_scene_gl_init(M4Scene *s, const GlCaps *caps)
{
    memset(s, 0, sizeof *s);
    s_rng = 0x2545F491u;
    s->prog_world = gl_build_program("m4_world", k_world_vs, k_world_fs);
    s->prog_char = gl_build_program("m4_char", k_m4_char_vs, k_m4_char_fs);
    s->prog_unlit = gl_build_program("m4_unlit", k_unlit_vs, k_unlit_fs);
    if (!s->prog_world || !s->prog_char || !s->prog_unlit) return 0;

    s->w_mvp = glGetUniformLocation(s->prog_world, "u_mvp");
    s->w_cam = glGetUniformLocation(s->prog_world, "u_cam");
    s->w_fog = glGetUniformLocation(s->prog_world, "u_fog");
    s->w_uv = glGetUniformLocation(s->prog_world, "u_uv_scale");
    s->w_fogcol = glGetUniformLocation(s->prog_world, "u_fog_col");
    glUseProgram(s->prog_world);
    glUniform1i(glGetUniformLocation(s->prog_world, "u_tex"), 0);
    s->c_mvp = glGetUniformLocation(s->prog_char, "u_mvp");
    s->c_cam = glGetUniformLocation(s->prog_char, "u_cam");
    s->c_fog = glGetUniformLocation(s->prog_char, "u_fog");
    s->c_part = glGetUniformLocation(s->prog_char, "u_part");
    s->c_tint = glGetUniformLocation(s->prog_char, "u_tint");
    s->c_fogcol = glGetUniformLocation(s->prog_char, "u_fog_col");
    s->u_mvp = glGetUniformLocation(s->prog_unlit, "u_mvp");
    s->u_scale = glGetUniformLocation(s->prog_unlit, "u_pos_scale");
    s->u_sky = glGetUniformLocation(s->prog_unlit, "u_sky");

    glGenBuffers(5, s->vbo);
    glGenBuffers(5, s->ibo);
    s->cam_y = terrain_h(0.0f, 0.0f) + 1.8f;

    /* Terrain: chunk candidates in front of the camera (yaw 0 looks along -Z),
     * sorted near to far; the nearest 10 get LOD0, all 44 get LOD1. */
    static Cand cand[12 * 10];
    int nc = 0;
    for (int j = -8; j <= 1; ++j)
        for (int i = -6; i <= 5; ++i) {
            const float x = (i + 0.5f) * CHUNK_M, z = (j + 0.5f) * CHUNK_M;
            const float d = sqrtf(x * x + z * z);
            const float ang = atan2f(x, -z) * 180.0f / 3.14159265f;
            if (d < 95.0f || (ang > -70.0f && ang < 70.0f)) { cand[nc].x = x; cand[nc].z = z; cand[nc].dist = d; ++nc; }
        }
    qsort(cand, (size_t)nc, sizeof cand[0], cmp_dist);
    if (nc > M4_MAX_CHUNKS) nc = M4_MAX_CHUNKS;

    begin_class();
    for (int c = 0; c < M4_MAX_LOD0 && c < nc; ++c) {
        const uint32_t v0 = s_nv, i0 = s_ni;
        build_chunk(cand[c].x - CHUNK_M * 0.5f, cand[c].z - CHUNK_M * 0.5f, 16);
        M4Draw *d = &s->lod0[c];
        d->ox = cand[c].x - CHUNK_M * 0.5f; d->oy = 0.0f; d->oz = cand[c].z - CHUNK_M * 0.5f;
        d->scale = 1.0f / TERRAIN_UNITS; d->dist = cand[c].dist;
        record(d, v0, i0);
    }
    upload_class(s, 0);
    begin_class();
    for (int c = 0; c < nc; ++c) {
        const uint32_t v0 = s_nv, i0 = s_ni;
        build_chunk(cand[c].x - CHUNK_M * 0.5f, cand[c].z - CHUNK_M * 0.5f, 8);
        M4Draw *d = &s->lod1[c];
        d->ox = cand[c].x - CHUNK_M * 0.5f; d->oy = 0.0f; d->oz = cand[c].z - CHUNK_M * 0.5f;
        d->scale = 1.0f / TERRAIN_UNITS; d->dist = cand[c].dist;
        record(d, v0, i0);
    }
    upload_class(s, 1);
    const uint32_t terrain_tris = (s->lod0[0].index_count + s->lod1[0].index_count) / 3;

    /* Tree/rock clusters 20-200 m ahead, near to far. */
    begin_class();
    for (int k = 0; k < M4_MAX_OBJ; ++k) {
        const uint32_t v0 = s_nv, i0 = s_ni;
        build_cluster();
        M4Draw *d = &s->obj[k];
        place_on_arc(d, 20.0f, 200.0f, 40.0f, powf((float)k / M4_MAX_OBJ, 0.8f));
        d->yaw = 0.0f;                 /* keep u_cam exact for the fog distance */
        d->scale = 1.0f / TERRAIN_UNITS;
        record(d, v0, i0);
    }
    upload_class(s, 2);

    /* Soldiers 8-60 m ahead (every draw uses the same mesh, like real bots). */
    begin_class();
    const uint32_t v0 = s_nv, i0 = s_ni;
    build_soldier();
    M4Draw soldier;
    memset(&soldier, 0, sizeof soldier);
    record(&soldier, v0, i0);
    upload_class(s, 3);
    for (int k = 0; k < M4_MAX_CHAR; ++k) {
        s->chr[k] = soldier;
        place_on_arc(&s->chr[k], 8.0f, 60.0f, 30.0f, (float)k / M4_MAX_CHAR);
        s->chr[k].scale = 1.0f / CHAR_UNITS;
    }

    begin_class();
    build_sky_and_quad(s);
    upload_class(s, 4);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    s->tex_565 = make_texture_565();
    set_tex_params();
    if (caps->ext_etc1) {
        s->tex_etc1 = make_texture_etc1();
        set_tex_params();
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    LOGI("m4 scene: %d chunk candidates; per draw tris: LOD0 %u LOD1 %u cluster %u soldier %u sky %u (base terrain %u)",
         nc, s->lod0[0].index_count / 3, s->lod1[0].index_count / 3, s->obj[0].index_count / 3,
         s->chr[0].index_count / 3, s->sky_index_count / 3, terrain_tris);
    s->ready = gl_check_errors("m4_scene_gl_init") == 0;
    return s->ready;
}

void m4_scene_gl_lost(M4Scene *s) { memset(s, 0, sizeof *s); }

/* ---- Render ------------------------------------------------------------------------ */

static void bind_v12(uint32_t vbo_offset)
{
    const char *base = (const char *)(uintptr_t)vbo_offset;
    glVertexAttribPointer(ATTR_POS, 4, GL_SHORT, GL_FALSE, sizeof(V12), base + offsetof(V12, x));
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V12), base + offsetof(V12, r));
}

static void draw_world(const M4Scene *s, const M4Draw *d, const Mat4 *vp, const float cam[3], RenderCounters *rc)
{
    Mat4 m = mat4_translate_scale(d->ox - cam[0], d->oy - cam[1], d->oz - cam[2], d->scale);
    if (d->yaw != 0.0f) {
        const Mat4 r = mat4_rotate_y(d->yaw);
        m = mat4_mul(&m, &r);
    }
    const Mat4 mvp = mat4_mul(vp, &m);
    glUniformMatrix4fv(s->w_mvp, 1, GL_FALSE, mvp.m);
    /* Camera in model units (rotation ignored for the fog distance: fine for a spike). */
    glUniform3f(s->w_cam, (cam[0] - d->ox) / d->scale, (cam[1] - d->oy) / d->scale, (cam[2] - d->oz) / d->scale);
    glUniform4f(s->w_fog, FOG_START_M, 1.0f / (FOG_END_M - FOG_START_M), d->scale, 0.0f);
    bind_v12(d->vbo_offset);
    glDrawElements(GL_TRIANGLES, (GLsizei)d->index_count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)d->ibo_offset);
    rc->draws++;
    rc->tris += d->index_count / 3;
}

static int scaled(int base, int pct, int maxn)
{
    int n = (base * pct + 50) / 100;
    if (n < 1) n = 1;
    return n > maxn ? maxn : n;
}

void m4_scene_render(M4Scene *s, const M4Params *p, float t, int32_t w, int32_t h, RenderCounters *rc)
{
    const float fog_r = 0xB8 / 255.0f, fog_g = 0xC2 / 255.0f, fog_b = 0xC4 / 255.0f;
    glViewport(0, 0, w, h);
    glClearColor(fog_r, fog_g, fog_b, 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (!s->ready) return;

    const Mat4 proj = mat4_perspective(p->fov_deg > 1.0f ? p->fov_deg : 60.0f, (float)w / (float)h, NEAR_M, FAR_M);
    const Mat4 view = mat4_view_yaw_pitch(p->yaw_deg, -6.0f + p->pitch_deg, NULL);
    const Mat4 vp = mat4_mul(&proj, &view);
    const float cam[3] = { p->cam_x, terrain_h(p->cam_x, p->cam_z) + 1.8f, p->cam_z };

    const int n0 = scaled(5, p->load_pct, M4_MAX_LOD0);
    const int nt = scaled(22, p->load_pct, M4_MAX_CHUNKS);
    const int no = scaled(24, p->load_pct, M4_MAX_OBJ);
    const int nch = scaled(12, p->load_pct, M4_MAX_CHAR);
    const int rev = p->back_to_front;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);

    /* P0: terrain + objects */
    glUseProgram(s->prog_world);
    glUniform1f(s->w_uv, 1.0f / (DETAIL_REPEAT_M * TERRAIN_UNITS));
    glUniform3f(s->w_fogcol, fog_r, fog_g, fog_b);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (p->use_etc1 && s->tex_etc1) ? s->tex_etc1 : s->tex_565);

    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[0]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[0]);
    for (int k = 0; k < n0; ++k) draw_world(s, &s->lod0[rev ? n0 - 1 - k : k], &vp, cam, rc);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[1]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[1]);
    for (int k = n0; k < nt; ++k) draw_world(s, &s->lod1[rev ? nt - 1 - (k - n0) : k], &vp, cam, rc);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[2]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[2]);
    for (int k = 0; k < no; ++k) draw_world(s, &s->obj[rev ? no - 1 - k : k], &vp, cam, rc);

    /* P1: soldiers with animated limbs and gear tints */
    glUseProgram(s->prog_char);
    glUniform3f(s->c_fogcol, fog_r, fog_g, fog_b);
    float part[16][4], tint[16][4];
    for (int i = 0; i < 16; ++i) {
        part[i][0] = 1.0f; part[i][1] = 0.0f; part[i][2] = 0.0f; part[i][3] = 0.0f;
        tint[i][0] = tint[i][1] = tint[i][2] = tint[i][3] = 1.0f;
    }
    tint[P_HELMET][0] = 0x4F / 255.0f; tint[P_HELMET][1] = 0x5A / 255.0f; tint[P_HELMET][2] = 0x3A / 255.0f;
    tint[P_VEST][0] = 0x8C / 255.0f;   tint[P_VEST][1] = 0x8A / 255.0f;   tint[P_VEST][2] = 0x6A / 255.0f;
    tint[P_PACK][0] = 0x2E / 255.0f;   tint[P_PACK][1] = 0x30 / 255.0f;   tint[P_PACK][2] = 0x34 / 255.0f;
    glUniform4fv(s->c_tint, 16, &tint[0][0]);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[3]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[3]);
    for (int k = 0; k < nch; ++k) {
        const M4Draw *d = &s->chr[rev ? nch - 1 - k : k];
        const float sw = 0.45f * sinf(t * 6.0f + (float)k);              /* walk cycle */
        const float c = cosf(sw), sn = sinf(sw);
        const int legs[2][2] = { { P_LUL, P_LLL }, { P_RUL, P_RLL } }, arms[2][2] = { { P_LUA, P_LLA }, { P_RUA, P_RLA } };
        for (int side = 0; side < 2; ++side) {
            const float sgn = side ? -1.0f : 1.0f;
            for (int q = 0; q < 2; ++q) {
                float *lp = part[legs[side][q]], *ap = part[arms[side][q]];
                lp[0] = c; lp[1] = sgn * sn; lp[2] = 0.95f * CHAR_UNITS; lp[3] = 0.0f;
                ap[0] = c; ap[1] = -sgn * sn * 0.8f; ap[2] = 1.45f * CHAR_UNITS; ap[3] = 0.0f;
            }
        }
        glUniform4fv(s->c_part, 16, &part[0][0]);
        Mat4 m = mat4_translate_scale(d->ox - cam[0], d->oy - cam[1], d->oz - cam[2], d->scale);
        const Mat4 r = mat4_rotate_y(d->yaw);
        m = mat4_mul(&m, &r);
        const Mat4 mvp = mat4_mul(&vp, &m);
        glUniformMatrix4fv(s->c_mvp, 1, GL_FALSE, mvp.m);
        glUniform3f(s->c_cam, (cam[0] - d->ox) / d->scale, (cam[1] - d->oy) / d->scale, (cam[2] - d->oz) / d->scale);
        glUniform4f(s->c_fog, FOG_START_M, 1.0f / (FOG_END_M - FOG_START_M), d->scale, 0.0f);
        bind_v12(d->vbo_offset);
        glDrawElements(GL_TRIANGLES, (GLsizei)d->index_count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)d->ibo_offset);
        rc->draws++;
        rc->tris += d->index_count / 3;
    }

    /* Fill-rate test: full-screen textured P0 layers, no depth test. */
    if (p->fill_layers > 0) {
        glUseProgram(s->prog_world);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glBindBuffer(GL_ARRAY_BUFFER, s->vbo[4]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[4]);
        Mat4 m = mat4_identity();
        m.m[0] = m.m[5] = 1.0f / 16384.0f;
        m.m[10] = 0.0f;
        glUniformMatrix4fv(s->w_mvp, 1, GL_FALSE, m.m);
        glUniform3f(s->w_cam, 0.0f, 0.0f, -200000.0f);
        glUniform4f(s->w_fog, FOG_START_M, 1.0f / (FOG_END_M - FOG_START_M), 1.0f / 1024.0f, 0.0f);
        bind_v12(0);
        for (int k = 0; k < p->fill_layers; ++k) {
            glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)s->quad_ibo_offset);
            rc->draws++;
            rc->tris += 2;
        }
        glEnable(GL_DEPTH_TEST);
    }

    /* P2: sky last, only where nothing was drawn (depth = far, LEQUAL). */
    glUseProgram(s->prog_unlit);
    glDisable(GL_CULL_FACE);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glUniformMatrix4fv(s->u_mvp, 1, GL_FALSE, vp.m);
    glUniform1f(s->u_scale, (FAR_M * 0.5f) / 16384.0f);
    glUniform1f(s->u_sky, 1.0f);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo[4]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo[4]);
    bind_v12(0);
    glDrawElements(GL_TRIANGLES, (GLsizei)s->sky_index_count, GL_UNSIGNED_SHORT, 0);
    rc->draws++;
    rc->tris += s->sky_index_count / 3;

    /* Leave state as the UI batch expects it. */
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_DEPTH_TEST);
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

#endif /* SR_DEV_TOOLS */
