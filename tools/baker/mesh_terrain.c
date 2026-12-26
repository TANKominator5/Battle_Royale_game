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

/* Keep the same edge height when neighbouring chunks switch detail at
 * different times. Use the higher of the collision and near mesh surfaces:
 * the coarser terrain triangles can otherwise cut through an approach. */
static double pavement_y(const Map *m, double x, double z)
{
    const int step = CHUNK_SAMPLES / MAP_LOD0_QUADS;
    const double u = x / (step * HM_STEP_M), v = z / (step * HM_STEP_M);
    const int i = (int)u * step, j = (int)v * step;
    const double a = u - (int)u, b = v - (int)v;
    const double h10 = hq_m(m,i+step,j), h01 = hq_m(m,i,j+step);
    const double h = a+b <= 1 ? hq_m(m,i,j)*(1-a-b)+a*h10+b*h01 :
                      hq_m(m,i+step,j+step)*(a+b-1)+(1-b)*h10+(1-a)*h01;
    const double ground = hm_bilinear(m,x,z);
    return (ground > h ? ground : h) + 0.22;
}

/* A junction replaces the last two segments on every approach. Its rim
 * uses the exact ribbon cross sections, joined by rounded inside corners.
 * One indexed fan fills the intersection, with no overlapping road layers. */
typedef struct RoadArm {
    double angle, x[2], z[2];
    int asphalt;
} RoadArm;

static int near_join(const Road *r, int k, int radius)
{
    for (int j = k-radius; j <= k+radius; ++j)
        if (j >= 0 && j < r->n && r->junction[j]) return 1;
    return 0;
}

static void paving_vertex(const Map *m, Bytes *vb, double ox, double oz, double x, double z,
                          int asphalt, double *ymax)
{
    double rgb[3];
    const double y = pavement_y(m,x,z);
    if (y > *ymax) *ymax = y;
    road_colour(m,x,z,asphalt,rgb);
    put_vertex(vb,x-ox,y,z-oz,rgb,80);
    /* Sample the middle of the road patch, away from painted edges. */
    const int u = 32 + (int)((x-ox-31)*0.4), v = 96 + (int)((z-oz-31)*0.6);
    le_wr16(vb->p+vb->size-MAP_VERTEX_STRIDE+6,(uint16_t)MAP_SURFACE_UV(u,v));
}

static uint32_t road_node(const Map *m, int ri, int k, Bytes *vb, Bytes *ib, uint32_t v0,
                          double ox, double oz, double *ymax)
{
    const Road *r = &m->roads[ri];
    const double x = r->x[k], z = r->z[k];
    const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
    if (!r->junction[k]) {
        if (r->gate_end && k == r->n-1) return 0;
        /* Actual destinations get a semicircular end instead of a cut edge. */
        double px,pz;
        road_perp(r,k,&px,&pz);
        const double out = k ? 1 : -1;
        for (int j = 0; j <= 6; ++j) {
            const double t = j*3.14159265358979/6, u = ROAD_HALF_M*cos(t), v = out*ROAD_HALF_M*sin(t);
            paving_vertex(m,vb,ox,oz,x+px*u+pz*v,z+pz*u-px*v,r->asphalt,ymax);
            if (j > 1) put_tri(ib,base,base+j-(k ? 1 : 0),base+j-(k ? 0 : 1));
        }
        return 5;
    }
    RoadArm arms[2*MAX_ROADS];
    int count = 0, asphalt = 0;
    for (int i = 0; i < m->nroads; ++i) {
        const Road *a = &m->roads[i];
        for (int p = 0; p < a->n; ++p) {
            if (!a->junction[p] || a->x[p] != x || a->z[p] != z) continue;
            if (i < ri) return 0; /* earliest road owns this fan */
            asphalt |= a->asphalt;
            for (int d = -1; d <= 1; d += 2) {
                const int q = p+2*d;
                if (p+d < 0 || p+d >= a->n) continue;
                if (q < 0 || q >= a->n || count >= 2*MAX_ROADS || a->bridge[q] ||
                    a->junction[p+d] || a->junction[q] || (q+d >= 0 && q+d < a->n && a->junction[q+d])) {
                    fprintf(stderr,"Road %d sample %d: insufficient junction clearance\n",i,p);
                    exit(8);
                }
                double px,pz;
                road_perp(a,q,&px,&pz);
                const double angle = atan2(a->z[q]-z,a->x[q]-x);
                int idx = count++;
                while (idx && arms[idx-1].angle > angle) { arms[idx] = arms[idx-1]; --idx; }
                RoadArm *arm = &arms[idx];
                arm->angle = angle; arm->asphalt = a->asphalt;
                for (int s = 0; s < 2; ++s) {
                    double side = (s ? d : -d)*ROAD_HALF_M;
                    arm->x[s] = a->x[q]+side*px;
                    arm->z[s] = a->z[q]+side*pz;
                }
            }
        }
    }
    paving_vertex(m,vb,ox,oz,x,z,asphalt,ymax);
    for (int i = 0; i < count; ++i) {
        const RoadArm *a = &arms[i], *b = &arms[(i+1)%count];
        for (int s = 0; s < 2; ++s)
            paving_vertex(m,vb,ox,oz,a->x[s],a->z[s],a->asphalt,ymax);
        const double gap = b->angle - a->angle + (i+1 == count ? 6.28318530717958 : 0);
        if (gap < 0.85 || gap > 3.7) {
            fprintf(stderr,"Road %d sample %d: unsafe junction angle %.1f degrees\n",ri,k,gap*57.29578);
            exit(8);
        }
        const double mid = a->angle+gap*0.5;
        const double radius = ROAD_HALF_M / sin(0.5*gap);
        const double cx = x+radius*cos(mid), cz = z+radius*sin(mid);
        for (int j = 1; j <= 2; ++j) {
            const double u = j/3.0, v = 1-u;
            paving_vertex(m,vb,ox,oz,v*v*a->x[1]+2*u*v*cx+u*u*b->x[0],
                          v*v*a->z[1]+2*u*v*cz+u*u*b->z[0],asphalt,ymax);
        }
    }
    const uint32_t n = (uint32_t)count*4;
    for (uint32_t i = 0; i < n; ++i) put_tri(ib,base,base+1+(i+1)%n,base+1+i);
    return n;
}

/* Where a coarse terrain edge would bridge over a road cutting, retain
 * its near midpoint. Both incident triangles make the same decision,
 * including across chunk borders. The road can then use one height at
 * both LODs without a seam or a floating far ribbon. */
static uint8_t split_edge[HM_N * HM_N];

