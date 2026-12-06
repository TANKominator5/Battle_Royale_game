/* Survive Royale baker - the soldier for actors.bin (M15, PLAN.md 4.6).
 * Smooth lofted shapes (superellipse rings) and ellipsoids per rigid part,
 * three detail levels sharing one skeleton. Lighting is baked per vertex from
 * a fixed model-space light (no live sun, user 2026-12-06), plus a height
 * occlusion term; clothing gets a three-tone camouflage from integer noise.
 * Gear parts (helmet, vest, backpack) are baked light grey: the game tints
 * them per level. Triangle winding is fixed per triangle against the shape
 * normal, so every primitive can be written in any order. */
#include <math.h>
#include <string.h>

#include "actorsfile.h"
#include "baker.h"

#define MAXV 4096

typedef struct AMesh {
    Bytes    vb, ib;
    uint32_t nv, ntri;
    double   p[MAXV][3], n[MAXV][3];
} AMesh;

typedef struct Lod {
    int limb, torso, head_seg, head_rings, coarse, detail, far;
} Lod;

/* Rest-pose pivots (metres) and parents: the skeleton every LOD shares. */
static const double k_pivot[ACT_PART_COUNT][3] = {
    { 0.0, 0.98, 0.0 },   { 0.0, 1.05, 0.0 },   { 0.0, 1.52, 0.0 },   { 0.0, 1.52, 0.0 },
    { 0.0, 1.05, 0.0 },   { 0.0, 1.05, 0.0 },
    { -0.19, 1.44, 0.0 }, { -0.215, 1.17, 0.0 }, { 0.19, 1.44, 0.0 },  { 0.215, 1.17, 0.0 },
    { -0.10, 0.93, 0.0 }, { -0.10, 0.50, 0.0 },  { 0.10, 0.93, 0.0 },  { 0.10, 0.50, 0.0 },
    { 0.225, 0.88, 0.0 }, { 0.0, 0.0, 0.0 },
};
static const uint8_t k_parent[ACT_PART_COUNT] = {
    0xFF, ACT_PELVIS, ACT_CHEST, ACT_HEAD, ACT_CHEST, ACT_CHEST,
    ACT_CHEST, ACT_UARM_L, ACT_CHEST, ACT_UARM_R,
    ACT_PELVIS, ACT_THIGH_L, ACT_PELVIS, ACT_THIGH_R,
    ACT_FARM_R, 0xFF,
};

/* ---- palette (sRGB 0..255) ---- */
static const double C_JACKET[3] = { 96, 101, 74 }, C_TROUSER[3] = { 104, 98, 78 }, C_BOOT[3] = { 52, 44, 38 };
static const double C_SKIN[3] = { 178, 136, 110 }, C_HAIR[3] = { 48, 40, 34 }, C_GLOVE[3] = { 58, 58, 52 };
static const double C_BELT[3] = { 60, 54, 44 }, C_GEAR[3] = { 222, 222, 222 }, C_GUN[3] = { 46, 47, 48 };
static const double C_PAD[3] = { 64, 66, 62 }, C_POCKET[3] = { 92, 87, 70 };

static int16_t qa(double v)
{
    v *= ACTORS_MESH_UNITS;
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    return (int16_t)v;
}

static uint8_t c8a(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

/* Integer value noise in [0, 1) on a 3D lattice (exact, no CRT calls). */
static double hash3(int x, int y, int z)
{
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (double)(h & 0xFFFFu) / 65536.0;
}

static double vnoise(double x, double y, double z)
{
    const int ix = (int)floor(x), iy = (int)floor(y), iz = (int)floor(z);
    const double fx = x - ix, fy = y - iy, fz = z - iz;
    const double ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy), uz = fz * fz * (3 - 2 * fz);
    double r = 0.0;
    for (int k = 0; k < 8; ++k) {
        const int dx = k & 1, dy = (k >> 1) & 1, dz = (k >> 2) & 1;
        r += hash3(ix + dx, iy + dy, iz + dz) * (dx ? ux : 1 - ux) * (dy ? uy : 1 - uy) * (dz ? uz : 1 - uz);
    }
    return r;
}

/* Three-tone camouflage blotches for cloth. */
static double camo(const double p[3])
{
    const double a = vnoise(p[0] * 9.0 + 3.1, p[1] * 7.0, p[2] * 9.0 - 1.7);
    const double b = vnoise(p[0] * 17.0 - 5.0, p[1] * 13.0 + 2.0, p[2] * 17.0);
    if (a > 0.62) return 0.78;
    if (b > 0.66) return 1.10;
    return 0.95 + 0.06 * (a - 0.5);
}

static int is_cloth(const double rgb[3])
{
    return (rgb[0] == C_JACKET[0] && rgb[1] == C_JACKET[1]) || (rgb[0] == C_TROUSER[0] && rgb[1] == C_TROUSER[1]);
}

/* Face details painted on the head (eyes, brows, mouth, hair at the back). */
static void head_colour(const double p[3], double rgb[3])
{
    const double y = p[1], z = p[2], ax = fabs(p[0]);
    if (y > 1.705 || (z > 0.0 && y > 1.585 && ax < 0.074)) { memcpy(rgb, C_HAIR, sizeof C_HAIR); return; }
    memcpy(rgb, C_SKIN, sizeof C_SKIN);
    if (z < -0.06) {
        if (y > 1.648 && y < 1.664 && ax > 0.018 && ax < 0.052) { rgb[0] = 40; rgb[1] = 34; rgb[2] = 30; }       /* eyes */
        else if (y > 1.672 && y < 1.684 && ax > 0.014 && ax < 0.058) { rgb[0] = 70; rgb[1] = 54; rgb[2] = 42; } /* brows */
        else if (y > 1.584 && y < 1.594 && ax < 0.026) { rgb[0] = 128; rgb[1] = 84; rgb[2] = 72; }              /* mouth */
    }
}

