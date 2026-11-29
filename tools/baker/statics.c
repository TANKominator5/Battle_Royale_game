/* Survive Royale baker - stage 8: pines + rocks, contact patches, static meshes.
 *
 * Placement (PLAN.md 6.1): each stream draws a FIXED number of values per
 * candidate up front; exclusion only removes candidates, so changing a rule
 * never shifts the random sequence of later candidates.
 *   Pines: density from a 150 m / 45 m forest-patch noise (+ sparse scatter),
 *          not in water, on roads, on site pads or slopes > 35 deg; 3.2 m spacing.
 *   Rocks: biased to slopes, 3 m spacing from rocks, 2.5 m from pines.
 * Meshes (merged into the chunk meshes, flat-shaded, no alpha):
 *   pine  LOD0 26 tris (square trunk + 3 hexagonal cone tiers), LOD1 6 tris
 *   rock  LOD0 18 tris (two jittered hexagonal rings + top), LOD1 4 tris (big rocks only)
 * Lighting: Lambert (wrapped for foliage) x terrain sun visibility at the base,
 * vertical AO gradient, sky ambient, 15 % desaturation (PLAN.md 5.2).
 * Exact ops only (sqrt, + - * /): reproducible bit for bit. */
#include <math.h>
#include <string.h>

#include "baker.h"

#define TREE_CANDIDATES   10500
#define ROCK_CANDIDATES   6000
#define TREE_SPACING      3.2
#define ROCK_SPACING      3.0
#define ROCK_TREE_SPACING 2.5
#define GRID_CELL         4.0
#define GRID_N            250

static const double k_hex[6][2] = {
    { 1.0, 0.0 }, { 0.5, 0.86602540378443865 }, { -0.5, 0.86602540378443865 },
    { -1.0, 0.0 }, { -0.5, -0.86602540378443865 }, { 0.5, -0.86602540378443865 },
};

/* ---- Spatial hash for spacing checks ---------------------------------------- */

static int s_head[GRID_N * GRID_N];
static int s_next[MAX_TREES + MAX_ROCKS];
static double s_px[MAX_TREES + MAX_ROCKS], s_pz[MAX_TREES + MAX_ROCKS];
static int s_kind[MAX_TREES + MAX_ROCKS];   /* 0 tree, 1 rock */
static int s_n;

static int grid_cell(double v) { int c = (int)(v / GRID_CELL); return c < 0 ? 0 : (c >= GRID_N ? GRID_N - 1 : c); }

static int too_close(double x, double z, double r_tree, double r_rock)
{
    const int cx = grid_cell(x), cz = grid_cell(z);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const int gx = cx + dx, gz = cz + dz;
            if (gx < 0 || gz < 0 || gx >= GRID_N || gz >= GRID_N) continue;
            for (int i = s_head[gz * GRID_N + gx]; i >= 0; i = s_next[i]) {
                const double r = s_kind[i] ? r_rock : r_tree, ex = s_px[i] - x, ez = s_pz[i] - z;
                if (ex * ex + ez * ez < r * r) return 1;
            }
        }
    return 0;
}

static void grid_add(double x, double z, int kind)
{
    const int c = grid_cell(z) * GRID_N + grid_cell(x);
    s_px[s_n] = x; s_pz[s_n] = z; s_kind[s_n] = kind;
    s_next[s_n] = s_head[c];
    s_head[c] = s_n++;
}

/* ---- Exclusions --------------------------------------------------------------- */

static double slope_at(const Map *m, double x, double z)
{
    const int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
    const double gx = (hq_m(m, xi + 1, zi) - hq_m(m, xi - 1, zi)) / (2.0 * HM_STEP_M);
    const double gz = (hq_m(m, xi, zi + 1) - hq_m(m, xi, zi - 1)) / (2.0 * HM_STEP_M);
    return sqrt(gx * gx + gz * gz);
}

static int on_road(const Map *m, double x, double z)
{
    const int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
    if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) return 0;
    return m->roadmask[zi * HM_N + xi] > 0;
}