static void mark_cuttings(const Map *m)
{
    const int step = CHUNK_SAMPLES / MAP_LOD1_QUADS;
    memset(split_edge,0,sizeof split_edge);
    for (int z=0;z<HM_N-1;z+=step)
        for (int x=0;x<HM_N-1;x+=step) {
            const int p = z*HM_N+x, q = p+step, r = p+step*HM_N, s = r+step;
            const int corners[2][3] = {{p,r,q},{q,r,s}};
            for (int t=0;t<2;++t) {
                const int *v = corners[t];
                int near = 0;
                double worst = 0;
                for (int i=0;i<3;++i) {
                    const int a=v[i], b=v[(i+1)%3], mid=(a+b)/2;
                    if (m->roadmask[a] || m->roadmask[mid]) near = 1;
                    const double excess = (0.5*(m->hq[a]+m->hq[b])-m->hq[mid])/MAP_HEIGHT_UNITS;
                    if (excess > 0.10 && (m->roadmask[a] || m->roadmask[b] || m->roadmask[mid]))
                        split_edge[mid] = 1;
                    if (excess > worst) worst = excess;
                }
                if (near && worst > 0.32)
                    for (int i=0;i<3;++i) split_edge[(v[i]+v[(i+1)%3])/2] = 1;
            }
        }
}

