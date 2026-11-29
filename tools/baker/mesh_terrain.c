/* Survive Royale baker - terrain chunk meshes (PLAN.md 4.3, stage 10).
 * Per chunk: LOD0 (16x16 quads, every 2nd heightmap sample) and LOD1 (8x8,
 * every 4th), both with skirts. Vertices come straight from the quantised
 * heightmap, so neighbouring chunks at the same LOD share edge heights
 * exactly; skirts hide LOD0/LOD1 cracks. Colours are PROVISIONAL (height +
 * slope tint, simple sun); M8 bakes the real palette, lighting and AO. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

/* Detail-texture weight in vertex alpha: 0 until M8 bakes the detail texture. */
#define DETAIL_WEIGHT 0

void bytes_put(Bytes *b, const void *src, uint32_t n)
{
    memcpy(bytes_grow(b, n), src, n);
}

uint8_t *bytes_grow(Bytes *b, uint32_t n)
{
    if (b->size + n > b->cap) {
        uint32_t cap = b->cap ? b->cap : 65536;
        while (cap < b->size + n) cap *= 2;
        b->p = (uint8_t *)realloc(b->p, cap);
        if (!b->p) { fprintf(stderr, "out of memory\n"); exit(9); }
        memset(b->p + b->cap, 0, cap - b->cap);
        b->cap = cap;
    }
    uint8_t *r = b->p + b->size;
    b->size += n;
    return r;
}

static int16_t q16(double v)
{
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}

