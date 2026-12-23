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
static const double C_JACKET[3] = { 141, 148, 98 }, C_TROUSER[3] = { 102, 100, 82 }, C_BOOT[3] = { 51, 46, 43 };
static const double C_SKIN[3] = { 211, 152, 113 }, C_HAIR[3] = { 42, 32, 28 }, C_GLOVE[3] = { 46, 44, 40 };
static const double C_WEB[3] = { 49, 52, 48 }, C_EDGE[3] = { 143, 131, 102 }, C_OCHRE[3] = { 246, 156, 53 };
static const double C_BEARD[3] = { 83, 57, 43 };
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
    if (y > 1.706 || (z > 0.022 && y > 1.630) || (ax > 0.066 && y > 1.651)) { memcpy(rgb, C_HAIR, sizeof C_HAIR); return; }
    if (z > 0.030 && y > 1.595) { rgb[0]=104; rgb[1]=78; rgb[2]=61; return; }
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
    if (part == ACT_HEAD && base == C_BEARD && p[2] > -0.012)
        memcpy(rgb, C_SKIN, sizeof C_SKIN); /* taper the beard before the nape */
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
        if (part <= ACT_RIFLE && (base == C_GEAR || is_cloth(base) || base == C_SKIN))
            s += 0.115 + 0.16 * fabs(n[0]) * fabs(n[0]);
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

/* Sewn-on detail: a strip following the outside of the garment, with no
 * hidden bottom or side faces. Positive z faces the chase camera. */