static uint32_t road_ground(const Map *m, Bytes *vb, Bytes *ib, uint32_t v0,
                            int cx, int cz, uint32_t a, uint32_t b, uint32_t c, double *ymin, double *ymax)
{
    const int step = CHUNK_SAMPLES/MAP_LOD1_QUADS, row = MAP_LOD1_QUADS+1;
    const uint32_t v[3] = {a,b,c};
    uint32_t mid[3] = {0};
    int cuts = 0;
    for (int i = 0; i < 3; ++i) {
        const int p = (int)v[i], q = (int)v[(i+1)%3];
        const int x0 = cx*CHUNK_SAMPLES+(p%row)*step, z0 = cz*CHUNK_SAMPLES+(p/row)*step;
        const int x1 = cx*CHUNK_SAMPLES+(q%row)*step, z1 = cz*CHUNK_SAMPLES+(q/row)*step;
        const int x = (x0+x1)/2, z = (z0+z1)/2;
        if (!split_edge[z*HM_N+x]) continue;
        const double h = hq_m(m,x,z);
        if (h < *ymin) *ymin = h;
        if (h > *ymax) *ymax = h;
        mid[i] = vb->size / MAP_VERTEX_STRIDE - v0;
        double rgb[3];
        sample_colour(m,x,z,rgb);
        put_vertex(vb,(x-cx*CHUNK_SAMPLES)*HM_STEP_M,h,(z-cz*CHUNK_SAMPLES)*HM_STEP_M,rgb,sample_detail(m,x,z));
        ++cuts;
    }
    if (!cuts) put_tri(ib,a,b,c);
    else if (cuts == 3) {
        for (int i=0;i<3;++i) put_tri(ib,v[i],mid[i],mid[(i+2)%3]);
        put_tri(ib,mid[0],mid[1],mid[2]);
    } else {
        int i = 0;
        while (!mid[i] || mid[(i+2)%3]) ++i;
        const int j=(i+1)%3, k=(i+2)%3;
        put_tri(ib,v[i],mid[i],v[k]);
        if (cuts == 1) put_tri(ib,mid[i],v[j],v[k]);
        else {
            put_tri(ib,mid[i],v[j],mid[j]);
            put_tri(ib,mid[i],mid[j],v[k]);
        }
    }
    return (uint32_t)cuts+1;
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
            if (lod && m->design) {
                t += road_ground(m,vb,ib,v0,cx,cz,a,c,b,ymin,ymax);
                t += road_ground(m,vb,ib,v0,cx,cz,b,c,d,ymin,ymax);
                continue;
            }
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
            /* A split border already matches both neighbouring LODs. A
             * straight skirt here would stick up across a road cutting. */
            const int along = (e == 0 || e == 3) ? 1 : HM_N;
            if (k > 0 && !(lod && m->design && split_edge[zi*HM_N+xi-along*(step/2)])) {
                put_tri(ib, prev_top, top, prev_bot); put_tri(ib, top, bot, prev_bot); t += 2;
            }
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
        if (m->design) for (int k = 0; k < rd->n; ++k) {
            if (k && k+1 < rd->n && !rd->junction[k]) continue;
            if ((int)(rd->x[k]/MAP_CHUNK_M) != cx || (int)(rd->z[k]/MAP_CHUNK_M) != cz) continue;
            const uint32_t added = road_node(m,r,k,vb,ib,v0,ox,oz,ymax);
            t += added;
            if (!lod) st->road_tris += added;
        }
        for (int k = 0; k + 1 < rd->n; ++k) {
            if (m->design && (near_join(rd,k,1) || near_join(rd,k+1,1))) continue;
            const double mx = 0.5 * (rd->x[k] + rd->x[k + 1]), mz = 0.5 * (rd->z[k] + rd->z[k + 1]);
            if ((int)(mx / MAP_CHUNK_M) != cx || (int)(mz / MAP_CHUNK_M) != cz) continue;
            const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
            for (int q = 0; q < 4; ++q) {
                const int pk = k + (q >> 1);
                double px, pz;
                road_perp(rd, pk, &px, &pz);
                const double side = (q & 1) ? -ROAD_HALF_M : ROAD_HALF_M;
                const double wx = rd->x[pk] + px * side, wz = rd->z[pk] + pz * side;
                double y = (rd->bridge[pk] ? rd->y[pk] : hm_bilinear(m, wx, wz)) + lift_r;
                int strength = rd->asphalt ? 205 : 165;
                if (m->design) {
                    y = rd->bridge[pk] ? rd->y[pk]+0.20 : pavement_y(m,wx,wz);
                    if (near_join(rd,pk,2) || pk == 0 || pk+1 == rd->n) strength = 0;
                }
                road_colour(m, wx, wz, rd->asphalt, rgb);
                put_vertex(vb, wx - ox, y, wz - oz, rgb, (uint8_t)strength);
                /* Coordinates follow the ribbon through bends and chunk seams. */
                le_wr16(vb->p + vb->size - MAP_VERTEX_STRIDE + 6,
                        (uint16_t)MAP_SURFACE_UV((q & 1) ? 62 : 2, (pk & 1) ? 126 : 66));
                if (y > *ymax) *ymax = y;
            }
            put_tri(ib, base, base + 2, base + 1);
            put_tri(ib, base + 1, base + 2, base + 3);
            t += 2;
            if (lod == 0) st->road_tris += 2;
        }
    }
    /* Props (design maps). */
    if (m->ndecos) {
        const uint32_t dt = decos_emit(m, cx, cz, lod, vb, ib, v0, ox, oz, ymin, ymax);
        if (getenv("BAKER_DEBUG") && dt > 300) fprintf(stderr, "decos chunk %d,%d lod %d tris %u\n", cx, cz, lod, dt);
        if (lod == 0) st->house_tris_lod0 += dt; else st->house_tris_lod1 += dt;
        t += dt;
    }
    /* Bridges (design maps). */
    if (m->nbridges) {
        const uint32_t bt = bridges_emit(m, cx, cz, lod, vb, ib, v0, ox, oz, ymin, ymax);
        if (lod == 0) st->house_tris_lod0 += bt; else st->house_tris_lod1 += bt;
        t += bt;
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
        int parts = ((int)(hh->x / MAP_CHUNK_M) == cx && (int)(hh->z / MAP_CHUNK_M) == cz) ? 1 : 0;
        if (hh->type == HOUSE_CROWNMERE) {
            /* Keep the two playable wings in their own area meshes. */
            for (int s = -1; s <= 1; s += 2) {
                double wx, wz;
                house_to_world(hh, s*13, 0, &wx, &wz);
                if ((int)(wx / MAP_CHUNK_M) == cx && (int)(wz / MAP_CHUNK_M) == cz) parts |= s < 0 ? 2 : 4;
            }
        }
        if (!parts) continue;
        const uint32_t ht = house_emit(m, hh, lod, vb, ib, v0, ox, oz, ymin, ymax, parts);
        if (getenv("BAKER_DEBUG") && ht > 700) fprintf(stderr, "house %d type %d lod %d tris %u\n", hi, hh->type, lod, ht);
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
    if (m->design) mark_cuttings(m);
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
            if (getenv("BAKER_DEBUG") && tris0 > 2200) fprintf(stderr, "chunk %d,%d lod0 %u lod1 %u\n", cx, cz, tris0, tris1);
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

/* ---- Bridges (design maps) -------------------------------------------------- */

/* Quad p0..p3 (triangles 0-2-1 and 1-2-3), wound so its front faces along n. */
static uint32_t oquad(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const double P[4][3], const double n[3],
                      const double rgb[3], double *ymin, double *ymax)
{
    const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
    for (int q = 0; q < 4; ++q) {
        put_vertex(vb, P[q][0] - ox, P[q][1], P[q][2] - oz, rgb, 60);
        if (P[q][1] < *ymin) *ymin = P[q][1];
        if (P[q][1] > *ymax) *ymax = P[q][1];
    }
    const double e1[3] = { P[2][0] - P[0][0], P[2][1] - P[0][1], P[2][2] - P[0][2] };
    const double e2[3] = { P[1][0] - P[0][0], P[1][1] - P[0][1], P[1][2] - P[0][2] };
    const double cr[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
    if (cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2] >= 0.0) {
        put_tri(ib, base, base + 2, base + 1);
        put_tri(ib, base + 1, base + 2, base + 3);
    } else {
        put_tri(ib, base, base + 1, base + 2);
        put_tri(ib, base + 1, base + 3, base + 2);
    }
    return 2;
}

/* Apply the material to the four vertices just emitted by oquad. Each
 * rectangle is inset from its neighbours to allow bilinear filtering. */
static void prop_face(Bytes *vb, int finish, int face, int crosswise)
{
    if (!finish || finish == FINISH_FRAME) return;
    int x = 66, y = 18, w = 36, h = 28, strength = 220, turn = 0;
    double lower = 0.72, upper = 1.10;
    switch (finish) {
    case FINISH_CARGO:
        if (!face) { y = 2; w = 60; h = 12; turn = !crosswise; strength = 155; }
        break;
    case FINISH_CRATE: x = 106; w = h = 20; break;
    case FINISH_TRACK: y = 50; h = 12; strength = 250; lower = upper = 1.0; break;
    case FINISH_TANK: x = 106; y = 42; w = h = 20; break;
    case FINISH_WOOD: y = 2; w = 60; h = 12; turn = !face; strength = 160; break;
    case FINISH_CONCRETE: y = 66; w = 60; h = 20; strength = 155; break;
    case FINISH_GLASS: strength = 0; lower = 0.54; upper = 1.75; break;
    case FINISH_GRILLE: y = 2; w = 60; h = 12; strength = 255; turn = 1; break;
    case FINISH_RAIL: x = 106; y = 42; w = h = 20; strength = 185; break;
    }
    for (int i = 0; i < 4; ++i) {
        uint8_t *v = vb->p + vb->size - (4 - i) * MAP_VERTEX_STRIDE;
        const int u = x + ((i & (turn ? 2 : 1)) ? w : 0);
        const int t = y + ((i & (turn ? 1 : 2)) ? h : 0);
        le_wr16(v + 6, (uint16_t)MAP_SURFACE_UV(u, t));
        v[11] = (uint8_t)strength;
        if (face >= 2)
            for (int c = 8; c <= 10; ++c) v[c] = c8(v[c] * (i < 2 ? lower : upper));
    }
}

/* Oriented box along A->B (half width hw, y0..y1): the faces in mask
 * (1 top, 2 bottom, 4 left, 8 right, 16 ends), shaded by facing. */
static uint32_t obox(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, double ax, double az, double bx, double bz,
                     double hw, double y0, double y1, const double alb[3], const float *light, int mask, int finish, double *ymin, double *ymax)
{
    double tx = bx - ax, tz = bz - az;
    const double l = sqrt(tx * tx + tz * tz);
    if (l < 1e-6) return 0;
    tx /= l; tz /= l;
    const double px = -tz * hw, pz = tx * hw;
    /* corners: 0 A-left 1 A-right 2 B-left 3 B-right */
    const double cxs[4] = { ax + px, ax - px, bx + px, bx - px }, czs[4] = { az + pz, az - pz, bz + pz, bz - pz };
    static const int faces[5][4][2] = {          /* {corner, top?} CCW seen from outside */
        { { 0, 1 }, { 1, 1 }, { 2, 1 }, { 3, 1 } },  /* top */
        { { 0, 0 }, { 2, 0 }, { 1, 0 }, { 3, 0 } },  /* bottom */
        { { 2, 0 }, { 0, 0 }, { 2, 1 }, { 0, 1 } },  /* left side (A-left .. B-left) */
        { { 1, 0 }, { 3, 0 }, { 1, 1 }, { 3, 1 } },  /* right side */
        { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } },  /* A end */
    };
    static const double shade[5] = { 1.0, 0.45, 0.78, 0.66, 0.72 };
    uint32_t tris = 0;
    for (int f = 0; f < 5; ++f) {
        if (!(mask & (1 << f))) continue;
        double rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = alb[k] * light[k] * shade[f];
        double P[4][3];
        for (int q = 0; q < 4; ++q) {
            const int c = faces[f][q][0];
            P[q][0] = cxs[c]; P[q][1] = faces[f][q][1] ? y1 : y0; P[q][2] = czs[c];
        }
        const double nrm[5][3] = { { 0, 1, 0 }, { 0, -1, 0 }, { -tz, 0, tx }, { tz, 0, -tx }, { -tx, 0, -tz } };
        tris += oquad(vb, ib, v0, ox, oz, P, nrm[f], rgb, ymin, ymax);
        prop_face(vb, finish, f, l < 2 * hw);
        if (f == 4) {                                   /* the B end too */
            const int e[4][2] = { { 3, 0 }, { 2, 0 }, { 3, 1 }, { 2, 1 } };
            for (int q = 0; q < 4; ++q) { P[q][0] = cxs[e[q][0]]; P[q][1] = e[q][1] ? y1 : y0; P[q][2] = czs[e[q][0]]; }
            const double nb[3] = { tx, 0, tz };
            tris += oquad(vb, ib, v0, ox, oz, P, nb, rgb, ymin, ymax);
            prop_face(vb, finish, f, l < 2 * hw);
        }
    }
    return tris;
}

