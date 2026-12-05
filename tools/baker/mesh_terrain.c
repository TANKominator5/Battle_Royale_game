/* Survive Royale baker - terrain chunk meshes (PLAN.md 4.3, stage 10).
 * Per chunk: LOD0 (16x16 quads, every 2nd heightmap sample) and LOD1 (8x8,
 * every 4th), both with skirts. Vertices come straight from the quantised
 * heightmap, so neighbouring chunks at the same LOD share edge heights
 * exactly; skirts hide LOD0/LOD1 cracks. Colours are PROVISIONAL (height +
 * slope tint) in M6; since M8 they come from lighting.c (palette, sun, shadow, AO). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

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

/* Baked colour (palette + light, lighting.c) at heightmap sample (xi, zi). */
static void sample_colour(const Map *m, int xi, int zi, double rgb[3])
{
    if (xi < 0) xi = 0;
    if (zi < 0) zi = 0;
    if (xi > HM_N - 1) xi = HM_N - 1;
    if (zi > HM_N - 1) zi = HM_N - 1;
    const float *l = m->lit[zi * HM_N + xi];
    rgb[0] = l[0]; rgb[1] = l[1]; rgb[2] = l[2];
}

static uint8_t sample_detail(const Map *m, int xi, int zi)
{
    if (xi > HM_N - 1) xi = HM_N - 1;
    if (zi > HM_N - 1) zi = HM_N - 1;
    return m->detail[zi * HM_N + xi];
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

/* ---- Water + roads (M10) ------------------------------------------------- */

#define WATER_CELL      4                    /* heightmap steps per water cell (= LOD1 quad) */
#define ROAD_HALF_M     (MAP_ROAD_WIDTH_M * 0.5)

static void water_rgb(double depth, double rgb[3])
{
    static const double shallow[3] = { 0x78, 0x93, 0x8A }, mid[3] = { 0x4F, 0x7A, 0x8C }, deep[3] = { 0x3A, 0x5E, 0x70 };
    static const double light[3] = { 0.663 * 0.62 + 1.00 * 1.05 * 0.4226, 0.714 * 0.62 + 0.91 * 1.05 * 0.4226,
                                     0.753 * 0.62 + 0.78 * 1.05 * 0.4226 };
    const double t1 = clampd(depth / 1.5, 0.0, 1.0), t2 = clampd((depth - 1.5) / 4.0, 0.0, 1.0);
    double o[3];
    for (int k = 0; k < 3; ++k) {
        const double c = t2 > 0.0 ? mid[k] + (deep[k] - mid[k]) * t2 : shallow[k] + (mid[k] - shallow[k]) * t1;
        o[k] = c * light[k];
    }
    const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
    for (int k = 0; k < 3; ++k) rgb[k] = lum + (o[k] - lum) * 0.85;
}

void water_colour(const Map *m, double x, double z, double rgb[3])
{
    water_rgb(MAP_SEA_LEVEL_M - hm_bilinear(m, x, z), rgb);
}

static int cell_has_water(const Map *m, int xi0, int zi0)
{
    for (int dz = 0; dz <= WATER_CELL; ++dz)
        for (int dx = 0; dx <= WATER_CELL; ++dx)
            if (hm_in_water(m, xi0 + dx, zi0 + dz)) return 1;
    return 0;
}

static void road_colour(const Map *m, double x, double z, int asphalt, double rgb[3])
{
    static const double dirt[3] = { 0x8A, 0x7A, 0x5E }, tar[3] = { 0x4A, 0x4C, 0x4E };
    int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
    xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
    zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
    const float *l = m->light[zi * HM_N + xi];
    double o[3];
    for (int k = 0; k < 3; ++k) o[k] = (asphalt ? tar[k] : dirt[k]) * 0.92 * l[k];
    const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
    for (int k = 0; k < 3; ++k) rgb[k] = lum + (o[k] - lum) * 0.85;
}

/* Unit perpendicular of road point k (from the neighbouring points). */
static void road_perp(const Road *r, int k, double *px, double *pz)
{
    const int a = k > 0 ? k - 1 : 0, b = k + 1 < r->n ? k + 1 : r->n - 1;
    double tx = r->x[b] - r->x[a], tz = r->z[b] - r->z[a];
    const double l = sqrt(tx * tx + tz * tz);
    tx /= l; tz /= l;
    *px = -tz; *pz = tx;
}

/* One LOD of one chunk. Returns vertex count; appends to vb/ib. */
static uint32_t build_lod(const Map *m, int cx, int cz, int quads, int lod, Bytes *vb, Bytes *ib,
                          double *ymin, double *ymax, uint32_t *tris, MapStats *st)
{
    const int step = CHUNK_SAMPLES / quads, row = quads + 1;
    const uint32_t v0 = vb->size / MAP_VERTEX_STRIDE;
    const double ox = cx * MAP_CHUNK_M, oz = cz * MAP_CHUNK_M;
    double rgb[3];
    for (int j = 0; j <= quads; ++j)
        for (int i = 0; i <= quads; ++i) {
            const int xi = cx * CHUNK_SAMPLES + i * step, zi = cz * CHUNK_SAMPLES + j * step;
            const double y = hq_m(m, xi, zi);
            sample_colour(m, xi, zi, rgb);
            put_vertex(vb, i * step * HM_STEP_M, y, j * step * HM_STEP_M, rgb, sample_detail(m, xi, zi));
            if (y < *ymin) *ymin = y;
            if (y > *ymax) *ymax = y;
        }
    uint32_t t = 0;
    for (int j = 0; j < quads; ++j)
        for (int i = 0; i < quads; ++i) {
            const int xi = cx * CHUNK_SAMPLES + i * step, zi = cz * CHUNK_SAMPLES + j * step;
            if (hm_in_water(m, xi, zi) && hm_in_water(m, xi + step, zi) &&
                hm_in_water(m, xi, zi + step) && hm_in_water(m, xi + step, zi + step))
                continue;                  /* fully under the opaque water plane */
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
            put_vertex(vb, i * step * HM_STEP_M, y, j * step * HM_STEP_M, rgb, sample_detail(m, xi, zi));
            if (y < *ymin) *ymin = y;
            if (k > 0) { put_tri(ib, prev_top, top, prev_bot); put_tri(ib, top, bot, prev_bot); t += 2; }
            prev_top = top;
            prev_bot = bot;
        }
    }
    /* Water: one quad per 4x4-sample cell that touches water (same in both LODs).
     * Cells whose 4 corners are all at full depth have the same (saturated)
     * colour: they are merged into greedy rectangles. The water is one flat
     * plane, so the T-junctions this creates cannot open cracks in depth. */
    enum { CELLS = CHUNK_SAMPLES / WATER_CELL };
    uint8_t kind[CELLS][CELLS];                 /* 0 dry, 1 water, 2 deep (mergeable), 3 done */
    for (int j = 0; j < CELLS; ++j)
        for (int i = 0; i < CELLS; ++i) {
            const int xi = cx * CHUNK_SAMPLES + i * WATER_CELL, zi = cz * CHUNK_SAMPLES + j * WATER_CELL;
            kind[j][i] = 0;
            if (!cell_has_water(m, xi, zi)) continue;
            int deep = 1;
            for (int q = 0; q < 4 && deep; ++q)
                if (MAP_SEA_LEVEL_M - hq_m(m, xi + (q & 1) * WATER_CELL, zi + (q >> 1) * WATER_CELL) < 5.5) deep = 0;
            kind[j][i] = (uint8_t)(deep ? 2 : 1);
        }
    for (int j = 0; j < CELLS; ++j)
        for (int i = 0; i < CELLS; ++i) {
            if (kind[j][i] != 1 && kind[j][i] != 2) continue;
            int w = 1, h = 1;
            if (kind[j][i] == 2) {
                while (i + w < CELLS && kind[j][i + w] == 2) ++w;
                for (int ok = 1; ok && j + h < CELLS; ) {
                    for (int k = 0; k < w; ++k) if (kind[j + h][i + k] != 2) { ok = 0; break; }
                    if (ok) ++h;
                }
            }
            for (int b = 0; b < h; ++b)
                for (int a = 0; a < w; ++a) kind[j + b][i + a] = 3;
            const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
            for (int q = 0; q < 4; ++q) {
                const int qi = i + (q & 1) * w, qj = j + (q >> 1) * h;
                const double lx = qi * WATER_CELL * HM_STEP_M, lz = qj * WATER_CELL * HM_STEP_M;
                water_colour(m, ox + lx, oz + lz, rgb);
                put_vertex(vb, lx, MAP_SEA_LEVEL_M, lz, rgb, 0);
            }
            put_tri(ib, base, base + 2, base + 1);
            put_tri(ib, base + 1, base + 2, base + 3);
            t += 2;
            if (lod == 0) st->water_tris += 2;
            if (MAP_SEA_LEVEL_M > *ymax) *ymax = MAP_SEA_LEVEL_M;
        }
    /* Road ribbons: segments whose midpoint lies in this chunk. */
    const double lift = lod == 0 ? 0.10 : 0.35;
    for (int r = 0; r < m->nroads; ++r) {
        const Road *rd = &m->roads[r];
        const double lift_r = lift + (rd->asphalt ? 0.03 : 0.0);
        for (int k = 0; k + 1 < rd->n; ++k) {
            const double mx = 0.5 * (rd->x[k] + rd->x[k + 1]), mz = 0.5 * (rd->z[k] + rd->z[k + 1]);
            if ((int)(mx / MAP_CHUNK_M) != cx || (int)(mz / MAP_CHUNK_M) != cz) continue;
            const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
            for (int q = 0; q < 4; ++q) {
                const int pk = k + (q >> 1);
                double px, pz;
                road_perp(rd, pk, &px, &pz);
                const double side = (q & 1) ? -ROAD_HALF_M : ROAD_HALF_M;
                const double wx = rd->x[pk] + px * side, wz = rd->z[pk] + pz * side;
                const double y = hm_bilinear(m, wx, wz) + lift_r;
                road_colour(m, wx, wz, rd->asphalt, rgb);
                put_vertex(vb, wx - ox, y, wz - oz, rgb, (uint8_t)(rd->asphalt ? 110 : 255));
                if (y > *ymax) *ymax = y;
            }
            put_tri(ib, base, base + 2, base + 1);
            put_tri(ib, base + 1, base + 2, base + 3);
            t += 2;
            if (lod == 0) st->road_tris += 2;
        }
    }
    /* Compound perimeter walls (stage 7). */
    {
        const uint32_t wt = compound_walls_emit(m, cx, cz, lod, vb, ib, v0, ymin, ymax);
        if (lod == 0) st->house_tris_lod0 += wt; else st->house_tris_lod1 += wt;
        t += wt;
    }
    /* Houses (stage 6), switching LOD with their chunk. */
    for (int hi = 0; hi < m->nhouses; ++hi) {
        const House *hh = &m->houses[hi];
        if ((int)(hh->x / MAP_CHUNK_M) != cx || (int)(hh->z / MAP_CHUNK_M) != cz) continue;
        const uint32_t ht = house_emit(m, hh, lod, vb, ib, v0, ox, oz, ymin, ymax);
        if (lod == 0) st->house_tris_lod0 += ht; else st->house_tris_lod1 += ht;
        t += ht;
    }
    /* Pines + rocks (stage 8), switching LOD with their chunk. */
    const uint32_t st_tris = statics_emit(m, cx, cz, lod, vb, ib, v0, ymin, ymax);
    if (lod == 0) st->static_tris_lod0 += st_tris; else st->static_tris_lod1 += st_tris;
    t += st_tris;
    *tris = t;
    return vb->size / MAP_VERTEX_STRIDE - v0;
}