static int on_pad(const Map *m, double x, double z, double margin)
{
    for (int i = 0; i < m->nsites; ++i) {
        const Site *s = &m->sites[i];
        const double dx = x - s->x, dz = z - s->z;
        if (s->type == MAP_SITE_COMPOUND) {
            const double ax = dx < 0.0 ? -dx : dx, az = dz < 0.0 ? -dz : dz, r = s->r + margin + 4.0;
            if (ax < r && az < r) return 1;
        } else if (dx * dx + dz * dz < (s->r + margin) * (s->r + margin)) {
            return 1;
        }
    }
    return 0;
}

static void unit_vec(double a, double b, double *c, double *s)
{
    a = a * 2.0 - 1.0; b = b * 2.0 - 1.0;
    const double l = sqrt(a * a + b * b);
    if (l < 1e-6) { *c = 1.0; *s = 0.0; return; }
    *c = a / l; *s = b / l;
}

/* ---- Stage 8 ------------------------------------------------------------------ */

void statics_place(Map *m)
{
    for (int i = 0; i < GRID_N * GRID_N; ++i) s_head[i] = -1;
    s_n = 0;
    m->ntrees = m->nrocks = 0;

    uint64_t rs = baker_stream_seed(m->seed, FEAT_TREES);
    const uint32_t salt = (uint32_t)rng_next(&rs);
    for (int k = 0; k < TREE_CANDIDATES; ++k) {
        /* Fixed 7 draws per candidate. */
        const double x = 4.0 + rng_unit(&rs) * 992.0, z = 4.0 + rng_unit(&rs) * 992.0;
        const double u_keep = rng_unit(&rs), u_size = rng_unit(&rs), ra = rng_unit(&rs), rb = rng_unit(&rs);
        const double u_var = rng_unit(&rs);
        const double f = noise2(x / 150.0, z / 150.0, salt) * 0.7 + noise2(x / 45.0, z / 45.0, salt + 1u) * 0.3;
        double dens = smooth01((f - 0.55) / 0.12) * 0.78 + 0.025;
        const double h = hm_bilinear(m, x, z);
        if (h < MAP_SEA_LEVEL_M + 0.8) continue;
        if (h > 40.0) dens *= 0.3;
        if (u_keep >= dens) continue;
        if (slope_at(m, x, z) > 0.7 || on_road(m, x, z) || on_pad(m, x, z, 6.0)) continue;
        if (too_close(x, z, TREE_SPACING, ROCK_TREE_SPACING)) continue;
        if (m->ntrees >= MAX_TREES) break;
        Tree *t = &m->trees[m->ntrees++];
        t->x = x; t->z = z; t->y = h;
        t->h = u_size < 0.35 ? 6.5 : (u_size < 0.75 ? 9.0 : 12.0);
        t->h *= 0.92 + 0.16 * u_var;
        t->r = 0.30 * t->h;
        unit_vec(ra, rb, &t->c, &t->s);
        t->var = 0.9 + 0.2 * u_var;
        grid_add(x, z, 0);
    }

    rs = baker_stream_seed(m->seed, FEAT_ROCKS);
    const uint32_t rsalt = (uint32_t)rng_next(&rs);
    for (int k = 0; k < ROCK_CANDIDATES; ++k) {
        const double x = 4.0 + rng_unit(&rs) * 992.0, z = 4.0 + rng_unit(&rs) * 992.0;
        const double u_keep = rng_unit(&rs), u_size = rng_unit(&rs), ra = rng_unit(&rs), rb = rng_unit(&rs);
        const double u_var = rng_unit(&rs);
        const double h = hm_bilinear(m, x, z);
        if (h < MAP_SEA_LEVEL_M + 0.2) continue;
        const double sl = slope_at(m, x, z);
        const double p = 0.085 + 2.2 * clampd(sl - 0.12, 0.0, 0.5) + (h > 36.0 ? 0.25 : 0.0);
        if (u_keep >= p) continue;
        if (on_road(m, x, z) || on_pad(m, x, z, 4.0)) continue;
        if (too_close(x, z, ROCK_TREE_SPACING, ROCK_SPACING)) continue;
        if (m->nrocks >= MAX_ROCKS) break;
        Rock *r = &m->rocks[m->nrocks++];
        r->x = x; r->z = z; r->y = h;
        r->r = u_size < 0.5 ? 0.6 : (u_size < 0.85 ? 1.1 : 1.8);
        r->r *= 0.85 + 0.3 * u_var;
        r->h = 0.65 * r->r;
        unit_vec(ra, rb, &r->c, &r->s);
        r->var = 0.88 + 0.24 * u_var;
        r->salt = rsalt ^ (uint32_t)k * 0x9E3779B1u;
        grid_add(x, z, 1);
    }
}