uint32_t bridges_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                      double *ymin, double *ymax)
{
    static const double concrete[3] = { 0x9A, 0x97, 0x8E }, wood[3] = { 0x86, 0x66, 0x44 }, rail_c[3] = { 0x6A, 0x6C, 0x6E };
    uint32_t tris = 0;
    for (int i = 0; i < m->nbridges; ++i) {
        const Bridge *b = &m->bridges[i];
        const double mx = 0.5 * (b->x0 + b->x1), mz = 0.5 * (b->z0 + b->z1);
        if ((int)(mx / MAP_CHUNK_M) != cx || (int)(mz / MAP_CHUNK_M) != cz) continue;
        int xi = (int)(mx / HM_STEP_M + 0.5), zi = (int)(mz / HM_STEP_M + 0.5);
        xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
        zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
        const float *light = m->light[zi * HM_N + xi];
        const double *deck_c = b->foot ? wood : concrete;
        const double thick = b->foot ? 0.25 : 0.6, top = b->y - (b->foot ? 0.0 : 0.02);
        double tx = b->x1 - b->x0, tz = b->z1 - b->z0;
        const double l = sqrt(tx * tx + tz * tz);
        if (l < 1e-6) continue;
        tx /= l; tz /= l;
        const double ext = b->foot ? 0.5 : 2.0;              /* a little past the banks */
        const double ax = b->x0 - tx * ext, az = b->z0 - tz * ext, bx = b->x1 + tx * ext, bz = b->z1 + tz * ext;
        const int material = b->foot ? FINISH_WOOD : FINISH_CONCRETE;
        const int spans = b->foot && !lod ? 6 : 1;
        if (spans > 1)
            tris += obox(vb, ib, v0, ox, oz, ax, az, bx, bz, b->half_w, top - thick, top, deck_c, light, 30, material, ymin, ymax);
        for (int j = 0; j < spans; ++j) {
            const double a = (double)j / spans, c = (double)(j + 1) / spans;
            tris += obox(vb, ib, v0, ox, oz, ax + a*(bx-ax), az + a*(bz-az), ax + c*(bx-ax), az + c*(bz-az),
                         b->half_w, top - thick, top, deck_c, light, spans == 1 ? 31 : 1, material, ymin, ymax);
        }
        /* Rails along both edges (LOD0: posts + bar; LOD1: one slab each side). */
        const double px = -tz, pz = tx, rh = b->foot ? 0.95 : 1.0, rt = b->foot ? 0.08 : 0.15;
        for (int side = -1; side <= 1; side += 2) {
            const double off = side * (b->half_w - rt);
            const double rax = ax + px * off, raz = az + pz * off, rbx = bx + px * off, rbz = bz + pz * off;
            if (lod == 0 && b->foot) {
                tris += obox(vb, ib, v0, ox, oz, rax, raz, rbx, rbz, rt, top + rh - 0.08, top + rh, wood, light, 1 | 4 | 8, FINISH_WOOD, ymin, ymax);
                tris += obox(vb, ib, v0, ox, oz, rax, raz, rbx, rbz, rt * 0.55, top + 0.40, top + 0.48, wood, light, 13, FINISH_WOOD, ymin, ymax);
                const int posts = (int)((l + 2.0 * ext) / 2.0) + 1;
                for (int k = 0; k <= posts; ++k) {
                    const double f = (double)k / posts, qx = rax + (rbx - rax) * f, qz = raz + (rbz - raz) * f;
                    tris += obox(vb, ib, v0, ox, oz, qx - tx * 0.05, qz - tz * 0.05, qx + tx * 0.05, qz + tz * 0.05,
                                 rt, top, top + rh, wood, light, 4 | 8 | 16, FINISH_NONE, ymin, ymax);
                }
            } else {
                tris += obox(vb, ib, v0, ox, oz, rax, raz, rbx, rbz, rt, top, top + rh, b->foot ? wood : rail_c, light,
                             1 | 4 | 8 | 16, b->foot ? FINISH_WOOD : FINISH_RAIL, ymin, ymax);
            }
        }
        /* Piers down to the bed: one per ~12 m of span. */
        const int piers = (int)(l / 12.0);
        for (int k = 1; k <= piers; ++k) {
            const double f = (double)k / (piers + 1), qx = b->x0 + (b->x1 - b->x0) * f, qz = b->z0 + (b->z1 - b->z0) * f;
            const double bed = hm_bilinear(m, qx, qz) - 0.3;
            if (bed >= top - thick) continue;
            const double pw = b->foot ? 0.12 : 0.5;
            tris += obox(vb, ib, v0, ox, oz, qx - tx * pw, qz - tz * pw, qx + tx * pw, qz + tz * pw, b->half_w * (b->foot ? 1.0 : 0.8),
                         bed, top - thick, b->foot ? wood : concrete, light, 4 | 8 | 16, material, ymin, ymax);
        }
    }
    return tris;
}

/* Vertical frustum (r0 at y0, r1 at y1; n sides) with a top cap when r1 > 0, shaded by facing like obox. */
static uint32_t ocyl(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, double cx, double cz, double r0, double r1,
                     int n, int cap, double y0, double y1, const double alb[3], const float *light, int finish, double *ymin, double *ymax)
{
    uint32_t tris = 0;
    const double slope = (r0 - r1) / (y1 - y0 > 1e-6 ? y1 - y0 : 1e-6);
    for (int i = 0; i < n; ++i) {
        const double a0 = 6.283185307179586 * i / n, a1 = 6.283185307179586 * (i + 1) / n, am = 0.5 * (a0 + a1);
        const double nx = cos(am), nz = sin(am), nl = sqrt(1.0 + slope * slope);
        const double nrm[3] = { nx / nl, slope / nl, nz / nl };
        /* facing shade: sun-ish side brighter (matches obox's 0.66..0.78 side range) */
        const double sh = 0.70 + 0.10 * (nx * 0.6 - nz * 0.8) + 0.12 * nrm[1];
        double rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = alb[k] * light[k] * sh;
        const double P[4][3] = { { cx + r0 * cos(a0), y0, cz + r0 * sin(a0) }, { cx + r0 * cos(a1), y0, cz + r0 * sin(a1) },
                                 { cx + r1 * cos(a0), y1, cz + r1 * sin(a0) }, { cx + r1 * cos(a1), y1, cz + r1 * sin(a1) } };
        tris += oquad(vb, ib, v0, ox, oz, P, nrm, rgb, ymin, ymax);
        prop_face(vb, finish, 2, 0);
    }
    if (cap && r1 > 0.05) {                             /* top cap as a fan of quads (pairs of rim points + centre) */
        double rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = alb[k] * light[k];
        const double up[3] = { 0, 1, 0 };
        for (int i = 0; i < n; i += 2) {
            const double a0 = 6.283185307179586 * i / n, a1 = 6.283185307179586 * (i + 1) / n, a2 = 6.283185307179586 * (i + 2) / n;
            const double P[4][3] = { { cx, y1, cz }, { cx + r1 * cos(a0), y1, cz + r1 * sin(a0) },
                                     { cx + r1 * cos(a2), y1, cz + r1 * sin(a2) }, { cx + r1 * cos(a1), y1, cz + r1 * sin(a1) } };
            tris += oquad(vb, ib, v0, ox, oz, P, up, rgb, ymin, ymax);
        }
    }
    return tris;
}