void terrain_mesh_build(const Map *m, TerrainMesh *t, MapStats *s)
{
    memset(t->chunks, 0, sizeof t->chunks);
    s->terrain_vertices = 0;
    s->terrain_tris_lod0 = s->terrain_tris_lod1 = 0;
    s->chunk_tris_lod0_max = s->chunk_tris_lod1_max = 0;
    s->water_tris = s->road_tris = 0;
    s->static_tris_lod0 = s->static_tris_lod1 = 0;
    s->house_tris_lod0 = s->house_tris_lod1 = 0;
    for (int cz = 0; cz < (int)MAP_CHUNK_COUNT; ++cz)
        for (int cx = 0; cx < (int)MAP_CHUNK_COUNT; ++cx) {
            uint8_t *e = &t->chunks[(cz * MAP_CHUNK_COUNT + cx) * MAP_CHUNK_ENTRY_SIZE];
            double ymin = 1e9, ymax = -1e9;
            uint32_t tris0 = 0, tris1 = 0;
            for (int lod = 0; lod < 2; ++lod) {
                const uint32_t vb_off = t->vb.size, ib_off = t->ib.size;
                const uint32_t n = build_lod(m, cx, cz, lod ? MAP_LOD1_QUADS : MAP_LOD0_QUADS, lod, &t->vb, &t->ib,
                                             &ymin, &ymax, lod ? &tris1 : &tris0, s);
                if (n > 65535u) { fprintf(stderr, "chunk %d,%d LOD%d: %u vertices > 65535\n", cx, cz, lod, n); exit(8); }
                le_wr32(e + (lod ? MC_LOD1_VB : MC_LOD0_VB), vb_off);
                le_wr32(e + (lod ? MC_LOD1_VCOUNT : MC_LOD0_VCOUNT), n);
                le_wr32(e + (lod ? MC_LOD1_IB : MC_LOD0_IB), ib_off);
                le_wr32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT), (t->ib.size - ib_off) / 2u);
                s->terrain_vertices += n;
            }
            le_wr32(e + MC_MIN_Y, (uint32_t)(int32_t)q16(ymin * MAP_POS_UNITS));
            le_wr32(e + MC_MAX_Y, (uint32_t)(int32_t)q16(ymax * MAP_POS_UNITS));
            /* Exact xz extent over both LODs (vertices are chunk-local). */
            int32_t xmin = 32767, xmax = -32768, zmin = 32767, zmax = -32768;
            const uint32_t v_first = le_rd32(e + MC_LOD0_VB), v_end = t->vb.size;
            for (uint32_t o = v_first; o < v_end; o += MAP_VERTEX_STRIDE) {
                const int32_t vx = (int16_t)le_rd16(t->vb.p + o), vz = (int16_t)le_rd16(t->vb.p + o + 4);
                if (vx < xmin) xmin = vx;
                if (vx > xmax) xmax = vx;
                if (vz < zmin) zmin = vz;
                if (vz > zmax) zmax = vz;
            }
            le_wr32(e + MC_MIN_X, (uint32_t)xmin); le_wr32(e + MC_MAX_X, (uint32_t)xmax);
            le_wr32(e + MC_MIN_Z, (uint32_t)zmin); le_wr32(e + MC_MAX_Z, (uint32_t)zmax);
            s->terrain_tris_lod0 += tris0;
            s->terrain_tris_lod1 += tris1;
            if (tris0 > s->chunk_tris_lod0_max) s->chunk_tris_lod0_max = tris0;
            if (tris1 > s->chunk_tris_lod1_max) s->chunk_tris_lod1_max = tris1;
        }
}