/* ---- Contact patches ---------------------------------------------------------- */

static void contact_disc(Map *m, double x, double z, double rc, double strength)
{
    const int i0 = (int)((x - rc) / HM_STEP_M), i1 = (int)((x + rc) / HM_STEP_M) + 1;
    const int j0 = (int)((z - rc) / HM_STEP_M), j1 = (int)((z + rc) / HM_STEP_M) + 1;
    for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
        for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
            const double dx = xi * HM_STEP_M - x, dz = zi * HM_STEP_M - z, d = sqrt(dx * dx + dz * dz);
            if (d >= rc) continue;
            const double u = 1.0 - d / rc;
            const float f = (float)(1.0 - strength * u * u);
            float *c = &m->contact[zi * HM_N + xi];
            if (f < *c) *c = f;
        }
}

void statics_contact(Map *m)
{
    for (int i = 0; i < HM_N * HM_N; ++i) m->contact[i] = 1.0f;
    for (int i = 0; i < m->ntrees; ++i) contact_disc(m, m->trees[i].x, m->trees[i].z, m->trees[i].r * 1.4, 0.32);
    for (int i = 0; i < m->nrocks; ++i) contact_disc(m, m->rocks[i].x, m->rocks[i].z, m->rocks[i].r * 1.4, 0.25);
    /* Houses: -35 % at the walls, fading out 2.5 m away. */
    for (int i = 0; i < m->nhouses; ++i) {
        const House *h = &m->houses[i];
        double hx, hz;
        house_half(h, 0, &hx, &hz);
        const double reach = 2.5;
        const int i0 = (int)((h->x - hx - reach) / HM_STEP_M), i1 = (int)((h->x + hx + reach) / HM_STEP_M) + 1;
        const int j0 = (int)((h->z - hz - reach) / HM_STEP_M), j1 = (int)((h->z + hz + reach) / HM_STEP_M) + 1;
        for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
            for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
                const double ex = fabs(xi * HM_STEP_M - h->x) - hx, ez = fabs(zi * HM_STEP_M - h->z) - hz;
                const double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0, d = sqrt(ox * ox + oz * oz);
                if (d >= reach) continue;
                const double u = 1.0 - d / reach;
                const float f = (float)(1.0 - 0.35 * u * u);
                float *c = &m->contact[zi * HM_N + xi];
                if (f < *c) *c = f;
            }
    }
}

/* ---- Meshes --------------------------------------------------------------------- */

typedef struct Emit {
    Bytes   *vb, *ib;
    uint32_t v0;
    double   ox, oz;                 /* chunk origin */
    double   *ymin, *ymax;
    uint32_t tris;
} Emit;