/* Wedge over an AABB: the top slopes from y1 at the high edge (dir 0 -z, 1 +x, 2 +z, 3 -x) down to y0 at the
 * opposite edge; a vertical face on the high edge, triangles at both ends. */
static uint32_t owedge(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const Deco *d, const float *light,
                       double *ymin, double *ymax)
{
    const int dir = d->nseg & 3;
    const double x0 = d->x0, x1 = d->x1, z0 = d->z0, z1 = d->z1, y0 = d->y0, y1 = d->y1;
    /* high edge endpoints (h0, h1) and low edge endpoints (l0, l1); outward normal of the vertical face (fx, fz) */
    double h0[2], h1[2], l0[2], l1[2], fx = 0, fz = 0;
    switch (dir) {
    case 0:  h0[0] = x0; h0[1] = z0; h1[0] = x1; h1[1] = z0; l0[0] = x0; l0[1] = z1; l1[0] = x1; l1[1] = z1; fz = -1; break;
    case 1:  h0[0] = x1; h0[1] = z0; h1[0] = x1; h1[1] = z1; l0[0] = x0; l0[1] = z0; l1[0] = x0; l1[1] = z1; fx = 1; break;
    case 2:  h0[0] = x0; h0[1] = z1; h1[0] = x1; h1[1] = z1; l0[0] = x0; l0[1] = z0; l1[0] = x1; l1[1] = z0; fz = 1; break;
    default: h0[0] = x0; h0[1] = z0; h1[0] = x0; h1[1] = z1; l0[0] = x1; l0[1] = z0; l1[0] = x1; l1[1] = z1; fx = -1; break;
    }
    const double run = (dir & 1) ? x1 - x0 : z1 - z0, rise = y1 - y0, nl = sqrt(run * run + rise * rise);
    uint32_t tris = 0;
    double rgb[3];
    /* sloped top */
    const double nt[3] = { -fx * rise / nl, run / nl, -fz * rise / nl };
    for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * (0.82 + 0.18 * nt[1]);
    const double T[4][3] = { { h0[0], y1, h0[1] }, { h1[0], y1, h1[1] }, { l0[0], y0, l0[1] }, { l1[0], y0, l1[1] } };
    tris += oquad(vb, ib, v0, ox, oz, T, nt, rgb, ymin, ymax);
    /* vertical face (the glazed side of a sawtooth bay: darker) */
    const double nf[3] = { fx, 0, fz };
    for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * 0.55;
    const double F[4][3] = { { h0[0], y0, h0[1] }, { h1[0], y0, h1[1] }, { h0[0], y1, h0[1] }, { h1[0], y1, h1[1] } };
    tris += oquad(vb, ib, v0, ox, oz, F, nf, rgb, ymin, ymax);
    /* end triangles (degenerate quads: the low corner twice) */
    for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * 0.70;
    {
        const double ex = (dir & 1) ? 0.0 : -1.0, ez = (dir & 1) ? -1.0 : 0.0;
        const double n0[3] = { ex, 0, ez }, n1[3] = { -ex, 0, -ez };
        const double A[4][3] = { { h0[0], y0, h0[1] }, { l0[0], y0, l0[1] }, { h0[0], y1, h0[1] }, { l0[0], y0, l0[1] } };
        const double B[4][3] = { { h1[0], y0, h1[1] }, { l1[0], y0, l1[1] }, { h1[0], y1, h1[1] }, { l1[0], y0, l1[1] } };
        tris += oquad(vb, ib, v0, ox, oz, A, n0, rgb, ymin, ymax);
        tris += oquad(vb, ib, v0, ox, oz, B, n1, rgb, ymin, ymax);
    }
    return tris;
}

/* Stair flight: treads, risers, both sides closed down to 0.3 m under the foot, a closed top end. */
static uint32_t ostair(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const Deco *d, const float *light,
                       double *ymin, double *ymax)
{
    int ax;
    double t0, sg, L, u0, u1;
    stair_frame(d, &ax, &t0, &sg, &L, &u0, &u1);
    const int n = d->nseg ? d->nseg : 1;
    const double rise = (d->y1 - d->y0) / n, run = L / n, base = d->y0 - 0.3;
    double fx, fz;                                       /* climb direction */
    fx = ax ? sg : 0.0; fz = ax ? 0.0 : sg;
    uint32_t tris = 0;
    double rgb[3], P[4][3];
    for (int i = 0; i < n; ++i) {
        const double ta = run * i, tb = run * (i + 1), y = d->y0 + rise * (i + 1), yr = i == 0 ? base : y - rise;
        double xa, za, xb, zb;
        for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k];
        stair_pt(ax, t0, sg, ta, u0, &xa, &za); stair_pt(ax, t0, sg, tb, u1, &xb, &zb);
        {   const double up[3] = { 0, 1, 0 };
            double q[4][3] = { { xa, y, za }, { 0, y, 0 }, { 0, y, 0 }, { xb, y, zb } };
            stair_pt(ax, t0, sg, tb, u0, &q[1][0], &q[1][2]); stair_pt(ax, t0, sg, ta, u1, &q[2][0], &q[2][2]);
            tris += oquad(vb, ib, v0, ox, oz, q, up, rgb, ymin, ymax); }
        for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * 0.72;
        {   const double nr[3] = { -fx, 0, -fz };
            stair_pt(ax, t0, sg, ta, u0, &P[0][0], &P[0][2]); stair_pt(ax, t0, sg, ta, u1, &P[1][0], &P[1][2]);
            P[2][0] = P[0][0]; P[2][2] = P[0][2]; P[3][0] = P[1][0]; P[3][2] = P[1][2];
            P[0][1] = P[1][1] = yr; P[2][1] = P[3][1] = y;
            tris += oquad(vb, ib, v0, ox, oz, P, nr, rgb, ymin, ymax); }
    }
    for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * 0.62;
    for (int sd = 0; sd < 2; ++sd) {                     /* sides: from the base up to the nose line */
        const double u = sd ? u1 : u0, ns[3] = { ax ? 0.0 : (sd ? 1.0 : -1.0), 0, ax ? (sd ? 1.0 : -1.0) : 0.0 };
        stair_pt(ax, t0, sg, 0.0, u, &P[0][0], &P[0][2]); P[0][1] = base;
        stair_pt(ax, t0, sg, L, u, &P[1][0], &P[1][2]); P[1][1] = base;
        stair_pt(ax, t0, sg, 0.0, u, &P[2][0], &P[2][2]); P[2][1] = d->y0 + rise;
        stair_pt(ax, t0, sg, L, u, &P[3][0], &P[3][2]); P[3][1] = d->y1;
        tris += oquad(vb, ib, v0, ox, oz, P, ns, rgb, ymin, ymax);
    }
    {                                                    /* top end */
        const double ne[3] = { fx, 0, fz };
        stair_pt(ax, t0, sg, L, u0, &P[0][0], &P[0][2]); stair_pt(ax, t0, sg, L, u1, &P[1][0], &P[1][2]);
        P[2][0] = P[0][0]; P[2][2] = P[0][2]; P[3][0] = P[1][0]; P[3][2] = P[1][2];
        P[0][1] = P[1][1] = base; P[2][1] = P[3][1] = d->y1;
        tris += oquad(vb, ib, v0, ox, oz, P, ne, rgb, ymin, ymax);
    }
    return tris;
}