/* ---- Sea apron beyond the map edge (one draw) -------------------------------- */

#define APRON_GROUP 8                         /* heightmap steps per edge segment (15.6 m) */

/* p: (x0,z0) (x1,z0) (x0,z1) (x1,z1) with x0 < x1, z0 < z1 (CCW from above). */
static void apron_quad(Bytes *vb, Bytes *ib, uint32_t *nv, const double p[4][2], const double rgb[4][3])
{
    for (int q = 0; q < 4; ++q) {
        uint8_t *v = bytes_grow(vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q16(p[q][0] * MAP_APRON_UNITS));
        le_wr16(v + 2, (uint16_t)q16(MAP_SEA_LEVEL_M * MAP_APRON_UNITS));
        le_wr16(v + 4, (uint16_t)q16(p[q][1] * MAP_APRON_UNITS));
        le_wr16(v + 6, 0);
        v[8] = c8(rgb[q][0]); v[9] = c8(rgb[q][1]); v[10] = c8(rgb[q][2]); v[11] = 0;
    }
    put_tri(ib, *nv, *nv + 2, *nv + 1);
    put_tri(ib, *nv + 1, *nv + 2, *nv + 3);
    *nv += 4;
}

/* Sorts 4 corner points of an axis-aligned rectangle into apron_quad order. */
static void apron_rect(Bytes *vb, Bytes *ib, uint32_t *nv, const double p[4][2], const double c[4][3])
{
    double xmin = p[0][0], zmin = p[0][1], qp[4][2], qc[4][3];
    for (int u = 1; u < 4; ++u) { if (p[u][0] < xmin) xmin = p[u][0]; if (p[u][1] < zmin) zmin = p[u][1]; }
    for (int q = 0; q < 4; ++q) {
        const int slot = (p[q][0] > xmin ? 1 : 0) + (p[q][1] > zmin ? 2 : 0);
        qp[slot][0] = p[q][0]; qp[slot][1] = p[q][1];
        memcpy(qc[slot], c[q], sizeof qc[slot]);
    }
    apron_quad(vb, ib, nv, qp, qc);
}