static uint8_t c8(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

static void mix3(const double a[3], const double b[3], double t, double o[3])
{
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    for (int k = 0; k < 3; ++k) o[k] = a[k] + (b[k] - a[k]) * t;
}

/* Provisional colour at heightmap sample (xi, zi). */
static void sample_colour(const Map *m, int xi, int zi, double rgb[3])
{
    static const double sand[3] = { 0xB9, 0xAD, 0x88 }, grass[3] = { 0x6F, 0x7B, 0x3F };
    static const double dry[3] = { 0xA8, 0x9A, 0x55 }, rock[3] = { 0x77, 0x74, 0x6C };
    static const double under[3] = { 0x5E, 0x6E, 0x5A };
    const double h = hq_m(m, xi, zi);
    const double dx = (hq_m(m, xi + 1, zi) - hq_m(m, xi - 1, zi)) / (2.0 * HM_STEP_M);
    const double dz = (hq_m(m, xi, zi + 1) - hq_m(m, xi, zi - 1)) / (2.0 * HM_STEP_M);
    const double nl = sqrt(dx * dx + 1.0 + dz * dz);
    const double slope = sqrt(dx * dx + dz * dz);

    double c[3];
    if (h < MAP_SEA_LEVEL_M) memcpy(c, under, sizeof c);          /* water surface comes in M10 */
    else if (h < MAP_SEA_LEVEL_M + 1.2) memcpy(c, sand, sizeof c);
    else mix3(grass, dry, (h - 11.2) / 22.8, c);
    if (h > 34.0) { double r[3]; mix3(c, rock, (h - 34.0) / 8.0, r); memcpy(c, r, sizeof c); }
    if (slope > 0.45) { double r[3]; mix3(c, rock, (slope - 0.45) / 0.35, r); memcpy(c, r, sizeof c); }

    /* Sun (0.55, 0.45, 0.70) normalised by hand: |s| = 0.9970 */
    const double ndl = (-dx * 0.5516 + 1.0 * 0.4513 + -dz * 0.7021) / nl;
    const double shade = 0.55 + 0.60 * (ndl > 0.0 ? ndl : 0.0);
    for (int k = 0; k < 3; ++k) rgb[k] = c[k] * shade;
}

static void put_vertex(Bytes *vb, double lx, double y, double lz, const double rgb[3], uint8_t a)
{
    uint8_t *v = bytes_grow(vb, MAP_VERTEX_STRIDE);
    le_wr16(v + 0, (uint16_t)q16(lx * MAP_POS_UNITS));
    le_wr16(v + 2, (uint16_t)q16(y * MAP_POS_UNITS));
    le_wr16(v + 4, (uint16_t)q16(lz * MAP_POS_UNITS));
    le_wr16(v + 6, 0);
    v[8] = c8(rgb[0]); v[9] = c8(rgb[1]); v[10] = c8(rgb[2]); v[11] = a;
}

static void put_tri(Bytes *ib, uint32_t a, uint32_t b, uint32_t c)
{
    uint8_t *p = bytes_grow(ib, 6);
    le_wr16(p, (uint16_t)a); le_wr16(p + 2, (uint16_t)b); le_wr16(p + 4, (uint16_t)c);
}

/* One LOD of one chunk. Returns vertex count; appends to vb/ib. */
static uint32_t build_lod(const Map *m, int cx, int cz, int quads, Bytes *vb, Bytes *ib,
                          double *ymin, double *ymax, uint32_t *tris)
{
    const int step = CHUNK_SAMPLES / quads, row = quads + 1;
    const uint32_t v0 = vb->size / MAP_VERTEX_STRIDE;
    double rgb[3];
    for (int j = 0; j <= quads; ++j)
        for (int i = 0; i <= quads; ++i) {
            const int xi = cx * CHUNK_SAMPLES + i * step, zi = cz * CHUNK_SAMPLES + j * step;
            const double y = hq_m(m, xi, zi);
            sample_colour(m, xi, zi, rgb);
            put_vertex(vb, i * step * HM_STEP_M, y, j * step * HM_STEP_M, rgb, DETAIL_WEIGHT);
            if (y < *ymin) *ymin = y;
            if (y > *ymax) *ymax = y;
        }
    uint32_t t = 0;
    for (int j = 0; j < quads; ++j)
        for (int i = 0; i < quads; ++i) {
            const uint32_t a = (uint32_t)(j * row + i), b = a + 1, c = a + (uint32_t)row, d = c + 1;
            put_tri(ib, a, c, b);          /* CCW seen from above */
            put_tri(ib, b, c, d);
            t += 2;
        }
    /* Skirts: a copy of each edge vertex MAP_SKIRT_M lower (drawn without culling). */
    for (int e = 0; e < 4; ++e) {
        uint32_t prev_top = 0, prev_bot = 0;
        for (int k = 0; k <= quads; ++k) {
            const int i = (e == 0 || e == 3) ? k : (e == 1 ? 0 : quads);
            const int j = (e == 1 || e == 2) ? k : (e == 0 ? 0 : quads);
            const uint32_t top = (uint32_t)(j * row + i);
            const int xi = cx * CHUNK_SAMPLES + i * step, zi = cz * CHUNK_SAMPLES + j * step;
            const double y = hq_m(m, xi, zi) - MAP_SKIRT_M;
            sample_colour(m, xi, zi, rgb);
            for (int q = 0; q < 3; ++q) rgb[q] *= 0.75;
            const uint32_t bot = vb->size / MAP_VERTEX_STRIDE - v0;
            put_vertex(vb, i * step * HM_STEP_M, y, j * step * HM_STEP_M, rgb, DETAIL_WEIGHT);
            if (y < *ymin) *ymin = y;
            if (k > 0) { put_tri(ib, prev_top, top, prev_bot); put_tri(ib, top, bot, prev_bot); t += 2; }
            prev_top = top;
            prev_bot = bot;
        }
    }
    *tris = t;
    return vb->size / MAP_VERTEX_STRIDE - v0;
}

void terrain_mesh_build(const Map *m, TerrainMesh *t, MapStats *s)
{
    memset(t->chunks, 0, sizeof t->chunks);
    s->terrain_vertices = 0;
    for (int cz = 0; cz < (int)MAP_CHUNK_COUNT; ++cz)
        for (int cx = 0; cx < (int)MAP_CHUNK_COUNT; ++cx) {
            uint8_t *e = &t->chunks[(cz * MAP_CHUNK_COUNT + cx) * MAP_CHUNK_ENTRY_SIZE];
            double ymin = 1e9, ymax = -1e9;
            uint32_t tris0 = 0, tris1 = 0;
            for (int lod = 0; lod < 2; ++lod) {
                const uint32_t vb_off = t->vb.size, ib_off = t->ib.size;
                const uint32_t n = build_lod(m, cx, cz, lod ? MAP_LOD1_QUADS : MAP_LOD0_QUADS, &t->vb, &t->ib,
                                             &ymin, &ymax, lod ? &tris1 : &tris0);
                le_wr32(e + (lod ? MC_LOD1_VB : MC_LOD0_VB), vb_off);
                le_wr32(e + (lod ? MC_LOD1_VCOUNT : MC_LOD0_VCOUNT), n);
                le_wr32(e + (lod ? MC_LOD1_IB : MC_LOD0_IB), ib_off);
                le_wr32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT), (t->ib.size - ib_off) / 2u);
                s->terrain_vertices += n;
            }
            le_wr32(e + MC_MIN_Y, (uint32_t)(int32_t)q16(ymin * MAP_POS_UNITS));
            le_wr32(e + MC_MAX_Y, (uint32_t)(int32_t)q16(ymax * MAP_POS_UNITS));
            s->terrain_tris_lod0 = tris0;
            s->terrain_tris_lod1 = tris1;
        }
}