/* Crawler track. Local X follows the belt, Y is up, Z faces the viewer
 * on the outside of either track. All of this is emitted at bake time. */
typedef struct Crawler {
    double x,y,z,tx,tz;
    Bytes *vb,*ib;
    uint32_t v0;
    const float *light;
    double *ymin,*ymax;
} Crawler;

static void crawler_face(const Crawler *t, const double p[4][3], double nx, double ny, double nz,
                         unsigned colour, double shade, int finish)
{
    double w[4][3], rgb[3];
    const double normal[3] = { nx*t->tx-nz*t->tz, ny, nx*t->tz+nz*t->tx };
    for (int i=0;i<4;++i) {
        w[i][0] = t->x+p[i][0]*t->tx-p[i][2]*t->tz;
        w[i][1] = t->y+p[i][1];
        w[i][2] = t->z+p[i][0]*t->tz+p[i][2]*t->tx;
    }
    for (int k=0;k<3;++k) rgb[k] = ((colour >> (16-8*k)) & 255)*t->light[k]*shade;
    oquad(t->vb,t->ib,t->v0,0,0,w,normal,rgb,t->ymin,t->ymax);
    prop_face(t->vb,finish,2,0);
}

/* Folded steel bucket. The profile runs from the cutting lip up the back
 * to the hinge. Leave the mouth open and close the two side cheeks. */
static void scoop(const Crawler *t, double w)
{
    /* The world pass draws both windings. Give the liner its own depth
     * instead of shading identical triangles twice. The two profiles meet
     * only via the four rim faces, including the cutting edge. */
    static const double path[2][6][2] = {
        {{-0.47,0.12},{0.18,0.15},{0.49,0.40},{0.50,0.96},{0.24,1.46},{-0.06,1.38}},
        {{-0.43,0.24},{0.14,0.26},{0.38,0.45},{0.39,0.93},{0.18,1.33},{-0.10,1.26}}
    };
    double shell[2][2][6][3];
    for (int layer=0;layer<2;++layer) {
        const double width=layer ? w-0.085 : w;
        const int sign=layer ? -1 : 1;
        for (int s=0;s<2;++s)
            for (int i=0;i<6;++i) {
                shell[layer][s][i][0]=path[layer][i][0];
                shell[layer][s][i][1]=path[layer][i][1];
                shell[layer][s][i][2]=s ? width : -width;
            }
        for (int i=0;i<5;++i) {
            double p[4][3];
            const double nx=sign*(path[layer][i+1][1]-path[layer][i][1]);
            const double ny=sign*(path[layer][i][0]-path[layer][i+1][0]);
            for (int j=0;j<4;++j) memcpy(p[j],shell[layer][j&1][i+(j>>1)],sizeof p[j]);
            crawler_face(t,p,nx,ny,0,layer ? 0x494743 : 0x656463,0.82+0.45*ny,0);
        }
        for (int s=0;s<2;++s)
            for (int i=1;i<=3;i+=2) {
                const int idx[4]={0,i,i+2,i+1};
                double p[4][3];
                for (int j=0;j<4;++j) memcpy(p[j],shell[layer][s][idx[j]],sizeof p[j]);
                crawler_face(t,p,0,0,s ? sign : -sign,layer ? 0x35332E : 0x686766,0.82,0);
            }
    }
    for (int s=0;s<2;++s) {
        double cheek[4][3], lip[4][3];
        for (int j=0;j<4;++j) {
            memcpy(cheek[j],shell[j>>1][s][(j&1)*5],sizeof cheek[j]);
            memcpy(lip[j],shell[j>>1][j&1][s*5],sizeof lip[j]);
        }
        crawler_face(t,cheek,-1,0.33,0,0xB0A99C,0.94,0);
        crawler_face(t,lip,-1,0.33,0,s ? 0x898274 : 0xB8B2A1,0.93,0);
    }
}

/* Dished end wheels and the smaller lower rollers. Each ring steps out
 * from the dark web, with a lighter upper bevel and a recessed centre. */
static void crawler_roller(const Crawler *t, double x, double y, double z, double r, int big)
{
    const int n = big ? 10 : 8;
    double circle[10][2], face[10][3];
    for (int j=0;j<n;++j) {
        const double a = (j+0.5)*6.283185307179586/n;
        circle[j][0] = cos(a);
        circle[j][1] = sin(a);
    }
    const double radii[] = {1.0,0.84,0.54,0.33};
    const double depth[] = {0,0.085,0.055,0.105};
    const unsigned paint[] = {0x585652,0xBE994F,0x594321};
    const int rings = big ? 3 : 2;
    for (int k=0;k<rings;++k)
        for (int j=0;j<n;++j) {
            double p[4][3];
            for (int q=0;q<4;++q) {
                const int a = (j+(q&1))%n, b = k+(q>>1);
                const double radius = r*radii[b];
                p[q][0] = x+radius*circle[a][0];
                p[q][1] = y+radius*circle[a][1];
                p[q][2] = z+depth[b];
            }
            const double light = 0.86+0.22*(circle[j][1]+circle[(j+1)%n][1]);
            crawler_face(t,p,0,0,1,!big && k==1 ? 0xAC9B7C : paint[k],light,0);
            if (k+1==rings) memcpy(face[j],p[2],sizeof face[j]);
        }
    for (int i=1;i<n-1;i+=2) {
        double p[4][3];
        const int idx[] = {0,i,i+2,i+1};
        for (int j=0;j<4;++j) memcpy(p[j],face[idx[j]],sizeof p[j]);
        crawler_face(t,p,0,0,1,big ? 0xD0AD67 : 0x443F39,0.91,0);
    }
}