static void tape(AMesh *m, int part, double x0, double y0, double z0,
                 double x1, double y1, double z1, double width, const double *rgb)
{
    const double dx = x1-x0, dy = y1-y0, k = 0.5*width/sqrt(dx*dx+dy*dy);
    const double n[3] = {0, 0.32, z0 > 0 ? 1 : -1};
    const double p[4][3] = {
        {x0-dy*k,y0+dx*k,z0}, {x0+dy*k,y0-dx*k,z0},
        {x1-dy*k,y1+dx*k,z1}, {x1+dy*k,y1-dx*k,z1}
    };
    const uint32_t a = m->nv;
    for (int i = 0; i < 4; ++i) vtx(m, part, p[i], n, rgb);
    tri(m,a,a+1,a+2); tri(m,a+1,a+2,a+3);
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
        { 1.45, 0, 0.0, 0.196, 0.112, 2.4, C_JACKET }, { 1.50, 0, 0.005, 0.125, 0.082, 2.2, C_JACKET },
    };
    tube(m, ACT_CHEST, tor, 5, L->torso, 0, 1, co);
    /* Neck + head (face painted in head_colour). */
    const Ring neck[] = { { 1.47, 0, 0.005, 0.050, 0.050, 2.0, C_SKIN }, { 1.57, 0, 0.0, 0.046, 0.048, 2.0, C_SKIN } };
    if (!L->far) tube(m, ACT_HEAD, neck, 2, L->limb > 4 ? 6 : 4, 0, 0, 0);
    const double hc[3] = { 0.0, 1.640, 0.0 }, hr[3] = { 0.084, 0.112, 0.100 };
    if (!L->detail) ellipsoid(m, ACT_HEAD, hc, hr, L->head_seg, L->head_rings, 0.0, 3.14159265358979, C_SKIN, 0.0);
    if (L->detail) {
        static const double lens[3] = { 26, 42, 51 }, sky[3] = { 121, 164, 174 };
        const Ring face[] = {
            {1.535,0,-0.035,0.041,0.054,2.8,C_BEARD}, {1.568,0,-0.018,0.064,0.076,2.8,C_BEARD},
            {1.606,0,0,0.075,0.095,2.6,C_SKIN}, {1.652,0,0,0.081,0.098,2.35,C_SKIN},
            {1.694,0,0.002,0.080,0.097,2.4,C_SKIN}, {1.702,0,0.001,0.084,0.100,2.5,C_HAIR},
            {1.735,0,-0.004,0.071,0.084,2.5,C_HAIR}, {1.748,-0.008,-0.009,0.048,0.058,2.4,C_HAIR}
        };
        tube(m, ACT_HEAD, face, 8, 10, 1, 1, 0);
        const double nc[3] = { 0.0, 1.622, -0.098 }, nr[3] = { 0.014, 0.026, 0.020 };
        ellipsoid(m, ACT_HEAD, nc, nr, 4, 2, 0.0, 3.14159265358979, C_SKIN, 0.0);           /* nose */
        /* Face features as geometry (vertex colours alone were too coarse to show them). */
        for (int sd = -1; sd <= 1; sd += 2) {
            tape(m,ACT_HEAD,sd*0.005,1.651,-0.108,sd*0.065,1.654,-0.082,0.031,lens);
            tape(m,ACT_HEAD,sd*0.009,1.661,-0.110,sd*0.062,1.664,-0.085,0.006,sky);
            tape(m,ACT_HEAD,sd*0.065,1.658,-0.082,sd*0.089,1.650,0.007,0.012,lens);
            const double ac[3] = { sd * 0.086, 1.640, 0.006 }, ar[3] = { 0.012, 0.026, 0.018 };
            ellipsoid(m, ACT_HEAD, ac, ar, 4, 2, 0.0, 3.14159265358979, C_SKIN, 0.0);        /* ear */
        }
        tape(m,ACT_HEAD,-0.012,1.659,-0.111,0.012,1.659,-0.111,0.009,C_WEB);
        tape(m,ACT_HEAD,-0.022,1.588,-0.096,0.022,1.588,-0.096,0.006,C_BEARD);
    }
    /* Helmet: dome down to the brow, with a rim. */
    const double kc[3] = { 0.0, 1.668, 0.008 }, kr[3] = { 0.112, 0.100, 0.124 };
    if (!L->detail) ellipsoid(m, ACT_HELMET, kc, kr, L->head_seg, L->far ? 1 : 2, 0.0, 1.66, C_GEAR, 0.0);
    if (L->detail) {
        static const double rubber[3] = { 79, 79, 79 };
        const Ring shell[] = { { 1.672,0,0.003,0.119,0.136,2.4,rubber }, { 1.686,0,0.003,0.118,0.134,2.4,rubber },
                               { 1.692,0,0.003,0.116,0.132,2.4,C_GEAR }, { 1.737,0,0.003,0.103,0.117,2.3,C_GEAR },
                               { 1.768,0,0.003,0.077,0.086,2.2,C_GEAR }, { 1.779,0,0.003,0.041,0.050,2.0,C_GEAR } };
        tube(m, ACT_HELMET, shell, 6, 8, 0, 1, 0);
        for (int sd = -1; sd <= 1; sd += 2)
            box(m,ACT_HELMET,sd*0.097-0.018,1.611,-0.032,sd*0.097+0.018,1.685,0.056,rubber);
        box(m,ACT_HELMET,-0.031,1.679,-0.134,0.031,1.728,-0.103,rubber);
        tape(m,ACT_HELMET,-0.018,1.704,-0.136,0.018,1.704,-0.136,0.010,C_GEAR);
        tape(m,ACT_HELMET,-0.038,1.703,0.126,0.038,1.703,0.126,0.019,rubber);
        tape(m,ACT_HELMET,-0.022,1.703,0.128,0.022,1.703,0.128,0.010,C_GEAR);
    }
    /* Vest over the torso (tinted per level), pouches at the front. */
    const Ring vest[] = {
        { 1.08, 0, 0.0, 0.170, 0.124, 2.5, C_GEAR }, { 1.32, 0, -0.005, 0.194, 0.134, 2.5, C_GEAR },
        { 1.43, 0, 0.0, 0.178, 0.122, 2.3, C_GEAR },
    };
    if (!L->far) tube(m, ACT_VEST, vest, 3, L->torso, co, 1, co);
    if (L->detail)
        for (int i = -1; i <= 1; i += 2)
            box(m, ACT_VEST, i * 0.06 - 0.035, 1.10, -0.158, i * 0.06 + 0.035, 1.21, -0.128, C_GEAR);
    /* Backpack (user, second redo: "the bag looks bad" - it hung low on the hips as a grey block): a tall pack
     * riding between the shoulder blades, wider at the bottom, a flat top (user: no lump) with a flap, side and
     * front pockets, near-black webbing (compression straps, buckles, shoulder and sternum straps) for contrast and
     * a bedroll strapped under it. Gear is baked grey and tinted per level; the greys keep the contrast. */
    static const double C_GEAR_D[3] = { 194, 194, 194 }, C_STRAP[3] = { 86, 86, 86 }, C_BUCKLE[3] = { 244, 244, 244 };
    const Ring pack[] = {
        { 1.060, 0, 0.236, 0.122, 0.064, 2.6, C_GEAR }, { 1.100, 0, 0.242, 0.154, 0.094, 3.2, C_GEAR },
        { 1.340, 0, 0.238, 0.150, 0.090, 3.2, C_GEAR }, { 1.470, 0, 0.228, 0.134, 0.080, 3.0, C_GEAR },
        { 1.490, 0, 0.222, 0.116, 0.064, 2.6, C_GEAR },
    };
    if (!L->far) tube(m, ACT_PACK, pack, 5, L->torso > 6 ? 8 : 4, 1, 1, co);
    if (L->detail) {
        box(m, ACT_PACK, -0.120, 1.395, 0.316, 0.120, 1.478, 0.330, C_GEAR_D);                     /* lid flap over the front */
        for (int sd = -1; sd <= 1; sd += 2) {
            const Ring sp[] = { { 1.110, sd * 0.158, 0.250, 0.032, 0.056, 2.6, C_GEAR_D },
                                { 1.290, sd * 0.160, 0.250, 0.034, 0.060, 2.6, C_GEAR_D } };
            tube(m, ACT_PACK, sp, 2, 6, 1, 1, 0);                                                  /* side pockets */
            box(m, ACT_PACK, sd * 0.192 - 0.004, 1.230, 0.210, sd * 0.192 + 0.004, 1.250, 0.292, C_STRAP);   /* their straps */
            tape(m,ACT_PACK,sd*0.100,1.105,0.329,sd*0.100,1.454,0.336,0.028,C_STRAP);
            tape(m,ACT_PACK,sd*0.100,1.356,0.342,sd*0.100,1.391,0.342,0.038,C_BUCKLE);
            tape(m,ACT_PACK,sd*0.100,1.369,0.344,sd*0.100,1.380,0.344,0.024,C_STRAP);
            /* shoulder strap: down the back from the pack top, over the shoulder, down the chest */
            box(m, ACT_PACK, sd * 0.098 - 0.020, 1.420, 0.130, sd * 0.098 + 0.020, 1.492, 0.160, C_STRAP);
            box(m, ACT_PACK, sd * 0.098 - 0.020, 1.468, -0.112, sd * 0.098 + 0.020, 1.494, 0.140, C_STRAP);
            box(m, ACT_PACK, sd * 0.098 - 0.018, 1.400, -0.140, sd * 0.098 + 0.018, 1.480, -0.112, C_STRAP);   /* over the collarbone */
            tape(m,ACT_PACK,sd*0.098,1.220,-0.150,sd*0.098,1.420,-0.150,0.036,C_STRAP);
            tape(m,ACT_PACK,sd*0.098,1.210,-0.156,sd*0.098,1.236,-0.156,0.043,C_BUCKLE);
        }
        tape(m,ACT_PACK,-0.098,1.319,-0.154,0.098,1.319,-0.154,0.018,C_STRAP);
        tape(m,ACT_PACK,-0.020,1.319,-0.158,0.020,1.319,-0.158,0.030,C_BUCKLE);
        for (int i = 0; i < 3; ++i)
            tape(m,ACT_PACK,-0.066,1.16+i*0.038,0.353,0.066,1.16+i*0.038,0.353,0.015,C_STRAP);
        tape(m,ACT_PACK,-0.063,1.433,0.335,0.063,1.433,0.335,0.052,C_STRAP);
        for (int sd = -1; sd <= 1; sd += 2)
            tape(m,ACT_PACK,sd*0.044,1.445,0.339,0,1.426,0.339,0.015,C_BUCKLE);
        box(m, ACT_PACK, -0.072, 1.140, 0.326, 0.072, 1.300, 0.350, C_GEAR_D);                     /* front pocket */
        box(m, ACT_PACK, -0.076, 1.270, 0.332, 0.076, 1.306, 0.356, C_STRAP);                      /* its flap */
        const double rc[3] = { 0.0, 1.022, 0.250 }, rr[3] = { 0.176, 0.050, 0.056 };
        ellipsoid(m, ACT_PACK, rc, rr, 8, 2, 0.0, 3.14159265358979, C_BUCKLE, 0.0);                /* bedroll */
        for (int sd = -1; sd <= 1; sd += 2)
            box(m, ACT_PACK, sd * 0.110 - 0.010, 0.966, 0.190, sd * 0.110 + 0.010, 1.078, 0.310, C_STRAP);   /* its straps */
    }
    if (L->detail) {
        /* Collar, backpack straps over the shoulders, belt pouches, radio pouch. */
        const Ring col[] = { { 1.456, 0, 0.004, 0.121, 0.108, 2.4, C_WEB }, { 1.507, 0, 0.004, 0.104, 0.094, 2.4, C_EDGE },
                             { 1.541, 0, 0.004, 0.078, 0.074, 2.2, C_WEB } };
        tube(m, ACT_CHEST, col, 3, 8, 0, 0, 0);
        for (int sd = -1; sd <= 1; sd += 2) {
            /* Shoulder yoke, crossed load straps and brass keepers. */
            box(m,ACT_CHEST,sd*0.121-0.020,1.455,-0.074,sd*0.121+0.020,1.490,0.080,C_WEB);
            tape(m,ACT_CHEST,sd*0.124,1.481,0.077,sd*0.107,1.413,0.110,0.044,C_WEB);
            tape(m,ACT_CHEST,sd*0.107,1.413,0.108,0,1.308,0.126,0.044,C_WEB);
            tape(m,ACT_CHEST,0,1.308,0.126,sd*0.105,1.090,0.103,0.036,C_WEB);
            tape(m,ACT_CHEST,sd*0.109,1.414,0.115,sd*0.094,1.400,0.119,0.047,C_EDGE);
            tape(m,ACT_CHEST,sd*0.075,1.151,0.117,sd*0.084,1.132,0.115,0.039,C_EDGE);
            tape(m,ACT_CHEST,sd*0.118,1.479,-0.094,sd*0.097,1.397,-0.119,0.044,C_WEB);
            tape(m,ACT_CHEST,sd*0.097,1.397,-0.119,sd*0.097,1.280,-0.119,0.040,C_WEB);
            tape(m,ACT_CHEST,sd*0.097,1.280,-0.119,sd*0.117,1.075,-0.082,0.040,C_WEB);
            tape(m,ACT_CHEST,sd*0.097,1.375,-0.122,sd*0.097,1.352,-0.122,0.045,C_EDGE);
            box(m, ACT_PELVIS, sd * 0.150 - 0.030, 0.96, 0.020, sd * 0.150 + 0.030, 1.06, 0.095, C_BELT);    /* pouch */
        }
        tape(m,ACT_CHEST,-0.048,1.311,0.132,0.048,1.311,0.132,0.069,C_WEB);
        for (int sd = -1; sd <= 1; sd += 2)
            tape(m,ACT_CHEST,sd*0.031,1.324,0.135,0,1.304,0.135,0.013,C_OCHRE);
        tape(m,ACT_CHEST,0,1.455,-0.116,0,1.380,-0.126,0.012,C_WEB);
        tape(m,ACT_CHEST,0,1.380,-0.126,0,1.285,-0.124,0.012,C_WEB);
        tape(m,ACT_CHEST,0,1.285,-0.124,0,1.059,-0.100,0.012,C_WEB);
        tape(m,ACT_VEST,-0.066,1.383,-0.139,0.066,1.383,-0.139,0.052,C_STRAP);
        for (int sd = -1; sd <= 1; sd += 2)
            tape(m,ACT_VEST,sd*0.039,1.395,-0.141,0,1.375,-0.141,0.012,C_BUCKLE);
        for (int i = 0; i < 3; ++i) {
            tape(m,ACT_VEST,-0.094,1.24+i*0.044,0.137,0.094,1.24+i*0.044,0.137,0.020,C_STRAP);
            tape(m,ACT_VEST,-0.078,1.24+i*0.044,-0.144,0.078,1.24+i*0.044,-0.144,0.020,C_STRAP);
        }
        box(m, ACT_VEST, -0.150, 1.27, -0.160, -0.085, 1.38, -0.130, C_GEAR);                              /* radio */
        box(m, ACT_VEST, 0.015, 1.10, -0.162, 0.070, 1.20, -0.130, C_GEAR);                                /* middle */
    }
    /* Arms (left = -X): ONE tube from the shoulder through the elbow and wrist to the
     * fingertips. Rings near the shoulder and elbow follow two parts (blended), so a
     * bent elbow curves instead of showing two pipes. The hand is the end of the tube. */
    for (int sd = -1; sd <= 1; sd += 2) {
        const int ua = sd < 0 ? ACT_UARM_L : ACT_UARM_R, fa = sd < 0 ? ACT_FARM_L : ACT_FARM_R;
        Ring arm[12] = {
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
        for (int i = 1; i <= 5; ++i) {
            arm[i].rx *= 1.20; arm[i].rz *= 1.23;
        }
        arm[4].rgb = C_PAD;
        arm[6].rgb = C_WEB;
        for (int i = 7; i <= 10; ++i) arm[i].rgb = C_GLOVE;
        static const int k_arm_full[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 11 };
        static const int k_arm_mid[7] = { 0, 1, 3, 4, 6, 8, 11 };
        static const int k_arm_far[4] = { 1, 4, 6, 11 };
        if (L->far) tube_pick(m, ua, arm, k_arm_far, 4, L->limb, 0, 1);
        else if (L->coarse) tube_pick(m, ua, arm, k_arm_mid, 7, L->limb, 0, 1);
        else tube_pick(m, ua, arm, k_arm_full, 10, L->limb, 0, 1);
        if (L->detail) {   /* thumb */
            const double tc[3] = { sd * 0.214, 0.878, -0.032 }, tr[3] = { 0.011, 0.023, 0.011 };
            ellipsoid(m, fa, tc, tr, 4, 2, 0.0, 3.14159265358979, C_GLOVE, 0.0);
            tape(m,ua,sd*0.207,1.390,0.065,sd*0.210,1.298,0.060,0.065,C_WEB);
            tape(m,ua,sd*0.186,1.383,0.068,sd*0.229,1.383,0.068,0.006,C_EDGE);
            for (int i = 0; i < 2; ++i)
                tape(m,ua,sd*0.188,1.360-i*0.023,0.069,sd*0.229,1.371-i*0.023,0.069,0.012,C_OCHRE);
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

static void v3sub(const double a[3], const double b[3], double o[3]);
static void v3cross(const double a[3], const double b[3], double o[3]);
static void v3norm(double v[3]);
static void rod(AMesh *m, int part, const double p0[3], const double p1[3], double r0, double r1, int sides, int caps, const double *rgb);

/* ---- the helicopter (M20; detailed rework 2026-12-13): a generic twin-door utility transport.
 * Lofted fuselage with a glazed cockpit and open cabin doors, engine cowling with intakes and
 * exhausts, tapered tail boom, swept fin with the tail rotor, stabilisers with end plates and
 * navigation lights, tubular skids, a four-blade main rotor with painted tips. Front = -z. ---- */
typedef struct HSec { double z, cy, rx, rt, rb, e; } HSec;

enum { HR_BODY = 0, HR_GLASS, HR_DARK, HR_BELLY, HR_DOOR };
static double s_loft_deg;   /* angle round the section of the quad being coloured, 0 = +x, 90 = top */

static void hsec_point(const HSec *s, double t, double p[3])
{
    const double c = cos(t), sn = sin(t);
    p[0] = s->rx * spow(c, 2.0 / s->e);
    p[1] = s->cy + (sn >= 0.0 ? s->rt : s->rb) * spow(sn, 2.0 / s->e);
    p[2] = s->z;
}

/* Fuselage-type loft along z. Each quad gets its own four vertices so a region (glass, open
 * door, belly) has crisp edges; normals come from the smooth grid. */
static void loft_z(AMesh *m, int part, const HSec *sec, int ns, int sides,
                   int (*region)(const double c[3], const double n[3]), const double pal[][3])
{
    static double P[24][40][3], N[24][40][3];
    for (int i = 0; i < ns; ++i)
        for (int j = 0; j < sides; ++j) hsec_point(&sec[i], 2.0 * 3.14159265358979 * j / sides, P[i][j]);
    for (int i = 0; i < ns; ++i)
        for (int j = 0; j < sides; ++j) {
            const int ip = i > 0 ? i - 1 : i, in = i < ns - 1 ? i + 1 : i;
            const double *a = P[i][(j + sides - 1) % sides], *b = P[i][(j + 1) % sides];
            double dt[3], dz[3], n[3];
            v3sub(b, a, dt);
            v3sub(P[in][j], P[ip][j], dz);
            v3cross(dt, dz, n);
            /* outward: away from the section centre */
            const double out[3] = { P[i][j][0], P[i][j][1] - sec[i].cy, 0.0 };
            if (n[0] * out[0] + n[1] * out[1] + n[2] * out[2] < 0.0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
            v3norm(n);
            memcpy(N[i][j], n, sizeof n);
        }
    for (int i = 0; i + 1 < ns; ++i)
        for (int j = 0; j < sides; ++j) {
            const int j1 = (j + 1) % sides;
            const double *q[4] = { P[i][j], P[i][j1], P[i + 1][j1], P[i + 1][j] };
            const double *qn[4] = { N[i][j], N[i][j1], N[i + 1][j1], N[i + 1][j] };
            double c[3] = { 0, 0, 0 }, cn[3] = { 0, 0, 0 };
            for (int k = 0; k < 4; ++k)
                for (int d = 0; d < 3; ++d) { c[d] += q[k][d] * 0.25; cn[d] += qn[k][d] * 0.25; }
            v3norm(cn);
            s_loft_deg = 360.0 * (j + 0.5) / sides;
            const double *rgb = pal[region(c, cn)];
            uint32_t v[4];
            for (int k = 0; k < 4; ++k) v[k] = vtx(m, part, q[k], qn[k], rgb);
            tri(m, v[0], v[1], v[2]);
            tri(m, v[0], v[2], v[3]);
        }
    for (int e = 0; e < 2; ++e) {                     /* end caps (fans) */
        const int i = e ? ns - 1 : 0;
        if (sec[i].rx < 0.02) continue;
        const double cen[3] = { 0.0, sec[i].cy, sec[i].z }, nn[3] = { 0.0, 0.0, e ? 1.0 : -1.0 };
        const uint32_t c0 = vtx(m, part, cen, nn, pal[HR_BODY]);
        uint32_t first = 0, prev = 0;
        for (int j = 0; j <= sides; ++j) {
            const uint32_t vv = j < sides ? vtx(m, part, P[i][j], nn, pal[HR_BODY]) : first;
            if (j == 0) first = vv; else tri(m, c0, prev, vv);
            prev = vv;
        }
    }
}

/* Any six-faced solid from eight corners: 0-3 bottom ring, 4-7 the top ring above them. */
static void hexa(AMesh *m, int part, const double P[8][3], const double *rgb)
{
    static const int F[6][4] = { {0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0} };
    double cen[3] = { 0, 0, 0 };
    for (int k = 0; k < 8; ++k)
        for (int d = 0; d < 3; ++d) cen[d] += P[k][d] / 8.0;
    for (int f = 0; f < 6; ++f) {
        double a[3], b[3], n[3], fc[3] = { 0, 0, 0 };
        v3sub(P[F[f][2]], P[F[f][0]], a);
        v3sub(P[F[f][3]], P[F[f][1]], b);
        v3cross(a, b, n);
        for (int k = 0; k < 4; ++k)
            for (int d = 0; d < 3; ++d) fc[d] += P[F[f][k]][d] / 4.0;
        if ((fc[0] - cen[0]) * n[0] + (fc[1] - cen[1]) * n[1] + (fc[2] - cen[2]) * n[2] < 0.0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
        uint32_t v[4];
        for (int k = 0; k < 4; ++k) v[k] = vtx(m, part, P[F[f][k]], n, rgb);
        tri(m, v[0], v[1], v[2]);
        tri(m, v[0], v[2], v[3]);
    }
}

/* Round rod between two points (tubes, struts, pipes, the mast). */
static void rod(AMesh *m, int part, const double p0[3], const double p1[3], double r0, double r1, int sides, int caps, const double *rgb)
{
    double ax[3], u[3], w[3];
    v3sub(p1, p0, ax);
    v3norm(ax);
    const double ref[3] = { fabs(ax[1]) < 0.9 ? 0.0 : 1.0, fabs(ax[1]) < 0.9 ? 1.0 : 0.0, 0.0 };
    v3cross(ax, ref, u); v3norm(u);
    v3cross(ax, u, w); v3norm(w);
    const uint32_t base = m->nv;
    for (int e = 0; e < 2; ++e)
        for (int s = 0; s < sides; ++s) {
            const double t = 2.0 * 3.14159265358979 * s / sides, c = cos(t), sn = sin(t), r = e ? r1 : r0;
            const double *o = e ? p1 : p0;
            const double n[3] = { u[0] * c + w[0] * sn, u[1] * c + w[1] * sn, u[2] * c + w[2] * sn };
            const double p[3] = { o[0] + n[0] * r, o[1] + n[1] * r, o[2] + n[2] * r };
            vtx(m, part, p, n, rgb);
        }
    for (int s = 0; s < sides; ++s) {
        const uint32_t a = base + (uint32_t)s, b = base + (uint32_t)((s + 1) % sides);
        tri(m, a, b, b + (uint32_t)sides);
        tri(m, a, b + (uint32_t)sides, a + (uint32_t)sides);
    }
    if (caps)
        for (int e = 0; e < 2; ++e) {
            const double *o = e ? p1 : p0;
            const double nn[3] = { e ? ax[0] : -ax[0], e ? ax[1] : -ax[1], e ? ax[2] : -ax[2] };
            const uint32_t c0 = vtx(m, part, o, nn, rgb);
            uint32_t first = 0, prev = 0;
            for (int s = 0; s <= sides; ++s) {
                uint32_t vv = first;
                if (s < sides) {
                    const double t = 2.0 * 3.14159265358979 * s / sides, c = cos(t), sn = sin(t), r = e ? r1 : r0;
                    const double p[3] = { o[0] + (u[0] * c + w[0] * sn) * r, o[1] + (u[1] * c + w[1] * sn) * r, o[2] + (u[2] * c + w[2] * sn) * r };
                    vv = vtx(m, part, p, nn, rgb);
                }
                if (s == 0) first = vv; else tri(m, c0, prev, vv);
                prev = vv;
            }
        }
}

static int heli_region(const double c[3], const double n[3])
{
    const double ax = fabs(c[0]);
    const double t = s_loft_deg;
    if (c[2] < -1.70 && c[2] > -3.05 && t > 15.0 && t < 165.0) return HR_GLASS;                    /* bubble cockpit glazing */
    if (c[2] < -2.55 && c[2] > -3.05 && c[1] > 1.18 && c[1] < 1.36 && ax < 0.55) return HR_DARK;  /* anti-glare panel */
    if (c[2] > -1.36 && c[2] < 0.88 && c[1] > 0.80 && c[1] < 1.98 && fabs(n[0]) > 0.6) return HR_DOOR;     /* open cabin door */
    if (c[2] > 1.05 && c[2] < 1.75 && c[1] > 1.35 && c[1] < 1.90 && fabs(n[0]) > 0.6) return HR_GLASS;      /* rear cabin window */
    if (n[1] < -0.55) return HR_BELLY;
    return HR_BODY;
}

static int cowl_region(const double c[3], const double n[3])
{
    if (c[2] < -0.45 && c[2] > -0.85 && fabs(n[0]) > 0.5) return HR_DARK;   /* intake grilles */
    if (c[2] > 1.25 && fabs(n[0]) > 0.45 && c[1] < 2.50) return HR_DARK;    /* exhaust soot */
    (void)n;
    return HR_BODY;
}

static int plain_region(const double c[3], const double n[3]) { (void)c; return n[1] < -0.6 ? HR_BELLY : HR_BODY; }

/* A flat blade/vane: root and tip chords as 4 corners each side of a thin slab. Blade points
 * along (dx, dz) in the rotor plane (main rotor), or along (dy, dz) at x (tail rotor). */
static void main_blade(AMesh *m, double ang, double r0, double r1, double y, double c0, double c1, double th, const double *rgb)
{
    const double dx = cos(ang), dz = sin(ang), px = -dz, pz = dx;
    double P[8][3];
    const double rr[2] = { r0, r1 }, cc[2] = { c0, c1 };
    for (int e = 0; e < 2; ++e)
        for (int s = 0; s < 2; ++s) {
            const double sgn = s ? 1.0 : -1.0, lead = s ? 0.35 : -0.65;   /* thicker leading edge side */
            const double x = dx * rr[e] + px * cc[e] * sgn * 0.5, z = dz * rr[e] + pz * cc[e] * sgn * 0.5;
            const int k = e == 0 ? (s ? 1 : 0) : (s ? 2 : 3);
            (void)lead;
            P[k][0] = x; P[k][1] = y - th * 0.5; P[k][2] = z;
            P[k + 4][0] = x; P[k + 4][1] = y + th * 0.5; P[k + 4][2] = z;
        }
    hexa(m, ACT_HELI_ROTOR, (const double (*)[3])P, rgb);
}

static void tail_blade(AMesh *m, double ang, double r0, double r1, double x0, double x1, double cy, double cz, double c0, double c1, const double *rgb)
{
    const double dy = cos(ang), dz = sin(ang), py = -dz, pz = dy;
    double P[8][3];
    const double rr[2] = { r0, r1 }, cc[2] = { c0, c1 };
    for (int e = 0; e < 2; ++e)
        for (int s = 0; s < 2; ++s) {
            const double sgn = s ? 0.5 : -0.5;
            const int k = e == 0 ? (s ? 1 : 0) : (s ? 2 : 3);
            const double y = cy + dy * rr[e] + py * cc[e] * sgn, z = cz + dz * rr[e] + pz * cc[e] * sgn;
            P[k][0] = x0; P[k][1] = y; P[k][2] = z;
            P[k + 4][0] = x1; P[k + 4][1] = y; P[k + 4][2] = z;
        }
    hexa(m, ACT_HELI_TAIL, (const double (*)[3])P, rgb);
}

static void helicopter(AMesh *m)
{
    static const double PAL[5][3] = {
        { 100, 112, 72 },  /* body: olive drab */
        { 52, 70, 78 },    /* glass */
        { 34, 36, 34 },    /* dark: grilles, anti-glare, soot */
        { 132, 138, 120 }, /* belly: light grey-green */
        { 24, 26, 25 },    /* open door: dark cabin inside */
    };
    static const double C_METAL[3] = { 58, 60, 60 }, C_BLADE[3] = { 40, 42, 42 }, C_TIP[3] = { 196, 168, 52 };
    static const double C_RED[3] = { 210, 40, 34 }, C_GREEN[3] = { 40, 190, 70 }, C_WHITE[3] = { 220, 220, 214 };
    static const double C_SEAT[3] = { 52, 50, 44 };
    s_blend_w = 0.0; s_blend_other = 0;

    static const HSec fus[] = {
        { -3.38, 1.18, 0.02, 0.02, 0.02, 2.0 },
        { -3.30, 1.18, 0.34, 0.30, 0.30, 2.2 },
        { -3.12, 1.20, 0.58, 0.50, 0.46, 2.4 },
        { -2.86, 1.26, 0.76, 0.70, 0.58, 2.8 },
        { -2.55, 1.32, 0.88, 0.84, 0.70, 3.2 },
        { -2.20, 1.37, 0.96, 0.90, 0.78, 3.6 },
        { -1.80, 1.40, 1.00, 0.90, 0.83, 4.0 },
        { -1.36, 1.42, 1.03, 0.88, 0.86, 4.4 },
        { -0.30, 1.42, 1.04, 0.87, 0.86, 4.6 },
        {  0.88, 1.42, 1.04, 0.86, 0.86, 4.6 },
        {  1.40, 1.48, 0.96, 0.80, 0.70, 4.2 },
        {  1.90, 1.60, 0.78, 0.68, 0.48, 3.4 },
        {  2.40, 1.72, 0.56, 0.52, 0.34, 2.8 },
        {  2.85, 1.80, 0.40, 0.38, 0.26, 2.4 },
    };
    loft_z(m, ACT_HELI_BODY, fus, (int)(sizeof fus / sizeof fus[0]), 24, heli_region, PAL);
    for (int i = 1; i < 6; ++i) {                     /* windscreen centre frame */
        double a[3], b[3];
        hsec_point(&fus[i], 3.14159265358979 * 0.5, a);
        hsec_point(&fus[i + 1], 3.14159265358979 * 0.5, b);
        a[1] += 0.015; b[1] += 0.015;
        rod(m, ACT_HELI_BODY, a, b, 0.035, 0.035, 4, 0, PAL[HR_BODY]);
    }

    static const HSec cowl[] = {
        { -1.10, 2.26, 0.10, 0.06, 0.04, 2.4 },
        { -0.95, 2.32, 0.46, 0.20, 0.10, 2.8 },
        { -0.60, 2.36, 0.58, 0.30, 0.12, 3.2 },
        {  0.60, 2.38, 0.60, 0.33, 0.14, 3.4 },
        {  1.25, 2.34, 0.52, 0.28, 0.12, 3.0 },
        {  1.80, 2.24, 0.30, 0.16, 0.08, 2.6 },
        {  2.05, 2.16, 0.06, 0.04, 0.04, 2.4 },
    };
    loft_z(m, ACT_HELI_BODY, cowl, (int)(sizeof cowl / sizeof cowl[0]), 14, cowl_region, PAL);

    static const HSec boom[] = {
        { 2.40, 1.76, 0.44, 0.44, 0.44, 2.0 },
        { 3.60, 1.84, 0.34, 0.34, 0.34, 2.0 },
        { 5.00, 1.94, 0.25, 0.25, 0.25, 2.0 },
        { 6.40, 2.04, 0.19, 0.19, 0.19, 2.0 },
        { 7.40, 2.12, 0.15, 0.15, 0.15, 2.0 },
        { 7.55, 2.13, 0.08, 0.08, 0.08, 2.0 },
    };
    loft_z(m, ACT_HELI_BODY, boom, (int)(sizeof boom / sizeof boom[0]), 10, plain_region, PAL);

    for (int sd = -1; sd <= 1; sd += 2) {
        /* exhaust pipes, angled out and back */
        const double e0[3] = { sd * 0.40, 2.48, 1.10 }, e1[3] = { sd * 0.62, 2.56, 1.62 };
        rod(m, ACT_HELI_BODY, e0, e1, 0.13, 0.12, 8, 1, PAL[HR_DARK]);
        /* skids with upturned toes, cross tubes arching to the belly */
        const double s0[3] = { sd * 1.10, 0.10, 1.70 }, s1[3] = { sd * 1.10, 0.10, -2.20 }, s2[3] = { sd * 1.10, 0.34, -2.62 };
        rod(m, ACT_HELI_BODY, s0, s1, 0.065, 0.065, 8, 1, C_METAL);
        rod(m, ACT_HELI_BODY, s1, s2, 0.065, 0.055, 8, 1, C_METAL);
        for (int k = 0; k < 2; ++k) {
            const double z = k ? 0.70 : -1.30;
            const double a0[3] = { sd * 1.10, 0.10, z }, a1[3] = { sd * 0.98, 0.42, z }, a2[3] = { sd * 0.62, 0.62, z };
            rod(m, ACT_HELI_BODY, a0, a1, 0.06, 0.06, 6, 0, C_METAL);
            rod(m, ACT_HELI_BODY, a1, a2, 0.06, 0.06, 6, 0, C_METAL);
        }
        /* boarding step under the door, door rail above it */
        box(m, ACT_HELI_BODY, sd > 0 ? 0.98 : -1.18, 0.44, -1.05, sd > 0 ? 1.18 : -0.98, 0.49, 0.55, C_METAL);
        box(m, ACT_HELI_BODY, sd > 0 ? 1.00 : -1.05, 1.98, -1.50, sd > 0 ? 1.05 : -1.00, 2.04, 1.30, PAL[HR_DARK]);
        /* pitot tubes on the nose */
        const double t0[3] = { sd * 0.22, 1.55, -3.05 }, t1[3] = { sd * 0.22, 1.55, -3.55 };
        rod(m, ACT_HELI_BODY, t0, t1, 0.018, 0.012, 4, 0, C_METAL);
        /* seats seen through the open door */
        box(m, ACT_HELI_BODY, sd > 0 ? 0.30 : -0.90, 0.85, 0.20, sd > 0 ? 0.90 : -0.30, 1.30, 0.70, C_SEAT);
        /* horizontal stabiliser (tapered) with end plates and navigation lights */
        {
            double P[8][3] = {
                { sd * 0.15, 2.00, 5.55 }, { sd * 1.10, 2.00, 5.85 }, { sd * 1.10, 2.00, 6.20 }, { sd * 0.15, 2.00, 6.15 },
                { sd * 0.15, 2.08, 5.55 }, { sd * 1.10, 2.06, 5.85 }, { sd * 1.10, 2.06, 6.20 }, { sd * 0.15, 2.08, 6.15 },
            };
            hexa(m, ACT_HELI_BODY, (const double (*)[3])P, PAL[HR_BODY]);
            box(m, ACT_HELI_BODY, sd > 0 ? 1.08 : -1.14, 1.86, 5.82, sd > 0 ? 1.14 : -1.08, 2.32, 6.24, PAL[HR_BODY]);
            box(m, ACT_HELI_BODY, sd > 0 ? 1.13 : -1.17, 2.02, 5.80, sd > 0 ? 1.17 : -1.13, 2.10, 5.90, sd > 0 ? C_GREEN : C_RED);
        }
    }
    /* swept vertical fin and the small ventral fin with its tail skid */
    {
        const double P[8][3] = {
            { -0.06, 2.00, 6.55 }, { 0.06, 2.00, 6.55 }, { 0.06, 2.00, 7.50 }, { -0.06, 2.00, 7.50 },
            { -0.04, 3.30, 7.25 }, { 0.04, 3.30, 7.25 }, { 0.04, 3.30, 7.72 }, { -0.04, 3.30, 7.72 },
        };
        hexa(m, ACT_HELI_BODY, P, PAL[HR_BODY]);
        const double Q[8][3] = {
            { -0.04, 1.45, 7.25 }, { 0.04, 1.45, 7.25 }, { 0.04, 1.45, 7.48 }, { -0.04, 1.45, 7.48 },
            { -0.05, 2.06, 6.90 }, { 0.05, 2.06, 6.90 }, { 0.05, 2.06, 7.45 }, { -0.05, 2.06, 7.45 },
        };
        hexa(m, ACT_HELI_BODY, Q, PAL[HR_BODY]);
        const double k0[3] = { 0.0, 1.50, 7.30 }, k1[3] = { 0.0, 1.30, 7.55 };
        rod(m, ACT_HELI_BODY, k0, k1, 0.03, 0.03, 4, 0, C_METAL);
        box(m, ACT_HELI_BODY, -0.05, 3.30, 7.38, 0.05, 3.40, 7.56, C_RED);     /* anti-collision light */
        box(m, ACT_HELI_BODY, -0.04, 2.08, 7.55, 0.04, 2.16, 7.62, C_WHITE);   /* tail light */
    }
    /* belly anti-collision light and antennas */
    box(m, ACT_HELI_BODY, -0.07, 0.50, 0.95, 0.07, 0.58, 1.10, C_RED);
    {
        const double a0[3] = { 0.0, 2.24, 1.95 }, a1[3] = { 0.0, 2.62, 2.25 };
        rod(m, ACT_HELI_BODY, a0, a1, 0.02, 0.012, 4, 0, PAL[HR_DARK]);
        const double b0[3] = { 0.30, 0.60, -0.80 }, b1[3] = { 0.30, 0.30, -0.65 };
        rod(m, ACT_HELI_BODY, b0, b1, 0.015, 0.012, 4, 0, PAL[HR_DARK]);
    }
    /* mast and swashplate (body), rotor hub, pitch links and four blades with painted tips */
    {
        const double m0[3] = { 0.0, 2.60, 0.0 }, m1[3] = { 0.0, 3.02, 0.0 };
        rod(m, ACT_HELI_BODY, m0, m1, 0.12, 0.10, 10, 0, C_METAL);
        const double w0[3] = { 0.0, 2.74, 0.0 }, w1[3] = { 0.0, 2.80, 0.0 };
        rod(m, ACT_HELI_BODY, w0, w1, 0.26, 0.26, 12, 1, C_METAL);
        const double h0[3] = { 0.0, 3.00, 0.0 }, h1[3] = { 0.0, 3.16, 0.0 };
        rod(m, ACT_HELI_ROTOR, h0, h1, 0.30, 0.26, 12, 1, C_METAL);
        const double c0[3] = { 0.0, 3.16, 0.0 }, c1[3] = { 0.0, 3.30, 0.0 };
        rod(m, ACT_HELI_ROTOR, c0, c1, 0.10, 0.06, 8, 1, C_METAL);
        for (int b = 0; b < 4; ++b) {
            const double ang = b * 3.14159265358979 * 0.5 + 0.3;
            const double l0[3] = { cos(ang) * 0.22, 2.80, sin(ang) * 0.22 }, l1[3] = { cos(ang) * 0.30, 3.08, sin(ang) * 0.30 };
            rod(m, ACT_HELI_ROTOR, l0, l1, 0.02, 0.02, 4, 0, C_METAL);
            main_blade(m, ang, 0.24, 1.00, 3.08, 0.22, 0.30, 0.08, C_METAL);     /* grip */
            main_blade(m, ang, 1.00, 5.30, 3.10, 0.34, 0.30, 0.05, C_BLADE);
            main_blade(m, ang, 5.30, 5.70, 3.10, 0.30, 0.28, 0.05, C_TIP);
        }
    }
    /* tail rotor on the right of the fin: hub and four blades with tips */
    {
        const double h0[3] = { 0.04, ACT_HELI_TAIL_Y, ACT_HELI_TAIL_Z }, h1[3] = { 0.30, ACT_HELI_TAIL_Y, ACT_HELI_TAIL_Z };
        rod(m, ACT_HELI_TAIL, h0, h1, 0.07, 0.05, 8, 1, C_METAL);
        for (int b = 0; b < 4; ++b) {
            const double ang = b * 3.14159265358979 * 0.5;
            tail_blade(m, ang, 0.06, 0.62, 0.22, 0.25, ACT_HELI_TAIL_Y, ACT_HELI_TAIL_Z, 0.14, 0.12, C_BLADE);
            tail_blade(m, ang, 0.62, 0.78, 0.22, 0.25, ACT_HELI_TAIL_Y, ACT_HELI_TAIL_Z, 0.12, 0.11, C_TIP);
        }
    }
}

/* ---- the parachute (M21; ram-air rework after M31): canopy, cascaded lines, risers and a
 * slider, one mesh drawn two-sided. Part 0 = the canopy and the upper line ends, part 1 = the
 * risers and lower line ends on the harness (they follow the body). Points part-way down the lines
 * blend between the two (vertex alpha, P1 shader), so the lines stay straight while it deploys. ---- */
#define CN_CELLS     9        /* cells across the span */
#define CN_SUB       3        /* span quads per cell: round cell tops between the ribs */
#define CN_TOP       6        /* top-skin chord stations, nose -> trailing edge */
#define CN_BOT       3        /* bottom-skin chord stations, mouth lip -> trailing edge */
#define CN_A_DEG     62.0     /* arc half angle (anhedral: the tips curl well down) */
#define CN_RX        4.7      /* arc radii (ellipse, metres) about a centre near the risers */
#define CN_RY        4.3
#define CN_YC        1.75
#define CN_CHORD     3.3      /* centre chord */
#define CN_TAPER     0.28     /* tip chord = (1 - taper) * centre chord */
#define CN_LE_Z      (-1.55)  /* leading edge at the centre (forward = -z) */
#define CN_SWEEP     0.30     /* the leading edge sweeps back this far at the tips */
#define CN_THICK     0.17     /* airfoil thickness / chord */
#define CN_TRIM_DEG  6.0      /* nose-down trim */
#define CN_PUFF_TOP  0.15     /* cell bulge between the ribs, metres (top skin) */
#define CN_PUFF_BOT  0.06     /* ... and under the canopy */
#define CN_PUFF_TILT 1.6      /* the bulge's tilt is exaggerated in the normals: ribs read at a distance */
static const double k_cn_top_u[CN_TOP] = { 0.0, 0.05, 0.16, 0.36, 0.62, 1.0 };
static const double k_cn_top_pk[CN_TOP] = { 0.55, 0.85, 1.0, 1.0, 0.70, 0.0 };
static const double k_cn_bot_u[CN_BOT] = { 0.12, 0.45, 1.0 };
static const double k_cn_bot_pk[CN_BOT] = { 0.70, 0.80, 0.0 };
/* Fixed model-space light: the soldier's (vtx), so canopy and body agree. */
static const double k_cn_light[3] = { -0.35, 0.88, 0.18 };

/* Palette: sand and olive cells, signal-orange tip cells (contrast against sky and ground). */
static const double C_CN_SAND[3] = { 178, 160, 114 }, C_CN_OLIVE[3] = { 76, 88, 56 }, C_CN_TIP[3] = { 206, 96, 40 };
static const double C_CN_MOUTH[3] = { 26, 24, 22 }, C_CN_LINE[3] = { 70, 67, 60 }, C_CN_RISER[3] = { 46, 48, 42 };

static const double *cn_cell_rgb(int k)
{
    if (k == 0 || k == CN_CELLS - 1) return C_CN_TIP;
    return (k & 1) ? C_CN_SAND : C_CN_OLIVE;
}

/* NACA four-digit half thickness per unit chord (closed trailing edge): a round nose, a thin tail. */
static double cn_yt(double u)
{
    if (u <= 0.0) return 0.0;
    return 5.0 * CN_THICK * (0.2969 * sqrt(u) - 0.1260 * u - 0.3516 * u * u + 0.2843 * u * u * u - 0.1036 * u * u * u * u);
}

/* Canopy surface: cell k, position t (0..1) across it, chord station u (0 = nose), top or bottom
 * skin, bulge weight pk (0 = on the rib line). nr = the arc's outward normal there. */
static void cn_point(int k, double t, double u, int top, double pk, double out[3], double nr[3])
{
    const double PI = 3.14159265358979;
    const double s = -1.0 + 2.0 * ((double)k + t) / (double)CN_CELLS, as = fabs(s);
    const double a = CN_A_DEG * PI / 180.0 * (0.80 * s + 0.20 * s * s * s);   /* flatter middle, curled tips */
    double nx = CN_RY * sin(a), ny = CN_RX * cos(a);
    const double nl = sqrt(nx * nx + ny * ny);
    nx /= nl; ny /= nl;
    const double c = CN_CHORD * (1.0 - CN_TAPER * as * as * as);
    const double curl = u > 0.7 ? (u - 0.7) / 0.3 : 0.0;                      /* slight brake at the tail */
    double h = tan(CN_TRIM_DEG * PI / 180.0) * (u - 0.45) * c - 0.05 * c * curl * curl;
    h += top ? 1.2 * cn_yt(u) * c : -0.8 * cn_yt(u) * c;
    h += (top ? CN_PUFF_TOP : -CN_PUFF_BOT) * pk * sin(PI * t);
    out[0] = CN_RX * sin(a) + h * nx;
    out[1] = CN_YC + CN_RY * cos(a) + h * ny;
    out[2] = CN_LE_Z + CN_SWEEP * as * as * as + u * c;
    nr[0] = nx; nr[1] = ny; nr[2] = 0.0;
}

static void v3sub(const double a[3], const double b[3], double o[3]) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }
static void v3cross(const double a[3], const double b[3], double o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
}
static void v3norm(double v[3])
{
    const double l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

/* Surface normal by finite differences, the bulge's tilt exaggerated (CN_PUFF_TILT). */
static void cn_normal(int k, double t, double u, int top, double pk, double n[3])
{
    double res[2][3];
    for (int pass = 0; pass < 2; ++pass) {
        const double w = pass ? pk : 0.0;
        double pu0[3], pu1[3], pt0[3], pt1[3], nr[3], du[3], dt[3];
        const double u0 = u - 0.01 < 0.0 ? 0.0 : u - 0.01, u1 = u + 0.01 > 1.0 ? 1.0 : u + 0.01;
        cn_point(k, t, u0, top, w, pu0, nr);
        cn_point(k, t, u1, top, w, pu1, nr);
        cn_point(k, t - 0.01, u, top, w, pt0, nr);
        cn_point(k, t + 0.01, u, top, w, pt1, nr);
        v3sub(pu1, pu0, du);
        v3sub(pt1, pt0, dt);
        v3cross(dt, du, res[pass]);
        v3norm(res[pass]);
        const double out = top ? 1.0 : -1.0;
        if ((res[pass][0] * nr[0] + res[pass][1] * nr[1]) * out < 0.0) { res[pass][0] = -res[pass][0]; res[pass][1] = -res[pass][1]; res[pass][2] = -res[pass][2]; }
    }
    for (int i = 0; i < 3; ++i) n[i] = res[0][i] + CN_PUFF_TILT * (res[1][i] - res[0][i]);
    v3norm(n);
}

/* Vertex with an explicit (already lit) colour; part follows the line blend b (0 = canopy, 1 = body). */
static uint32_t cn_vtx(AMesh *m, double b, const double p[3], const double n[3], const double rgb[3], double s)
{
    const int part = b >= 0.999 ? 1 : 0;
    const double col[3] = { rgb[0] * s, rgb[1] * s, rgb[2] * s };
    s_blend_other = 1;
    s_blend_w = part ? 0.0 : b;
    uint8_t *v = bytes_grow(&m->vb, MAP_VERTEX_STRIDE);
    le_wr16(v + 0, (uint16_t)qa(p[0]));
    le_wr16(v + 2, (uint16_t)qa(p[1]));
    le_wr16(v + 4, (uint16_t)qa(p[2]));
    le_wr16(v + 6, (uint16_t)part);
    v[8] = c8a(col[0]); v[9] = c8a(col[1]); v[10] = c8a(col[2]);
    {
        int wq = (int)(s_blend_w * 15.0 + 0.5);
        wq = wq < 0 ? 0 : (wq > 15 ? 15 : wq);
        v[11] = (uint8_t)(wq ? ((s_blend_other & 15) << 4) | wq : 0);
    }
    s_blend_other = 0;
    s_blend_w = 0.0;
    memcpy(m->p[m->nv], p, sizeof m->p[0]);
    memcpy(m->n[m->nv], n, sizeof m->n[0]);
    return m->nv++;
}

/* Fabric lighting: the soldier's light, ribs darker (the cells puff between them), the underside
 * dimmer and lit through the cloth, the open cell mouths dark inside. */
static double cn_shade(const double n[3], double t, int kind)
{
    const double PI = 3.14159265358979;
    const double ll = sqrt(k_cn_light[0] * k_cn_light[0] + k_cn_light[1] * k_cn_light[1] + k_cn_light[2] * k_cn_light[2]);
    const double d = (n[0] * k_cn_light[0] + n[1] * k_cn_light[1] + n[2] * k_cn_light[2]) / ll;
    const double rib = sin(PI * (t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t)));
    if (kind == 1) {                                                  /* top skin, tips */
        const double fill = -(n[0] * k_cn_light[0] + n[2] * k_cn_light[2]) / ll;
        double s = 0.46 + 0.60 * (d > 0.0 ? d : 0.0) + 0.10 * (fill > 0.0 ? fill : 0.0) + 0.06 * n[1];
        return s * (0.76 + 0.24 * rib);
    }
    if (kind == 0) {                                                  /* underside */
        const double tr = -d > 0.0 ? -d : 0.0;
        return (0.34 + 0.22 * tr + 0.10 * (d > 0.0 ? d : 0.0)) * (0.80 + 0.20 * rib);
    }
    return 0.9;                                                       /* mouths, lines */
}

static void cn_quad(AMesh *m, const double p[4][3], const double n[4][3], const double t[4], const double rgb[3], int kind)
{
    uint32_t v[4];
    for (int i = 0; i < 4; ++i) v[i] = cn_vtx(m, 0.0, p[i], n[i], rgb, cn_shade(n[i], t[i], kind));
    tri(m, v[0], v[1], v[2]);
    tri(m, v[0], v[2], v[3]);
}

/* A thin line p0 -> p1: two crossed quads (drawn two-sided). b0 / b1: how much each end follows
 * the body (part 1) rather than the canopy (part 0). */
static void cord(AMesh *m, const double p0[3], double b0, const double p1[3], double b1, double w, const double rgb[3])
{
    double d[3], a1[3], a2[3];
    const double up[3] = { 0.0, 1.0, 0.0 }, side[3] = { 1.0, 0.0, 0.0 };
    v3sub(p1, p0, d);
    v3norm(d);
    v3cross(d, up, a1);
    if (a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2] < 0.04) v3cross(d, side, a1);
    v3norm(a1);
    v3cross(d, a1, a2);
    v3norm(a2);
    for (int k = 0; k < 2; ++k) {
        const double *o = k ? a2 : a1, *n = k ? a1 : a2;
        const double q[4][3] = { { p0[0] - o[0] * w, p0[1] - o[1] * w, p0[2] - o[2] * w },
                                 { p0[0] + o[0] * w, p0[1] + o[1] * w, p0[2] + o[2] * w },
                                 { p1[0] + o[0] * w, p1[1] + o[1] * w, p1[2] + o[2] * w },
                                 { p1[0] - o[0] * w, p1[1] - o[1] * w, p1[2] - o[2] * w } };
        uint32_t v[4];
        for (int j = 0; j < 4; ++j) v[j] = cn_vtx(m, j < 2 ? b0 : b1, q[j], n, rgb, 1.0);
        tri(m, v[0], v[1], v[2]);
        tri(m, v[0], v[2], v[3]);
    }
}

/* Point on the underside at rib r (0..CN_CELLS), chord station u: where a line attaches. */
static void cn_rib_point(int r, double u, double out[3])
{
    double nr[3];
    if (r < CN_CELLS) cn_point(r, 0.0, u, 0, 0.0, out, nr);
    else cn_point(CN_CELLS - 1, 1.0, u, 0, 0.0, out, nr);
}

static void cn_lerp(const double a[3], const double b[3], double f, double o[3])
{
    for (int i = 0; i < 3; ++i) o[i] = a[i] + (b[i] - a[i]) * f;
}

static void parachute(AMesh *m)
{
    double p[4][3], n[4][3], nr[3];
    /* Skins: CN_SUB quads per cell across the span, top and bottom along the chord. */
    for (int k = 0; k < CN_CELLS; ++k) {
        const double *col = cn_cell_rgb(k);
        const double under[3] = { col[0] * 0.80 + 18.0, col[1] * 0.80 + 18.0, col[2] * 0.80 + 18.0 };
        for (int sb = 0; sb < CN_SUB; ++sb) {
            const double t0 = (double)sb / CN_SUB, t1 = (double)(sb + 1) / CN_SUB;
            const double tt[4] = { t0, t1, t1, t0 };
            for (int j = 0; j + 1 < CN_TOP; ++j) {
                const double u[2] = { k_cn_top_u[j], k_cn_top_u[j + 1] }, pk[2] = { k_cn_top_pk[j], k_cn_top_pk[j + 1] };
                for (int c = 0; c < 4; ++c) {
                    const int uj = (c == 2 || c == 3);
                    cn_point(k, tt[c], u[uj], 1, pk[uj], p[c], nr);
                    cn_normal(k, tt[c], u[uj], 1, pk[uj], n[c]);
                }
                cn_quad(m, (const double (*)[3])p, (const double (*)[3])n, tt, col, 1);
            }
            for (int j = 0; j + 1 < CN_BOT; ++j) {
                const double u[2] = { k_cn_bot_u[j], k_cn_bot_u[j + 1] }, pk[2] = { k_cn_bot_pk[j], k_cn_bot_pk[j + 1] };
                for (int c = 0; c < 4; ++c) {
                    const int uj = (c == 2 || c == 3);
                    cn_point(k, tt[c], u[uj], 0, pk[uj], p[c], nr);
                    cn_normal(k, tt[c], u[uj], 0, pk[uj], n[c]);
                }
                cn_quad(m, (const double (*)[3])p, (const double (*)[3])n, tt, under, 0);
            }
            /* Open cell mouth: from the nose down to the bottom lip, dark inside. */
            for (int c = 0; c < 4; ++c) {
                const int lip = (c == 2 || c == 3);
                if (lip) cn_point(k, tt[c], k_cn_bot_u[0], 0, k_cn_bot_pk[0], p[c], nr);
                else cn_point(k, tt[c], k_cn_top_u[0], 1, k_cn_top_pk[0], p[c], nr);
                n[c][0] = nr[0] * 0.3; n[c][1] = nr[1] * 0.3 - 0.2; n[c][2] = -1.0;
            }
            cn_quad(m, (const double (*)[3])p, (const double (*)[3])n, tt, C_CN_MOUTH, 2);
        }
    }
    /* Closed tip ribs (the airfoil section) and a small stabiliser panel under each tip. */
    for (int side = 0; side < 2; ++side) {
        const int k = side ? CN_CELLS - 1 : 0;
        const double t = side ? 1.0 : 0.0, sg = side ? 1.0 : -1.0;
        double top[CN_TOP][3], bot[CN_BOT][3];
        for (int j = 0; j < CN_TOP; ++j) cn_point(k, t, k_cn_top_u[j], 1, 0.0, top[j], nr);
        for (int j = 0; j < CN_BOT; ++j) cn_point(k, t, k_cn_bot_u[j], 0, 0.0, bot[j], nr);
        double tn[3] = { nr[1] * sg, -nr[0] * sg, 0.0 };     /* along the arc, outwards */
        if (tn[0] * sg < 0.0) { tn[0] = -tn[0]; tn[1] = -tn[1]; }
        static const int k_tri[6][3] = { { 0, 1, 10 }, { 1, 2, 10 }, { 2, 11, 10 }, { 2, 3, 11 }, { 3, 4, 11 }, { 4, 5, 11 } };
        const double rib_t[3] = { 0.5, 0.5, 0.5 };
        for (int q = 0; q < 6; ++q) {
            uint32_t v[3];
            for (int c = 0; c < 3; ++c) {
                const int id = k_tri[q][c];
                const double *pp = id < 10 ? top[id] : bot[id - 10];
                v[c] = cn_vtx(m, 0.0, pp, tn, C_CN_TIP, cn_shade(tn, rib_t[c], 1) * 0.92);
            }
            tri(m, v[0], v[1], v[2]);
        }
        double st[3][3];                                      /* stabiliser: hangs from the tip rib */
        cn_point(k, t, 0.20, 0, 0.0, st[0], nr);
        cn_point(k, t, 0.85, 0, 0.0, st[1], nr);
        cn_point(k, t, 0.45, 0, 0.0, st[2], nr);
        for (int i = 0; i < 3; ++i) st[2][i] -= nr[i] * 0.55;
        uint32_t v[3];
        for (int c = 0; c < 3; ++c) v[c] = cn_vtx(m, 0.0, st[c], tn, C_CN_TIP, 0.62);
        tri(m, v[0], v[1], v[2]);
    }
    /* Lines: on each side three load-bearing ribs carry an A, B and C line that meet in a
     * cascade, then one main line to the riser; the brake lines fan in from the trailing edge. */
    const double ay = ACT_CHUTE_ANCHOR_Y;
    for (int side = 0; side < 2; ++side) {
        const double sg = side ? 1.0 : -1.0;
        const double riser[3] = { sg * 0.20, ay + 0.35, -0.02 }, toggle[3] = { sg * 0.22, ay + 0.32, 0.06 };
        static const int k_ribs[3] = { 0, 2, 4 };
        static const double k_row[3] = { 0.14, 0.40, 0.70 };
        for (int r = 0; r < 3; ++r) {
            const int rib = side ? CN_CELLS - k_ribs[r] : k_ribs[r];
            double at[3][3], mid[3] = { 0.0, 0.0, 0.0 }, cas[3];
            for (int j = 0; j < 3; ++j) {
                cn_rib_point(rib, k_row[j], at[j]);
                for (int i = 0; i < 3; ++i) mid[i] += at[j][i] / 3.0;
            }
            cn_lerp(mid, riser, 0.30, cas);
            for (int j = 0; j < 3; ++j) cord(m, at[j], 0.0, cas, 0.30, 0.011, C_CN_LINE);
            cord(m, cas, 0.30, riser, 1.0, 0.016, C_CN_LINE);
        }
        double te[3][3], tm[3] = { 0.0, 0.0, 0.0 }, bc[3];
        for (int j = 0; j < 3; ++j) {
            cn_rib_point(side ? CN_CELLS - 1 - j : 1 + j, 0.97, te[j]);
            for (int i = 0; i < 3; ++i) tm[i] += te[j][i] / 3.0;
        }
        cn_lerp(tm, toggle, 0.60, bc);
        for (int j = 0; j < 3; ++j) cord(m, te[j], 0.0, bc, 0.60, 0.010, C_CN_LINE);
        cord(m, bc, 0.60, toggle, 1.0, 0.014, C_CN_LINE);
        /* Riser webbing down to the harness at the shoulder. */
        const double hs[3] = { sg * 0.17, ay - 0.05, 0.0 };
        cord(m, riser, 1.0, hs, 1.0, 0.026, C_CN_RISER);
    }
    /* Slider: a small fabric square on the lines just above the risers. */
    {
        const double y = ay + 0.48, sn[3] = { 0.0, 1.0, 0.0 };
        const double q[4][3] = { { -0.28, y, -0.14 }, { 0.28, y, -0.14 }, { 0.28, y, 0.16 }, { -0.28, y, 0.16 } };
        uint32_t v[4];
        for (int c = 0; c < 4; ++c) v[c] = cn_vtx(m, 0.9, q[c], sn, C_CN_OLIVE, 0.85);
        tri(m, v[0], v[1], v[2]);
        tri(m, v[0], v[2], v[3]);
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
    if (s_mesh.nv > MAXV) { fprintf(stderr, "actors: parachute has too many vertices\n"); return 1; }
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