/* Joint blending (smooth elbows, knees, shoulders, hips): a vertex follows its own
 * part and, by weight w, a second part. Stored in the vertex alpha byte:
 * other part in the high 4 bits, w * 15 in the low 4 bits (P1 shader). */
static int    s_blend_other;
static double s_blend_w;

static uint32_t vtx(AMesh *m, int part, const double p[3], const double nin[3], const double base[3])
{
    double n[3] = { nin[0], nin[1], nin[2] };
    const double nl = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 1e-12) { n[0] /= nl; n[1] /= nl; n[2] /= nl; } else { n[1] = 1.0; }
    double rgb[3] = { base[0], base[1], base[2] };
    if (part == ACT_HEAD && base == C_SKIN) head_colour(p, rgb);
    double s = 1.0;
    if (part != ACT_SHADOW) {
        /* Fixed light from above, slightly left and behind (the third-person view sees the back). */
        const double L[3] = { -0.35, 0.88, 0.18 };
        const double ll = sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
        double d = (n[0] * L[0] + n[1] * L[1] + n[2] * L[2]) / ll;
        if (d < 0.0) d = 0.0;
        const double fill = -(n[0] * L[0] + n[2] * L[2]) / ll;   /* opposite side, horizontal */
        s = 0.46 + 0.56 * d + 0.14 * (fill > 0.0 ? fill : 0.0) + 0.06 * n[1];
        double h = p[1] / 1.2;
        if (h > 1.0) h = 1.0;
        s *= 0.80 + 0.20 * h;
        if (is_cloth(base)) s *= camo(p);
    }
    uint8_t *v = bytes_grow(&m->vb, MAP_VERTEX_STRIDE);
    le_wr16(v + 0, (uint16_t)qa(p[0]));
    le_wr16(v + 2, (uint16_t)qa(p[1]));
    le_wr16(v + 4, (uint16_t)qa(p[2]));
    le_wr16(v + 6, (uint16_t)part);
    v[8] = c8a(rgb[0] * s); v[9] = c8a(rgb[1] * s); v[10] = c8a(rgb[2] * s);
    {
        int wq = (int)(s_blend_w * 15.0 + 0.5);
        wq = wq < 0 ? 0 : (wq > 15 ? 15 : wq);
        v[11] = (uint8_t)(wq ? ((s_blend_other & 15) << 4) | wq : 0);
    }
    memcpy(m->p[m->nv], p, sizeof m->p[0]);
    memcpy(m->n[m->nv], n, sizeof m->n[0]);
    return m->nv++;
}