static uint32_t crawler(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const Deco *d,
                        const float *light, int lod, double *ymin, double *ymax)
{
    const double dx=d->x1-d->x0, dz=d->z1-d->z0, len=sqrt(dx*dx+dz*dz);
    const Crawler t = { (d->x0+d->x1)*0.5-ox,d->y0,(d->z0+d->z1)*0.5-oz,
                        dx/len,dz/len,vb,ib,v0,light,ymin,ymax };
    const uint32_t start = ib->size;
    const int run=lod ? 1 : 14, arc=lod ? 4 : 6;
    const double half=len*0.5, r=d->r1, w=d->r0, inside=lod ? r : r-0.095;
    if (d->finish == FINISH_BUCKET) {
        scoop(&t,w);
        return (ib->size-start)/6;
    }
    if (d->finish == FINISH_PIN) {
        /* Turn the local frame so its outward axis follows the hinge. */
        for (int s=-1;s<=1;s+=2) {
            Crawler pin=t;
            pin.tx=s*t.tz; pin.tz=-s*t.tx;
            crawler_roller(&pin,0,0,half-0.095,w,0);
        }
        return (ib->size-start)/6;
    }
    /* Two straight runs and two semicircles. A shoe spans the entire width;
     * its side edge bevels into the recessed roller housing. */
    for (int side=-1;side<=1;side+=2) {
        for (int i=0;i<run+arc;++i) {
            double a[4][3], b[4][3], nx=0, ny=0;
            for (int j=0;j<2;++j) {
                const double angle = (i<run ? 0 : (i+j-run)*3.14159265358979/arc);
                const double cx = side*half*(i<run ? 2.0*(i+j)/run-1 : 1);
                const double u=side*sin(angle), v=side*cos(angle);
                nx+=0.5*u; ny+=0.5*v;
                for (int k=0;k<2;++k) {
                    const int q=j*2+k;
                    a[q][0]=cx+r*u; a[q][1]=r*v; a[q][2]=k ? w : -w;
                    b[q][0]=cx+(k ? r : inside)*u; b[q][1]=(k ? r : inside)*v;
                    b[q][2]=k ? w : w-0.105;
                }
            }
            if (i>=run || side>0) /* underside lies on the pit floor */
                crawler_face(&t,a,nx,ny,0,0x827D73,0.85+0.22*ny,lod ? 0 : FINISH_TRACK);
            if (!lod) {
                crawler_face(&t,b,0,0,1,0x989286,0.85+0.14*ny,FINISH_TRACK);
                /* Raised transverse grousers catch light even when the
                 * individual shoe texture has shrunk to a few pixels. */
                if (ny > -0.95) {
                    double cleat[4][3];
                    for (int j=0;j<2;++j) {
                        for (int q=0;q<4;++q) {
                            const int k=q&1, peak=(q>>1)!=j;
                            const double u=peak ? 0.326 : (j ? 0.49 : 0.18);
                            cleat[q][0]=a[k][0]*(1-u)+a[k+2][0]*u+(peak ? nx*0.038 : 0);
                            cleat[q][1]=a[k][1]*(1-u)+a[k+2][1]*u+(peak ? ny*0.038 : 0);
                            cleat[q][2]=k ? w : -w;
                        }
                        crawler_face(&t,cleat,nx,ny,0,j ? 0x444446 : 0xBBB6AA,0.84+0.14*ny,0);
                    }
                }
            }
        }
        /* Fill each side with strips, extending to the full outline on the inner face. */
        const double radius = side<0 ? r : inside;
        const double z = side<0 ? -w : (lod ? w : w-0.105);
        for (int i=0;i<arc;++i) {
            double p[4][3];
            for (int q=0;q<4;++q) {
                const double angle=(i+(q>>1))*3.14159265358979/arc;
                p[q][0]=(q&1 ? 1 : -1)*(half+radius*sin(angle));
                p[q][1]=radius*cos(angle); p[q][2]=z;
            }
            crawler_face(&t,p,0,0,side,0x282828,1.0,0);
        }
    }
    if (!lod) {
        const double web=w-0.105;
        for (int i=-1;i<=1;i+=2) crawler_roller(&t,i*half,0,web,0.329,1);
        for (int i=0;i<6;++i) crawler_roller(&t,(i-2.5)*0.427,-0.145,web,0.207,0);
        const double rail[4][3] = {{-1.29,0.096,web+0.035},{1.29,0.096,web+0.035},
                                   {-1.29,0.225,web+0.035},{1.29,0.225,web+0.035}};
        crawler_face(&t,rail,0,0,1,0x8A7649,1,FINISH_RAIL);
    }
    return (ib->size-start)/6;
}

/* Closed octagonal tyres with steel rims and dark axle caps. */
static uint32_t wheel(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const Deco *d,
                      const float *light, double *ymin, double *ymax)
{
    const double dx = d->x1 - d->x0, dz = d->z1 - d->z0, len = sqrt(dx*dx + dz*dz);
    const double axis[3] = { dx/len, 0, dz/len };
    double rim[8][3], hub[8][3], cap[8][3], tyre[3], metal[3];
    for (int c = 0; c < 3; ++c) {
        tyre[c] = d->rgb[c] * light[c] * 0.76;
        metal[c] = 156 * light[c];
    }
    for (int i = 0; i < 8; ++i) {
        const double a = (i + 0.5) * 0.7853981633974483;
        const double radial[3] = { axis[2]*cos(a), sin(a), -axis[0]*cos(a) };
        const double centre[3] = { d->x1, d->y1, d->z1 };
        for (int c = 0; c < 3; ++c) {
            rim[i][c] = centre[c] + radial[c]*d->r0;
            hub[i][c] = centre[c] + radial[c]*d->r1 - axis[c]*0.04;
            cap[i][c] = centre[c] + radial[c]*d->r1*0.44 + axis[c]*0.015;
        }
    }
    uint32_t tris = 0;
    for (int i = 0; i < 8; ++i) {
        const int j = (i + 1) % 8;
        double p[4][3], normal[3];
        const double centre[3] = { d->x1, d->y1, d->z1 };
        for (int c = 0; c < 3; ++c) {
            p[0][c] = rim[i][c]; p[1][c] = rim[j][c];
            p[2][c] = rim[i][c] - len*axis[c]; p[3][c] = rim[j][c] - len*axis[c];
            normal[c] = rim[i][c] + rim[j][c] - 2*centre[c];
        }
        double tread[3], steel[3];
        for (int c = 0; c < 3; ++c) {
            tread[c] = tyre[c]*(0.84 + 0.37*normal[1]);
            steel[c] = metal[c]*(0.92 + 0.28*normal[1]);
        }
        tris += oquad(vb, ib, v0, ox, oz, p, normal, tread, ymin, ymax);
        memcpy(p[2], hub[i], sizeof p[2]); memcpy(p[3], hub[j], sizeof p[3]);
        tris += oquad(vb, ib, v0, ox, oz, p, axis, tyre, ymin, ymax);
        memcpy(p[0], cap[i], sizeof p[0]); memcpy(p[1], cap[j], sizeof p[1]);
        tris += oquad(vb, ib, v0, ox, oz, p, axis, steel, ymin, ymax);
    }
    for (int i = 1; i <= 5; i += 2) {
        double p[4][3];
        const int idx[4] = {0,i,i+2,i+1};
        const double back[3] = {-axis[0],0,-axis[2]};
        for (int j = 0; j < 4; ++j) memcpy(p[j],cap[idx[j]],sizeof p[j]);
        tris += oquad(vb, ib, v0, ox, oz, p, axis, tyre, ymin, ymax);
        for (int j = 0; j < 4; ++j)
            for (int c = 0; c < 3; ++c) p[j][c] = rim[idx[j]][c]-len*axis[c];
        tris += oquad(vb, ib, v0, ox, oz, p, back, tyre, ymin, ymax);
    }
    return tris;
}