static int16_t q16(double v)
{
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}
static uint8_t c8(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

static double sun_vis(const Map *m, double x, double z)
{
    int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
    xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
    zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
    return m->shadow[zi * HM_N + xi];
}

/* One flat-shaded triangle (world positions). ao per vertex; wrap = foliage light wrap.
 * `centre` is a point inside the solid: the normal is flipped to face away from it. */
static void tri(Emit *e, const double p[3][3], const double ao[3], const double albedo[3], double shade,
                double sun, double wrap, const double centre[3], uint8_t detail)
{
    static const double sun_c[3] = { 1.00, 0.91, 0.78 }, amb_c[3] = { 0.663, 0.714, 0.753 };
    const double ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
    const double vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
    double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const double nl = sqrt(nx * nx + ny * ny + nz * nz);
    if (nl < 1e-12) return;
    nx /= nl; ny /= nl; nz /= nl;
    const double cx = (p[0][0] + p[1][0] + p[2][0]) / 3.0 - centre[0];
    const double cy = (p[0][1] + p[1][1] + p[2][1]) / 3.0 - centre[1];
    const double cz = (p[0][2] + p[1][2] + p[2][2]) / 3.0 - centre[2];
    if (nx * cx + ny * cy + nz * cz < 0.0) { nx = -nx; ny = -ny; nz = -nz; }
    double ndl = nx * MAP_SUN_X + ny * MAP_SUN_Y + nz * MAP_SUN_Z;
    ndl = (ndl + wrap) / (1.0 + wrap);
    if (ndl < 0.0) ndl = 0.0;
    const uint32_t base = e->vb->size / MAP_VERTEX_STRIDE - e->v0;
    for (int k = 0; k < 3; ++k) {
        double o[3];
        for (int c = 0; c < 3; ++c) o[c] = albedo[c] * shade * (amb_c[c] * 0.62 * ao[k] + sun_c[c] * 1.05 * ndl * sun * (0.55 + 0.45 * ao[k]));
        const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
        uint8_t *v = bytes_grow(e->vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q16((p[k][0] - e->ox) * MAP_POS_UNITS));
        le_wr16(v + 2, (uint16_t)q16(p[k][1] * MAP_POS_UNITS));
        le_wr16(v + 4, (uint16_t)q16((p[k][2] - e->oz) * MAP_POS_UNITS));
        le_wr16(v + 6, 0);
        v[8] = c8(lum + (o[0] - lum) * 0.85); v[9] = c8(lum + (o[1] - lum) * 0.85); v[10] = c8(lum + (o[2] - lum) * 0.85);
        v[11] = detail;
        if (p[k][1] < *e->ymin) *e->ymin = p[k][1];
        if (p[k][1] > *e->ymax) *e->ymax = p[k][1];
    }
    uint8_t *ix = bytes_grow(e->ib, 6);
    le_wr16(ix, (uint16_t)base); le_wr16(ix + 2, (uint16_t)(base + 1)); le_wr16(ix + 4, (uint16_t)(base + 2));
    e->tris++;
}

static void rot(double c, double s, double lx, double lz, double *wx, double *wz)
{
    *wx = lx * c - lz * s;
    *wz = lx * s + lz * c;
}

/* Hexagonal cone: base ring at yb (radius r), apex at ya. */
static void cone(Emit *e, const Tree *t, double yb, double ya, double r, int odd, const double alb[3], double sun,
                 double ao_b, double ao_a)
{
    const double centre[3] = { t->x, t->y + yb + (ya - yb) * 0.3, t->z };
    /* odd tiers turn 30 degrees: (cos 30, sin 30) applied after the tree rotation */
    double c = t->c, s = t->s;
    if (odd) { const double c2 = c * 0.86602540378443865 - s * 0.5, s2 = s * 0.86602540378443865 + c * 0.5; c = c2; s = s2; }
    for (int k = 0; k < 6; ++k) {
        const int k1 = (k + 1) % 6;
        double ax, az, bx, bz;
        rot(c, s, k_hex[k][0] * r, k_hex[k][1] * r, &ax, &az);
        rot(c, s, k_hex[k1][0] * r, k_hex[k1][1] * r, &bx, &bz);
        const double p[3][3] = { { t->x + ax, t->y + yb, t->z + az }, { t->x + bx, t->y + yb, t->z + bz },
                                 { t->x, t->y + ya, t->z } };
        const double ao[3] = { ao_b, ao_b, ao_a };
        tri(e, p, ao, alb, t->var, sun, 0.35, centre, 100);
    }
}

static void emit_tree(Emit *e, const Map *m, const Tree *t, int lod)
{
    static const double foliage[3] = { 0x3E, 0x5A, 0x2A }, trunk[3] = { 0x4A, 0x3A, 0x2A };
    const double sun = sun_vis(m, t->x, t->z), H = t->h;
    if (lod == 1) {
        cone(e, t, 0.12 * H, H, t->r, 0, foliage, sun, 0.6, 1.0);
        return;
    }
    /* Trunk: triangular prism, no caps (6 tris). */
    const double w = 0.035 * H, y0 = -0.3, y1 = 0.30 * H;
    const double centre[3] = { t->x, t->y + 0.5 * (y0 + y1), t->z };
    for (int k = 0; k < 3; ++k) {
        const int k1 = (k + 1) % 3;
        double ax, az, bx, bz;
        rot(t->c, t->s, k_hex[k * 2][0] * w, k_hex[k * 2][1] * w, &ax, &az);
        rot(t->c, t->s, k_hex[k1 * 2][0] * w, k_hex[k1 * 2][1] * w, &bx, &bz);
        const double p0[3] = { t->x + ax, t->y + y0, t->z + az }, p1[3] = { t->x + bx, t->y + y0, t->z + bz };
        const double p2[3] = { t->x + bx, t->y + y1, t->z + bz }, p3[3] = { t->x + ax, t->y + y1, t->z + az };
        const double ta[3][3] = { { p0[0], p0[1], p0[2] }, { p1[0], p1[1], p1[2] }, { p2[0], p2[1], p2[2] } };
        const double tb[3][3] = { { p0[0], p0[1], p0[2] }, { p2[0], p2[1], p2[2] }, { p3[0], p3[1], p3[2] } };
        const double ao_a[3] = { 0.45, 0.45, 0.7 }, ao_b[3] = { 0.45, 0.7, 0.7 };
        tri(e, ta, ao_a, trunk, t->var, sun, 0.0, centre, 80);
        tri(e, tb, ao_b, trunk, t->var, sun, 0.0, centre, 80);
    }
    if (H < 10.5) {                                 /* small + mid pines: 2 tiers (6 + 12 = 18 tris) */
        cone(e, t, 0.20 * H, 0.66 * H, t->r, 0, foliage, sun, 0.50, 0.85);
        cone(e, t, 0.52 * H, 1.00 * H, 0.64 * t->r, 1, foliage, sun, 0.70, 1.00);
        return;
    }
    static const double tb_[3] = { 0.20, 0.44, 0.68 }, th_[3] = { 0.40, 0.36, 0.32 }, tr_[3] = { 1.0, 0.78, 0.55 };
    static const double ao_lo[3] = { 0.50, 0.62, 0.75 }, ao_hi[3] = { 0.80, 0.90, 1.00 };
    for (int i = 0; i < 3; ++i)                     /* 6 + 18 = 24 tris */
        cone(e, t, tb_[i] * H, (tb_[i] + th_[i]) * H, tr_[i] * t->r, i & 1, foliage, sun, ao_lo[i], ao_hi[i]);
}

static double jitter(uint32_t salt, int k)
{
    uint32_t h = salt ^ (uint32_t)k * 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return 0.8 + 0.4 * (double)(h & 0xFFFF) / 65535.0;
}

static void emit_rock(Emit *e, const Map *m, const Rock *r, int lod)
{
    static const double stone[3] = { 0x77, 0x74, 0x6C };
    const double sun = sun_vis(m, r->x, r->z);
    const double centre[3] = { r->x, r->y + r->h * 0.3, r->z };
    if (lod == 1) {
        if (r->r < 1.0) return;                        /* small rocks vanish beyond LOD0 */
        static const double sq[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
        for (int k = 0; k < 4; ++k) {
            double ax, az, bx, bz;
            rot(r->c, r->s, sq[k][0] * r->r, sq[k][1] * r->r, &ax, &az);
            rot(r->c, r->s, sq[(k + 1) & 3][0] * r->r, sq[(k + 1) & 3][1] * r->r, &bx, &bz);
            const double p[3][3] = { { r->x + ax, r->y - 0.2, r->z + az }, { r->x + bx, r->y - 0.2, r->z + bz },
                                     { r->x, r->y + r->h, r->z } };
            const double ao[3] = { 0.6, 0.6, 1.0 };
            tri(e, p, ao, stone, r->var, sun, 0.0, centre, 90);
        }
        return;
    }
    double ring0[6][3], ring1[6][3], apex[3];
    for (int k = 0; k < 6; ++k) {
        double ax, az;
        const double j0 = jitter(r->salt, k), j1 = jitter(r->salt, k + 6);
        rot(r->c, r->s, k_hex[k][0] * r->r * j0, k_hex[k][1] * r->r * j0, &ax, &az);
        ring0[k][0] = r->x + ax; ring0[k][1] = r->y - 0.25; ring0[k][2] = r->z + az;
        /* ring 1 turned 30 degrees: midpoint direction of hex k and k+1, normalised (|mid| = sqrt(3)/2) */
        const double mx = (k_hex[k][0] + k_hex[(k + 1) % 6][0]) * 0.5 / 0.86602540378443865;
        const double mz = (k_hex[k][1] + k_hex[(k + 1) % 6][1]) * 0.5 / 0.86602540378443865;
        rot(r->c, r->s, mx * 0.7 * r->r * j1, mz * 0.7 * r->r * j1, &ax, &az);
        ring1[k][0] = r->x + ax; ring1[k][1] = r->y + 0.55 * r->h * j1; ring1[k][2] = r->z + az;
    }
    apex[0] = r->x + (jitter(r->salt, 13) - 1.0) * r->r * 0.5;
    apex[1] = r->y + r->h * jitter(r->salt, 12);
    apex[2] = r->z + (jitter(r->salt, 14) - 1.0) * r->r * 0.5;
    for (int k = 0; k < 6; ++k) {
        const int k1 = (k + 1) % 6;
        const double a[3][3] = { { ring0[k][0], ring0[k][1], ring0[k][2] }, { ring0[k1][0], ring0[k1][1], ring0[k1][2] },
                                 { ring1[k][0], ring1[k][1], ring1[k][2] } };
        const double b[3][3] = { { ring1[k][0], ring1[k][1], ring1[k][2] }, { ring0[k1][0], ring0[k1][1], ring0[k1][2] },
                                 { ring1[k1][0], ring1[k1][1], ring1[k1][2] } };
        const double c[3][3] = { { ring1[k][0], ring1[k][1], ring1[k][2] }, { ring1[k1][0], ring1[k1][1], ring1[k1][2] },
                                 { apex[0], apex[1], apex[2] } };
        const double ao_a[3] = { 0.55, 0.55, 0.85 }, ao_b[3] = { 0.85, 0.55, 0.85 }, ao_c[3] = { 0.85, 0.85, 1.0 };
        tri(e, a, ao_a, stone, r->var, sun, 0.0, centre, 90);
        tri(e, b, ao_b, stone, r->var, sun, 0.0, centre, 90);
        tri(e, c, ao_c, stone, r->var, sun, 0.0, centre, 90);
    }
}

uint32_t statics_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0,
                      double *ymin, double *ymax)
{
    Emit e = { vb, ib, v0, cx * MAP_CHUNK_M, cz * MAP_CHUNK_M, ymin, ymax, 0 };
    for (int i = 0; i < m->ntrees; ++i) {
        const Tree *t = &m->trees[i];
        if (lod == 1 && i % 3 != 0) continue;     /* LOD1 (>= 80 m, fogged) keeps every third pine */
        if ((int)(t->x / MAP_CHUNK_M) == cx && (int)(t->z / MAP_CHUNK_M) == cz) emit_tree(&e, m, t, lod);
    }
    for (int i = 0; i < m->nrocks; ++i) {
        const Rock *r = &m->rocks[i];
        if ((int)(r->x / MAP_CHUNK_M) == cx && (int)(r->z / MAP_CHUNK_M) == cz) emit_rock(&e, m, r, lod);
    }
    return e.tris;
}