/* Triangle wound counter-clockwise when seen from the side its vertex normals face. */
static void tri(AMesh *m, uint32_t a, uint32_t b, uint32_t c)
{
    const double *pa = m->p[a], *pb = m->p[b], *pc = m->p[c];
    const double u[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
    const double w[3] = { pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2] };
    const double g[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
    const double s = g[0] * (m->n[a][0] + m->n[b][0] + m->n[c][0]) + g[1] * (m->n[a][1] + m->n[b][1] + m->n[c][1]) +
                     g[2] * (m->n[a][2] + m->n[b][2] + m->n[c][2]);
    if (s < 0.0) { const uint32_t t = b; b = c; c = t; }
    le_wr16(bytes_grow(&m->ib, 2), (uint16_t)a);
    le_wr16(bytes_grow(&m->ib, 2), (uint16_t)b);
    le_wr16(bytes_grow(&m->ib, 2), (uint16_t)c);
    m->ntri++;
}

/* ---- lofted tube of superellipse rings (horizontal rings, ascending or descending y) ---- */
typedef struct Ring {
    double y, cx, cz, rx, rz, e;
    const double *rgb;
    int    pp;            /* part + 1 for this ring (0 = the tube's part) */
    int    other;         /* blend partner part */
    double w;             /* blend weight 0..1 */
} Ring;

static double spow(double v, double e) { return v < 0.0 ? -pow(-v, e) : pow(v, e); }

static void tube(AMesh *m, int part, const Ring *rin, int nr, int sides, int cap0, int cap1, int coarse)
{
    Ring r[16];
    int n = 0;
    if (coarse && nr > 2) { r[0] = rin[0]; r[1] = rin[nr - 1]; n = 2; }
    else { for (int i = 0; i < nr; ++i) r[i] = rin[i]; n = nr; }
    uint32_t first[16];
    for (int k = 0; k < n; ++k) {
        const int kp = k > 0 ? k - 1 : k, kn = k < n - 1 ? k + 1 : k;
        const double dy = r[kn].y - r[kp].y;
        double dr = dy != 0.0 ? ((r[kn].rx + r[kn].rz) - (r[kp].rx + r[kp].rz)) * 0.5 / dy : 0.0;
        if (dr > 0.5) dr = 0.5;          /* tapered ends (shoulder curl, fingertips) are not over-lit */
        if (dr < -0.5) dr = -0.5;
        first[k] = m->nv;
        s_blend_other = r[k].other;
        s_blend_w = r[k].w;
        const int rp = r[k].pp ? r[k].pp - 1 : part;
        for (int s = 0; s < sides; ++s) {
            const double t = 2.0 * 3.14159265358979 * ((double)s + 0.5) / (double)sides;
            const double c = cos(t), sn = sin(t), ex = 2.0 / r[k].e;
            const double p[3] = { r[k].cx + r[k].rx * spow(c, ex), r[k].y, r[k].cz + r[k].rz * spow(sn, ex) };
            double nx = spow(c, 2.0 - ex) / r[k].rx, nz = spow(sn, 2.0 - ex) / r[k].rz;
            const double l = sqrt(nx * nx + nz * nz);
            nx /= l; nz /= l;
            const double nn[3] = { nx, -dr, nz };
            vtx(m, rp, p, nn, r[k].rgb);
        }
    }
    for (int k = 0; k + 1 < n; ++k)
        for (int s = 0; s < sides; ++s) {
            const uint32_t a = first[k] + (uint32_t)s, b = first[k] + (uint32_t)((s + 1) % sides);
            const uint32_t c = first[k + 1] + (uint32_t)s, d = first[k + 1] + (uint32_t)((s + 1) % sides);
            tri(m, a, b, d);
            tri(m, a, d, c);
        }
    for (int end = 0; end < 2; ++end) {
        if (!(end ? cap1 : cap0)) continue;
        const Ring *e = &r[end ? n - 1 : 0];
        const int ep = e->pp ? e->pp - 1 : part;
        s_blend_other = e->other;
        s_blend_w = e->w;
        const double up = ((end ? 1 : -1) * (r[n - 1].y - r[0].y) >= 0.0) ? 1.0 : -1.0;
        const double c[3] = { e->cx, e->y, e->cz }, nn[3] = { 0.0, up, 0.0 };
        const uint32_t ci = vtx(m, ep, c, nn, e->rgb);
        const uint32_t f0 = m->nv;
        for (int s = 0; s < sides; ++s) {                   /* cap rim: own vertices with the cap normal */
            const uint32_t src = first[end ? n - 1 : 0] + (uint32_t)s;
            vtx(m, ep, m->p[src], nn, e->rgb);
        }
        for (int s = 0; s < sides; ++s) tri(m, ci, f0 + (uint32_t)s, f0 + (uint32_t)((s + 1) % sides));
    }
    s_blend_other = 0;
    s_blend_w = 0.0;
}

/* Tube through a subset of rings (coarser detail levels keep the joint rings). */
static void tube_pick(AMesh *m, int part, const Ring *all, const int *idx, int n, int sides, int cap0, int cap1)
{
    Ring r[16];
    for (int i = 0; i < n; ++i) r[i] = all[idx[i]];
    tube(m, part, r, n, sides, cap0, cap1, 0);
}

/* ---- ellipsoid band between latitudes lat0..lat1 (0 = top, pi = bottom) ---- */
static void ellipsoid(AMesh *m, int part, const double c[3], const double rr[3], int seg, int rings,
                      double lat0, double lat1, const double *rgb, double jaw)
{
    const uint32_t base = m->nv;
    for (int i = 0; i <= rings; ++i) {
        const double la = lat0 + (lat1 - lat0) * (double)i / (double)rings;
        const double sy = cos(la), sr = sin(la);
        for (int s = 0; s < seg; ++s) {
            const double t = 2.0 * 3.14159265358979 * (double)s / (double)seg;
            double k = 1.0;
            if (jaw > 0.0 && sy < 0.0) k = 1.0 - jaw * (-sy);   /* narrower chin */
            const double p[3] = { c[0] + rr[0] * sr * cos(t) * k, c[1] + rr[1] * sy, c[2] + rr[2] * sr * sin(t) * k };
            const double nn[3] = { sr * cos(t) / rr[0], sy / rr[1], sr * sin(t) / rr[2] };
            vtx(m, part, p, nn, rgb);
        }
    }
    for (int i = 0; i < rings; ++i)
        for (int s = 0; s < seg; ++s) {
            const uint32_t a = base + (uint32_t)(i * seg + s), b = base + (uint32_t)(i * seg + (s + 1) % seg);
            const uint32_t cc = a + (uint32_t)seg, d = b + (uint32_t)seg;
            if (i > 0 || lat0 > 0.01) tri(m, a, b, d);
            if (i < rings - 1 || lat1 < 3.13) tri(m, a, d, cc);
        }
}

static void box(AMesh *m, int part, double x0, double y0, double z0, double x1, double y1, double z1, const double *rgb)
{
    const double f[6][4][3] = {
        { {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1} }, { {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0} },
        { {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1} }, { {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0} },
        { {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0} }, { {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1} },
    };
    const double nn[6][3] = { {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0} };
    for (int k = 0; k < 6; ++k) {
        uint32_t v[4];
        for (int j = 0; j < 4; ++j) v[j] = vtx(m, part, f[k][j], nn[k], rgb);
        tri(m, v[0], v[1], v[2]);
        tri(m, v[0], v[2], v[3]);
    }
}

/* ---- the soldier ---- */
static void soldier(AMesh *m, const Lod *L)
{
    const int co = L->coarse;
    /* Pelvis + hips (belt at the top). */
    const Ring pel[] = {
        { 0.84, 0, 0.0, 0.120, 0.095, 2.4, C_TROUSER }, { 0.92, 0, 0.0, 0.158, 0.108, 2.4, C_TROUSER },
        { 1.02, 0, 0.0, 0.156, 0.106, 2.4, C_BELT }, { 1.07, 0, 0.0, 0.152, 0.104, 2.4, C_BELT },
    };
    tube(m, ACT_PELVIS, pel, 4, L->torso, !L->far, 0, co);
    /* Torso: waist to shoulders, closed at the neck. */
    const Ring tor[] = {
        { 1.05, 0, 0.0, 0.150, 0.102, 2.6, C_JACKET }, { 1.28, 0, -0.005, 0.176, 0.120, 2.6, C_JACKET }, { 1.38, 0, -0.005, 0.190, 0.122, 2.6, C_JACKET },
        { 1.45, 0, 0.0, 0.186, 0.112, 2.4, C_JACKET }, { 1.50, 0, 0.005, 0.110, 0.078, 2.2, C_JACKET },
    };
    tube(m, ACT_CHEST, tor, 5, L->torso, 0, 1, co);
    /* Neck + head (face painted in head_colour). */
    const Ring neck[] = { { 1.47, 0, 0.005, 0.050, 0.050, 2.0, C_SKIN }, { 1.57, 0, 0.0, 0.046, 0.048, 2.0, C_SKIN } };
    if (!L->far) tube(m, ACT_HEAD, neck, 2, L->limb > 4 ? 6 : 4, 0, 0, 0);
    const double hc[3] = { 0.0, 1.640, 0.0 }, hr[3] = { 0.084, 0.112, 0.100 };
    ellipsoid(m, ACT_HEAD, hc, hr, L->head_seg, L->head_rings, 0.0, 3.14159265358979, C_SKIN, L->detail ? 0.22 : 0.0);
    if (L->detail) {
        const double nc[3] = { 0.0, 1.622, -0.098 }, nr[3] = { 0.014, 0.026, 0.020 };
        ellipsoid(m, ACT_HEAD, nc, nr, 4, 2, 0.0, 3.14159265358979, C_SKIN, 0.0);           /* nose */
        /* Face features as geometry (vertex colours alone were too coarse to show them). */
        static const double C_EYE[3] = { 30, 27, 26 }, C_BROW[3] = { 52, 42, 34 }, C_LIP[3] = { 128, 84, 72 };
        for (int sd = -1; sd <= 1; sd += 2) {
            const double ec2[3] = { sd * 0.033, 1.657, -0.086 }, er2[3] = { 0.012, 0.008, 0.007 };
            ellipsoid(m, ACT_HEAD, ec2, er2, 4, 2, 0.0, 3.14159265358979, C_EYE, 0.0);       /* eye */
            box(m, ACT_HEAD, sd > 0 ? 0.016 : -0.054, 1.671, -0.094, sd > 0 ? 0.054 : -0.016, 1.680, -0.080, C_BROW);
            const double ac[3] = { sd * 0.086, 1.640, 0.006 }, ar[3] = { 0.012, 0.026, 0.018 };
            ellipsoid(m, ACT_HEAD, ac, ar, 4, 2, 0.0, 3.14159265358979, C_SKIN, 0.0);        /* ear */
        }
        box(m, ACT_HEAD, -0.021, 1.589, -0.094, 0.021, 1.597, -0.082, C_LIP);                 /* mouth */
    }
    /* Helmet: dome down to the brow, with a rim. */
    const double kc[3] = { 0.0, 1.668, 0.008 }, kr[3] = { 0.112, 0.100, 0.124 };
    ellipsoid(m, ACT_HELMET, kc, kr, L->head_seg > 8 ? 8 : L->head_seg, L->head_rings > 4 ? 3 : (L->far ? 1 : 2), 0.0, 1.66,
              C_GEAR, 0.0);
    if (L->detail) {
        const Ring rim[] = { { 1.655, 0, 0.012, 0.120, 0.134, 2.0, C_GEAR }, { 1.672, 0, 0.010, 0.116, 0.130, 2.0, C_GEAR } };
        tube(m, ACT_HELMET, rim, 2, 8, 0, 0, 0);
    }
    /* Vest over the torso (tinted per level), pouches at the front. */
    const Ring vest[] = {
        { 1.08, 0, 0.0, 0.170, 0.124, 2.5, C_GEAR }, { 1.32, 0, -0.005, 0.194, 0.134, 2.5, C_GEAR },
        { 1.43, 0, 0.0, 0.178, 0.122, 2.3, C_GEAR },
    };
    if (!L->far) tube(m, ACT_VEST, vest, 3, L->torso, 1, 1, co);
    if (L->detail)
        for (int i = -1; i <= 1; i += 2)
            box(m, ACT_VEST, i * 0.06 - 0.035, 1.10, -0.158, i * 0.06 + 0.035, 1.21, -0.128, C_GEAR);
    /* Backpack: rounded block on the back, darker flap. */
    const Ring pack[] = {
        { 1.04, 0, 0.215, 0.140, 0.080, 4.0, C_GEAR }, { 1.30, 0, 0.222, 0.148, 0.086, 4.0, C_GEAR },
        { 1.40, 0, 0.218, 0.140, 0.082, 4.0, C_GEAR },
    };
    if (!L->far) tube(m, ACT_PACK, pack, 3, L->torso > 6 ? 8 : 4, 1, 1, co);
    if (L->detail) {
        const Ring roll[] = { { 1.40, 0, 0.215, 0.135, 0.06, 2.0, C_GEAR }, { 1.46, 0, 0.215, 0.12, 0.05, 2.0, C_GEAR } };
        tube(m, ACT_PACK, roll, 2, 6, 0, 1, 0);
    }
    if (L->detail) {
        /* Collar, backpack straps over the shoulders, belt pouches, radio pouch. */
        const Ring col[] = { { 1.465, 0, 0.004, 0.078, 0.070, 2.0, C_JACKET }, { 1.515, 0, 0.004, 0.064, 0.060, 2.0, C_JACKET } };
        tube(m, ACT_CHEST, col, 2, 8, 0, 0, 0);
        for (int sd = -1; sd <= 1; sd += 2) {
            box(m, ACT_PELVIS, sd * 0.150 - 0.030, 0.96, 0.020, sd * 0.150 + 0.030, 1.06, 0.095, C_BELT);    /* pouch */
        }
        box(m, ACT_VEST, -0.150, 1.27, -0.160, -0.085, 1.38, -0.130, C_GEAR);                              /* radio */
        box(m, ACT_VEST, 0.015, 1.10, -0.162, 0.070, 1.20, -0.130, C_GEAR);                                /* middle */
    }
    /* Arms (left = -X): ONE tube from the shoulder through the elbow and wrist to the
     * fingertips. Rings near the shoulder and elbow follow two parts (blended), so a
     * bent elbow curves instead of showing two pipes. The hand is the end of the tube. */
    for (int sd = -1; sd <= 1; sd += 2) {
        const int ua = sd < 0 ? ACT_UARM_L : ACT_UARM_R, fa = sd < 0 ? ACT_FARM_L : ACT_FARM_R;
        const Ring arm[12] = {
            { 1.478, sd * 0.158, 0.0, 0.026, 0.030, 2.0, C_JACKET, ua + 1, ACT_CHEST, 0.55 },   /* curls in to the neck */
            { 1.452, sd * 0.180, 0.0, 0.048, 0.049, 2.0, C_JACKET, ua + 1, ACT_CHEST, 0.35 },
            { 1.400, sd * 0.195, 0.0, 0.054, 0.053, 2.0, C_JACKET, ua + 1, ACT_CHEST, 0.08 },
            { 1.240, sd * 0.211, 0.0, 0.045, 0.046, 2.0, C_JACKET, ua + 1, fa, 0.15 },
            { 1.170, sd * 0.215, 0.0, 0.042, 0.043, 2.0, C_JACKET, fa + 1, ua, 0.50 },
            { 1.105, sd * 0.218, 0.0, 0.042, 0.042, 2.0, C_JACKET, fa + 1, ua, 0.15 },
            { 0.955, sd * 0.224, 0.0, 0.034, 0.032, 2.0, C_JACKET, fa + 1, 0, 0.0 },
            { 0.935, sd * 0.225, -0.002, 0.028, 0.026, 2.0, C_SKIN, fa + 1, 0, 0.0 },
            { 0.895, sd * 0.226, -0.004, 0.023, 0.039, 2.4, C_SKIN, fa + 1, 0, 0.0 },
            { 0.855, sd * 0.227, -0.006, 0.022, 0.041, 2.4, C_SKIN, fa + 1, 0, 0.0 },
            { 0.826, sd * 0.227, -0.009, 0.019, 0.033, 2.2, C_SKIN, fa + 1, 0, 0.0 },
            { 0.808, sd * 0.227, -0.009, 0.011, 0.018, 2.0, C_SKIN, fa + 1, 0, 0.0 },
        };
        static const int k_arm_full[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        static const int k_arm_mid[7] = { 0, 1, 3, 4, 6, 8, 11 };
        static const int k_arm_far[4] = { 1, 4, 6, 11 };
        if (L->far) tube_pick(m, ua, arm, k_arm_far, 4, L->limb, 0, 1);
        else if (L->coarse) tube_pick(m, ua, arm, k_arm_mid, 7, L->limb, 0, 1);
        else tube_pick(m, ua, arm, k_arm_full, 12, L->limb, 0, 1);
        if (L->detail) {   /* thumb */
            const double tc[3] = { sd * 0.214, 0.878, -0.032 }, tr[3] = { 0.011, 0.023, 0.011 };
            ellipsoid(m, fa, tc, tr, 5, 3, 0.0, 3.14159265358979, C_SKIN, 0.0);
        }
    }
    /* Legs: ONE tube from the hip through the knee to the ankle (blended at hip and knee);
     * the boot is rigid with the shin. */
    for (int sd = -1; sd <= 1; sd += 2) {
        const int th = sd < 0 ? ACT_THIGH_L : ACT_THIGH_R, sh = sd < 0 ? ACT_SHIN_L : ACT_SHIN_R;
        const Ring leg[8] = {
            { 0.950, sd * 0.094, 0.0, 0.088, 0.092, 2.0, C_TROUSER, th + 1, ACT_PELVIS, 0.30 },
            { 0.700, sd * 0.099, -0.003, 0.074, 0.077, 2.0, C_TROUSER, th + 1, 0, 0.0 },
            { 0.560, sd * 0.100, -0.004, 0.062, 0.064, 2.0, C_TROUSER, th + 1, sh, 0.20 },
            { 0.500, sd * 0.100, -0.004, 0.060, 0.062, 2.0, C_TROUSER, sh + 1, th, 0.50 },
            { 0.440, sd * 0.100, -0.002, 0.057, 0.059, 2.0, C_TROUSER, sh + 1, th, 0.20 },
            { 0.320, sd * 0.100, 0.008, 0.058, 0.062, 2.0, C_TROUSER, sh + 1, 0, 0.0 },
            { 0.160, sd * 0.100, 0.003, 0.047, 0.049, 2.0, C_TROUSER, sh + 1, 0, 0.0 },
            { 0.000, sd * 0.100, 0.000, 0.050, 0.060, 2.6, C_BOOT, sh + 1, 0, 0.0 },
        };
        static const int k_leg_full[7] = { 0, 1, 2, 3, 4, 5, 6 };
        static const int k_leg_mid[5] = { 0, 2, 3, 4, 6 };
        static const int k_leg_far[3] = { 0, 3, 7 };
        if (L->far) { tube_pick(m, th, leg, k_leg_far, 3, L->limb, 0, 0); continue; }
        if (L->coarse) tube_pick(m, th, leg, k_leg_mid, 5, L->limb, 0, 0);
        else tube_pick(m, th, leg, k_leg_full, 7, L->limb, 0, 0);
        const Ring boot[] = {
            { 0.00, sd * 0.100, -0.035, 0.056, 0.128, 3.0, C_BOOT }, { 0.07, sd * 0.100, -0.030, 0.055, 0.120, 3.0, C_BOOT },
            { 0.18, sd * 0.100, 0.0, 0.052, 0.056, 2.2, C_BOOT },
        };
        tube(m, sh, boot, 3, L->limb > 4 ? L->limb : 4, 1, 0, co);
        if (L->detail) {
            const double pc[3] = { sd * 0.100, 0.520, -0.056 }, pr[3] = { 0.046, 0.054, 0.022 };
            ellipsoid(m, sh, pc, pr, 6, 3, 0.0, 3.14159265358979, C_PAD, 0.0);                          /* knee pad */
            box(m, th, sd * 0.170, 0.64, -0.050, sd * 0.188, 0.76, 0.040, C_POCKET);                      /* cargo pocket */
        }
    }
    if (L->detail) box(m, ACT_THIGH_R, 0.150, 0.76, 0.030, 0.205, 0.90, 0.090, C_BELT);              /* holster */
    /* Rifle in the right hand, modelled pointing down (forward once the arm aims). */
    if (L->coarse) {
        box(m, ACT_RIFLE, 0.214, 0.40, -0.02, 0.236, 1.10, 0.03, C_GUN);
    } else {
        box(m, ACT_RIFLE, 0.214, 0.70, -0.025, 0.236, 1.04, 0.035, C_GUN);   /* receiver */
        box(m, ACT_RIFLE, 0.219, 0.30, -0.010, 0.231, 0.70, 0.010, C_GUN);   /* barrel */
        box(m, ACT_RIFLE, 0.216, 1.04, -0.020, 0.234, 1.20, 0.050, C_GUN);   /* stock */
        if (L->detail) {
            box(m, ACT_RIFLE, 0.217, 0.78, 0.035, 0.233, 0.86, 0.110, C_GUN); /* magazine */
        }
    }
    /* No contact shadow (user after M15): part ACT_SHADOW stays reserved and empty. */
}

static void mesh_out(Bytes *out, AMesh *m, uint32_t *nv)
{
    le_wr32(bytes_grow(out, 4), m->nv);
    le_wr32(bytes_grow(out, 4), m->ib.size / 2u);
    bytes_put(out, m->vb.p, m->vb.size);
    bytes_put(out, m->ib.p, m->ib.size);
    *nv = m->nv;
}

/* ---- the helicopter (M20): olive body, glass, boom, fin, skids, rotors ---- */
static void helicopter(AMesh *m)
{
    static const double C_BODY[3] = { 85, 96, 63 }, C_DARK[3] = { 44, 46, 44 }, C_GLASS[3] = { 36, 46, 54 };
    const double bc[3] = { 0.0, 1.45, -0.5 }, br[3] = { 1.05, 1.05, 2.05 };
    ellipsoid(m, ACT_HELI_BODY, bc, br, 10, 6, 0.0, 3.14159265358979, C_BODY, 0.0);
    const double gc[3] = { 0.0, 1.70, -1.30 }, gr[3] = { 0.88, 0.70, 1.05 };
    ellipsoid(m, ACT_HELI_BODY, gc, gr, 8, 3, 0.0, 1.70, C_GLASS, 0.0);                        /* windshield */
    box(m, ACT_HELI_BODY, -0.50, 2.30, -0.70, 0.50, 2.62, 0.95, C_BODY);                        /* engine */
    box(m, ACT_HELI_BODY, -0.18, 1.45, 1.10, 0.18, 1.85, 6.25, C_BODY);                         /* tail boom */
    box(m, ACT_HELI_BODY, -0.06, 1.60, 5.70, 0.06, 3.00, 6.40, C_BODY);                         /* fin */
    box(m, ACT_HELI_BODY, -0.90, 1.60, 5.00, 0.90, 1.68, 5.50, C_BODY);                         /* stabiliser */
    box(m, ACT_HELI_BODY, -0.08, 2.62, -0.10, 0.08, 2.86, 0.10, C_DARK);                        /* mast */
    for (int sd = -1; sd <= 1; sd += 2) {
        box(m, ACT_HELI_BODY, sd * 0.95 - 0.05, 0.00, -1.90, sd * 0.95 + 0.05, 0.08, 1.70, C_DARK);   /* skid */
        box(m, ACT_HELI_BODY, sd * 0.85 - 0.04, 0.08, -1.05, sd * 0.85 + 0.04, 0.70, -0.95, C_DARK);  /* struts */
        box(m, ACT_HELI_BODY, sd * 0.85 - 0.04, 0.08, 0.75, sd * 0.85 + 0.04, 0.70, 0.85, C_DARK);
    }
    box(m, ACT_HELI_ROTOR, -5.20, 2.86, -0.13, 5.20, 2.91, 0.13, C_DARK);                       /* main rotor */
    box(m, ACT_HELI_ROTOR, -0.13, 2.86, -5.20, 0.13, 2.91, 5.20, C_DARK);
    box(m, ACT_HELI_TAIL, 0.18, 2.20 - 0.70, 6.15 - 0.07, 0.22, 2.20 + 0.70, 6.15 + 0.07, C_DARK);   /* tail rotor */
    box(m, ACT_HELI_TAIL, 0.18, 2.20 - 0.07, 6.15 - 0.70, 0.22, 2.20 + 0.07, 6.15 + 0.70, C_DARK);
}

/* ---- the parachute (M21): canopy, lines and risers (two-sided). Part 0 = canopy and the upper
 * line ends, part 1 = the lower line ends and the risers on the harness (they follow the body). ---- */
static void beam(AMesh *m, int part0, int part1, const double p0[3], const double p1[3], double w, const double *rgb)
{
    /* Two crossed thin quads along p0 -> p1 (drawn two-sided). */
    const double d[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
    const double a1[3] = { w, 0.0, 0.0 }, a2[3] = { 0.0, 0.0, w };
    for (int k = 0; k < 2; ++k) {
        const double *o = k ? a2 : a1;
        const double n[3] = { k ? 1.0 : 0.0, 0.3, k ? 0.0 : 1.0 };
        const double q[4][3] = { { p0[0] - o[0], p0[1] - o[1], p0[2] - o[2] }, { p0[0] + o[0], p0[1] + o[1], p0[2] + o[2] },
                                 { p1[0] + o[0], p1[1] + o[1], p1[2] + o[2] }, { p1[0] - o[0], p1[1] - o[1], p1[2] - o[2] } };
        uint32_t v[4];
        for (int j = 0; j < 4; ++j) v[j] = vtx(m, j < 2 ? part0 : part1, q[j], n, rgb);
        tri(m, v[0], v[1], v[2]);
        tri(m, v[0], v[2], v[3]);
    }
    (void)d;
}

static void quad4(AMesh *m, const double a[3], const double b[3], const double c[3], const double d[3],
                  const double n[3], const double *rgb)
{
    const uint32_t v0 = vtx(m, 0, a, n, rgb), v1 = vtx(m, 0, b, n, rgb), v2 = vtx(m, 0, c, n, rgb), v3 = vtx(m, 0, d, n, rgb);
    tri(m, v0, v1, v2);
    tri(m, v0, v2, v3);
}

/* Ram-air canopy (M21, user reference): a wing arched across the span (x), 7 cells
 * that puff between the ribs, an airfoil along the chord (z, leading edge at -z),
 * open cell mouths at the front, 16 lines down to two risers at the shoulders. */
#define CN_CELLS   7
#define CN_SUB     2
#define CN_SEG     (CN_CELLS * CN_SUB)
#define CN_CHORD   3
static void canopy_point(int i, int j, int top, double out[3], double n[3])
{
    const double PI = 3.14159265358979;
    static const double k_u[CN_CHORD] = { 0.0, 0.32, 1.0 };          /* chord stations, front -> back */
    static const double k_th[CN_CHORD] = { 0.55, 0.48, 0.06 };       /* airfoil thickness */
    static const double k_drop[CN_CHORD] = { 0.16, 0.0, 0.12 };      /* nose and tail sit a little lower */
    const double R = 4.3, A = 56.0 * PI / 180.0, YC = 1.95;
    const double f = (double)i / (double)CN_SEG;                     /* 0..1 across the span */
    const double a = -A + 2.0 * A * f;
    const double sub = (double)(i % CN_SUB) / (double)CN_SUB;        /* position inside the cell */
    const double puff = top ? 0.11 * sin(PI * sub) : -0.05 * sin(PI * sub);
    const double th = k_th[j];
    const double r = R + (top ? th * 0.62 + puff : -th * 0.38 + puff);
    const double zc = -1.8 + 3.6 * k_u[j];
    out[0] = r * sin(a);
    out[1] = YC + r * cos(a) - k_drop[j];
    out[2] = zc;
    const double sgn = top ? 1.0 : -1.0;
    n[0] = sgn * sin(a); n[1] = sgn * cos(a); n[2] = j == 0 ? -0.35 : (j == CN_CHORD - 1 ? 0.25 : 0.0);
}

/* Skin normal at span index ii for the quad starting at i: radial, tilted across the span by
 * the cell's puff (rising from the rib, falling into the next), exaggerated so each cell
 * reads as a filled tube - one half lit, one half shaded (reference video). */
static void puff_normal(int i, int ii, int top, double n[3])
{
    const double PI = 3.14159265358979, A = 56.0 * PI / 180.0, R = 4.3;
    const double a = -A + 2.0 * A * (double)ii / (double)CN_SEG;
    const double sub = (double)(ii - (i / CN_SUB) * CN_SUB) / (double)CN_SUB;   /* 0..1 inside the quad's cell */
    const double amp = top ? 0.11 : -0.05;
    const double slope = 1.8 * amp * PI * cos(PI * sub) * (double)CN_CELLS / (2.0 * A) / R;
    const double sgn = top ? 1.0 : -1.0;
    n[0] = sgn * (sin(a) - slope * cos(a));
    n[1] = sgn * (cos(a) + slope * sin(a));
    n[2] = 0.0;
}

static void quad4n(AMesh *m, const double p[4][3], const double n[4][3], const double *rgb)
{
    uint32_t v[4];
    for (int k = 0; k < 4; ++k) v[k] = vtx(m, 0, p[k], n[k], rgb);
    tri(m, v[0], v[1], v[2]);
    tri(m, v[0], v[2], v[3]);
}

static void parachute(AMesh *m)
{
    static const double C_A[3] = { 62, 66, 70 }, C_B[3] = { 104, 110, 82 };  /* slate / olive cells: the shading reads */
    static const double C_UNDER[3] = { 92, 94, 92 }, C_MOUTH[3] = { 22, 23, 25 }, C_LINE[3] = { 215, 215, 208 };
    double p[4][3], n[3], tmp[3];
    for (int i = 0; i < CN_SEG; ++i) {
        const double *col = ((i / CN_SUB) & 1) ? C_B : C_A;
        for (int j = 0; j + 1 < CN_CHORD; ++j) {
            for (int top = 0; top < 2; ++top) {          /* top skin, under skin */
                canopy_point(i, j, top, p[0], n);
                canopy_point(i + 1, j, top, p[1], tmp);
                canopy_point(i + 1, j + 1, top, p[2], tmp);
                canopy_point(i, j + 1, top, p[3], tmp);
                double nv[4][3];
                puff_normal(i, i, top, nv[0]);
                puff_normal(i, i + 1, top, nv[1]);
                puff_normal(i, i + 1, top, nv[2]);
                puff_normal(i, i, top, nv[3]);
                quad4n(m, (const double (*)[3])p, (const double (*)[3])nv, top ? col : C_UNDER);
            }
        }
        for (int e = 0; e < 2; ++e) {                     /* open mouths at the front, closed tail */
            const int j = e ? CN_CHORD - 1 : 0;
            canopy_point(i, j, 1, p[0], tmp);
            canopy_point(i + 1, j, 1, p[1], tmp);
            canopy_point(i + 1, j, 0, p[2], tmp);
            canopy_point(i, j, 0, p[3], tmp);
            const double ne[3] = { 0.0, 0.2, e ? 1.0 : -1.0 };
            quad4(m, p[0], p[1], p[2], p[3], ne, e ? col : C_MOUTH);
        }
    }
    for (int side = 0; side < 2; ++side) {                /* closed wing tips */
        const int i = side ? CN_SEG : 0;
        for (int j = 0; j + 1 < CN_CHORD; ++j) {
            canopy_point(i, j, 1, p[0], tmp);
            canopy_point(i, j + 1, 1, p[1], tmp);
            canopy_point(i, j + 1, 0, p[2], tmp);
            canopy_point(i, j, 0, p[3], tmp);
            const double nt[3] = { side ? 1.0 : -1.0, 0.0, 0.0 };
            quad4(m, p[0], p[1], p[2], p[3], nt, C_A);
        }
    }
    /* Lines: from 4 ribs on each side, front and middle rows, to the riser at that shoulder. */
    static const int k_rib[4] = { 1, 3, 5, 7 };          /* in cells from the tip */
    for (int side = 0; side < 2; ++side)
        for (int r = 0; r < 4; ++r)
            for (int j = 0; j < 2; ++j) {
                const int i = side ? CN_SEG - k_rib[r] * CN_SUB / 2 : k_rib[r] * CN_SUB / 2;
                double a[3];
                canopy_point(i, j, 0, a, tmp);
                const double riser[3] = { side ? 0.20 : -0.20, ACT_CHUTE_ANCHOR_Y + 0.35, -0.02 };
                beam(m, 0, 1, a, riser, 0.018, C_LINE);
            }
    for (int side = 0; side < 2; ++side) {               /* risers: webbing down to the harness */
        const double t0[3] = { side ? 0.20 : -0.20, ACT_CHUTE_ANCHOR_Y + 0.35, -0.02 };
        const double t1[3] = { side ? 0.17 : -0.17, ACT_CHUTE_ANCHOR_Y - 0.05, 0.0 };
        beam(m, 1, 1, t0, t1, 0.03, C_UNDER);
    }
}

static AMesh s_mesh;

int actors_write(const char *path)
{
    static const Lod lods[3] = {
        { 8, 8, 12, 6, 0, 1, 0 },   /* near */
        { 5, 6, 6, 3, 1, 0, 0 },    /* mid:  ~300 */
        { 4, 4, 4, 2, 1, 0, 1 },    /* far:  ~100 */
    };
    static Bytes skel, mesh[3];
    memset(&skel, 0, sizeof skel);
    for (int p = 0; p < ACT_PART_COUNT; ++p) {
        uint8_t *e = bytes_grow(&skel, ACT_BONE_SIZE);
        le_wr16(e + ABN_PIVOT_X, (uint16_t)qa(k_pivot[p][0]));
        le_wr16(e + ABN_PIVOT_Y, (uint16_t)qa(k_pivot[p][1]));
        le_wr16(e + ABN_PIVOT_Z, (uint16_t)qa(k_pivot[p][2]));
        e[ABN_PARENT] = k_parent[p];
        e[ABN_FLAGS] = 0;
    }
    uint32_t nv[3], tris[3];
    for (int l = 0; l < 3; ++l) {
        memset(&s_mesh.vb, 0, sizeof s_mesh.vb);
        memset(&s_mesh.ib, 0, sizeof s_mesh.ib);
        s_mesh.nv = s_mesh.ntri = 0;
        memset(&mesh[l], 0, sizeof mesh[l]);
        soldier(&s_mesh, &lods[l]);
        if (s_mesh.nv > MAXV) { fprintf(stderr, "actors: LOD%d has too many vertices\n", l); return 1; }
        tris[l] = s_mesh.ntri;
        mesh_out(&mesh[l], &s_mesh, &nv[l]);
    }
    static Bytes heli;
    uint32_t heli_nv = 0, heli_tris = 0;
    memset(&s_mesh.vb, 0, sizeof s_mesh.vb);
    memset(&s_mesh.ib, 0, sizeof s_mesh.ib);
    s_mesh.nv = s_mesh.ntri = 0;
    memset(&heli, 0, sizeof heli);
    helicopter(&s_mesh);
    heli_tris = s_mesh.ntri;
    mesh_out(&heli, &s_mesh, &heli_nv);
    static Bytes chute;
    uint32_t chute_nv = 0, chute_tris = 0;
    memset(&s_mesh.vb, 0, sizeof s_mesh.vb);
    memset(&s_mesh.ib, 0, sizeof s_mesh.ib);
    s_mesh.nv = s_mesh.ntri = 0;
    memset(&chute, 0, sizeof chute);
    parachute(&s_mesh);
    chute_tris = s_mesh.ntri;
    mesh_out(&chute, &s_mesh, &chute_nv);
    const OutSection sec[6] = {
        { ACTSEC_SKELETON, ACT_PART_COUNT, ACT_BONE_SIZE, skel.size, skel.p },
        { ACTSEC_SOLDIER_L0, nv[0], MAP_VERTEX_STRIDE, mesh[0].size, mesh[0].p },
        { ACTSEC_SOLDIER_L1, nv[1], MAP_VERTEX_STRIDE, mesh[1].size, mesh[1].p },
        { ACTSEC_SOLDIER_L2, nv[2], MAP_VERTEX_STRIDE, mesh[2].size, mesh[2].p },
        { ACTSEC_HELI, heli_nv, MAP_VERTEX_STRIDE, heli.size, heli.p },
        { ACTSEC_CHUTE, chute_nv, MAP_VERTEX_STRIDE, chute.size, chute.p },
    };
    uint32_t crc = 0, size = 0;
    const int r = mapfile_write(ACTORSFILE_MAGIC, ACTORSFILE_VERSION, 0, sec, 6, path, &crc, &size);
    if (r) { fprintf(stderr, "actors write failed (%d): %s\n", r, path); return 1; }
    printf("ACTORS %s size=%u crc32=%08X soldier_tris=%u/%u/%u verts=%u/%u/%u heli_tris=%u chute_tris=%u\n", path, size, crc,
           tris[0], tris[1], tris[2], nv[0], nv[1], nv[2], heli_tris, chute_tris);
    return 0;
}