/* Beam: a box along a 3D segment (tilted excavator booms, rams). */
static uint32_t obeam(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const Deco *d, const float *light,
                      double *ymin, double *ymax)
{
    double ax[3] = { d->x1 - d->x0, d->y1 - d->y0, d->z1 - d->z0 };
    const double l = sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    if (l < 1e-6) return 0;
    for (int k = 0; k < 3; ++k) ax[k] /= l;
    double sd[3] = { -ax[2], 0.0, ax[0] };                       /* sideways: horizontal, across the beam */
    double sl = sqrt(sd[0] * sd[0] + sd[2] * sd[2]);
    if (sl < 1e-6) { sd[0] = 1.0; sd[2] = 0.0; sl = 1.0; }
    sd[0] /= sl; sd[2] /= sl;
    const double up[3] = { sd[1] * ax[2] - sd[2] * ax[1], sd[2] * ax[0] - sd[0] * ax[2], sd[0] * ax[1] - sd[1] * ax[0] };
    const double a[3] = { d->x0, d->y0, d->z0 }, w = d->r0, h = d->r1;
    double c[8][3];
    for (int k = 0; k < 8; ++k) {
        const double t = (k & 1) ? l : 0.0, s = (k & 2) ? w : -w, u = (k & 4) ? h : -h;
        for (int i = 0; i < 3; ++i) c[k][i] = a[i] + ax[i] * t + sd[i] * s + up[i] * u;
    }
    static const int f[6][4] = { { 4, 5, 6, 7 }, { 0, 2, 1, 3 }, { 2, 3, 6, 7 }, { 0, 4, 1, 5 }, { 0, 2, 4, 6 }, { 1, 5, 3, 7 } };
    const double nrm[6][3] = { { up[0], up[1], up[2] }, { -up[0], -up[1], -up[2] }, { sd[0], sd[1], sd[2] },
                               { -sd[0], -sd[1], -sd[2] }, { -ax[0], -ax[1], -ax[2] }, { ax[0], ax[1], ax[2] } };
    uint32_t tris = 0;
    for (int fi = 0; fi < 6; ++fi) {
        const double sh = 0.62 + 0.24 * nrm[fi][1] + 0.10 * (nrm[fi][0] * 0.6 - nrm[fi][2] * 0.8);
        double rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = d->rgb[k] * light[k] * sh;
        double P[4][3];
        for (int q = 0; q < 4; ++q) for (int i = 0; i < 3; ++i) P[q][i] = c[f[fi][q]][i];
        tris += oquad(vb, ib, v0, ox, oz, P, nrm[fi], rgb, ymin, ymax);
    }
    return tris;
}

/* Deco chunk key: its centre. */
static void deco_centre(const Deco *d, double *mx, double *mz)
{
    if (d->shape == DECO_CYL) { *mx = d->x0; *mz = d->z0; }
    else { *mx = 0.5 * (d->x0 + d->x1); *mz = 0.5 * (d->z0 + d->z1); }
}

uint32_t decos_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                    double *ymin, double *ymax)
{
    uint32_t tris = 0;
    for (int i = 0; i < m->ndecos; ++i) {
        const Deco *d = &m->decos[i];
        double mx, mz;
        deco_centre(d, &mx, &mz);
        if ((int)(mx / MAP_CHUNK_M) != cx || (int)(mz / MAP_CHUNK_M) != cz) continue;
        if (d->collision_only || (lod == 1 && d->small)) continue;
        int xi = (int)(mx / HM_STEP_M + 0.5), zi = (int)(mz / HM_STEP_M + 0.5);
        xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
        zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
        const float *lt = m->light[zi * HM_N + xi];
        const int faces = d->finish == FINISH_FRAME ? 31 : (1 | 4 | 8 | 16);
        switch (d->shape) {
        case DECO_CYL: {
            int n = (d->nseg & 0x7F) ? (d->nseg & 0x7F) : 8;    /* bit 7: no top cap (a lower segment of a stack) */
            if (lod == 1 && n > 6) n = 6;
            tris += ocyl(vb, ib, v0, ox, oz, d->x0, d->z0, d->r0, d->r1, n, !(d->nseg & 0x80), d->y0, d->y1, d->rgb, lt, d->finish, ymin, ymax);
            break;
        }
        case DECO_WEDGE:
            tris += owedge(vb, ib, v0, ox, oz, d, lt, ymin, ymax);
            break;
        case DECO_STAIR:
            tris += ostair(vb, ib, v0, ox, oz, d, lt, ymin, ymax);
            break;
        case DECO_HIDDEN:
            break;
        case DECO_BEAM:
            if (d->finish == FINISH_TRACK || d->finish == FINISH_BUCKET || d->finish == FINISH_PIN) {
                tris += crawler(vb,ib,v0,ox,oz,d,lt,lod,ymin,ymax);
            } else if (d->finish == FINISH_WHEEL && lod) {
                /* Keep six independent silhouettes even at a distance. */
                const double r = d->r0*cos(3.14159265358979/8);
                tris += obox(vb,ib,v0,ox,oz,d->x0,d->z0,d->x1,d->z1,r*0.85,
                             d->y0-r,d->y0+r,d->rgb,lt,4|8|16,FINISH_NONE,ymin,ymax);
            } else if (d->finish == FINISH_WHEEL) tris += wheel(vb, ib, v0, ox, oz, d, lt, ymin, ymax);
            else tris += obeam(vb, ib, v0, ox, oz, d, lt, ymin, ymax);
            break;
        case DECO_OBOX:
            tris += obox(vb, ib, v0, ox, oz, d->x0, d->z0, d->x1, d->z1, d->r0, d->y0, d->y1, d->rgb, lt, faces, d->finish, ymin, ymax);
            break;
        default:
            tris += obox(vb, ib, v0, ox, oz, d->x0, mz, d->x1, mz, 0.5 * (d->z1 - d->z0), d->y0, d->y1, d->rgb, lt, faces, d->finish, ymin, ymax);
            break;
        }
    }
    return tris;
}