void apron_mesh_build(const Map *m, Bytes *out, uint32_t *vcount)
{
    static const double ring[4] = { 0.0, 40.0, 120.0, 400.0 };
    Bytes vb = { 0 }, ib = { 0 };
    uint32_t nv = 0;
    double deep[3];
    water_rgb(6.0, deep);
    enum { GROUPS = (HM_N - 1) / APRON_GROUP };
    for (int edge = 0; edge < 4; ++edge) {
        int wet[GROUPS];
        int deep_pt[GROUPS + 1];                 /* border point at full depth (saturated colour) */
        for (int g = 0; g <= GROUPS; ++g) {
            const int a = g * APRON_GROUP;
            const int xi = (edge == 0 || edge == 2) ? a : (edge == 1 ? HM_N - 1 : 0);
            const int zi = (edge == 1 || edge == 3) ? a : (edge == 2 ? HM_N - 1 : 0);
            deep_pt[g] = MAP_SEA_LEVEL_M - hq_m(m, xi, zi) >= 5.5;
        }
        for (int g = 0; g < GROUPS; ++g) {
            wet[g] = 1;
            for (int k = 0; k <= APRON_GROUP && wet[g]; ++k) {
                const int a = g * APRON_GROUP + k;
                const int xi = (edge == 0 || edge == 2) ? a : (edge == 1 ? HM_N - 1 : 0);
                const int zi = (edge == 1 || edge == 3) ? a : (edge == 2 ? HM_N - 1 : 0);
                if (!hm_in_water(m, xi, zi)) wet[g] = 0;
            }
        }
        for (int g = 0; g < GROUPS; ) {
            if (!wet[g]) { ++g; continue; }
            /* Merge a run of wet groups while every border point stays at full depth
             * (identical colours: nothing is lost by dropping the inner vertices). */
            int g1 = g + 1;
            if (deep_pt[g] && deep_pt[g1])
                while (g1 < GROUPS && wet[g1] && deep_pt[g1 + 1]) ++g1;
            const double s0 = g * APRON_GROUP * HM_STEP_M, s1 = g1 * APRON_GROUP * HM_STEP_M;
            g = g1;
            for (int r = 0; r < 3; ++r) {
                double p[4][2], c[4][3];
                for (int q = 0; q < 4; ++q) {
                    const double along = (q & 1) ? s1 : s0, out_d = ring[r + ((q >> 1) & 1)];
                    double x, z;
                    switch (edge) {
                    case 0:  x = along; z = -out_d; break;
                    case 1:  x = 1000.0 + out_d; z = along; break;
                    case 2:  x = along; z = 1000.0 + out_d; break;
                    default: x = -out_d; z = along; break;
                    }
                    if (out_d == 0.0) water_colour(m, x, z, c[q]);
                    else memcpy(c[q], deep, sizeof deep);
                    p[q][0] = x; p[q][1] = z;
                }
                apron_rect(&vb, &ib, &nv, p, c);
            }
        }
    }
    /* Corners where the sea reaches both edges. */
    static const int corner[4][2] = { {0, 0}, {HM_N - 1, 0}, {0, HM_N - 1}, {HM_N - 1, HM_N - 1} };
    for (int k = 0; k < 4; ++k) {
        if (!hm_in_water(m, corner[k][0], corner[k][1])) continue;
        const double cxm = corner[k][0] ? 1000.0 : 0.0, czm = corner[k][1] ? 1000.0 : 0.0;
        const double ex = corner[k][0] ? 1400.0 : -400.0, ez = corner[k][1] ? 1400.0 : -400.0;
        double p[4][2], c[4][3];
        p[0][0] = cxm; p[0][1] = czm; p[1][0] = ex; p[1][1] = czm; p[2][0] = cxm; p[2][1] = ez; p[3][0] = ex; p[3][1] = ez;
        water_colour(m, cxm, czm, c[0]);
        for (int q = 1; q < 4; ++q) memcpy(c[q], deep, sizeof deep);
        apron_rect(&vb, &ib, &nv, p, c);
    }
    le_wr32(bytes_grow(out, 4), nv);
    le_wr32(bytes_grow(out, 4), ib.size / 2u);
    if (nv) { bytes_put(out, vb.p, vb.size); bytes_put(out, ib.p, ib.size); }
    free(vb.p);
    free(ib.p);
    *vcount = nv;
}
