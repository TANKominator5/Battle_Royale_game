/* Survive Royale baker - stage 8: pines + rocks, contact patches, static meshes.
 *
 * Placement (PLAN.md 6.1): each stream draws a FIXED number of values per
 * candidate up front; exclusion only removes candidates, so changing a rule
 * never shifts the random sequence of later candidates.
 *   Pines: density from a 150 m / 45 m forest-patch noise (+ sparse scatter),
 *          not in water, on roads, on site pads or slopes > 35 deg; 3.2 m spacing.
 *   Rocks: biased to slopes, 3 m spacing from rocks, 2.5 m from pines.
 * Meshes (merged into the chunk meshes, flat-shaded, no alpha):
 *   pine  LOD0 24 / 32 tris (tapered trunk + 3 / 4 jagged tiers), LOD1 6 tris (2 tiers);
 *         see "Pines" below
 *   rock  LOD0 18 tris (two jittered hexagonal rings + top), LOD1 4 tris (big rocks only)
 * Lighting: Lambert (wrapped for foliage) x terrain sun visibility at the base,
 * vertical AO gradient, sky ambient, 15 % desaturation (PLAN.md 5.2).
 * Exact ops only (sqrt, + - * /): reproducible bit for bit. */
#include <math.h>
#include <string.h>

#include "baker.h"

#define TREE_CANDIDATES   10500
#define DESIGN_TREE_CANDIDATES 26000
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

/* Design maps: keep the bridge ends clear (a deck end must meet open ground). */
static int near_bridge(const Map *m, double x, double z, double clear)
{
    for (int i = 0; i < m->nbridges; ++i) {
        const Bridge *b = &m->bridges[i];
        const double sx = b->x1 - b->x0, sz = b->z1 - b->z0, l2 = sx * sx + sz * sz;
        double t = l2 > 0.0 ? ((x - b->x0) * sx + (z - b->z0) * sz) / l2 : 0.0;
        const double ext = 6.0 / (sqrt(l2) + 1e-9);
        t = clampd(t, -ext, 1.0 + ext);
        const double dx = x - b->x0 - sx * t, dz = z - b->z0 - sz * t;
        if (dx * dx + dz * dz < (b->half_w + clear) * (b->half_w + clear)) return 1;
    }
    return 0;
}

/* Inside (or within margin of) any building or prop. */
static int in_footprint(const Map *m, double x, double z, double margin)
{
    for (int i = 0; i < m->nhouses; ++i) {
        double hx, hz;
        house_half(&m->houses[i], 1, &hx, &hz);
        if (fabs(x - m->houses[i].x) < hx + margin && fabs(z - m->houses[i].z) < hz + margin) return 1;
    }
    for (int i = 0; i < m->ndecos; ++i) {
        double r[4];
        deco_aabb(&m->decos[i], r);
        if (x > r[0] - margin && x < r[2] + margin && z > r[1] - margin && z < r[3] + margin) return 1;
    }
    return 0;
}

void statics_place(Map *m)
{
    for (int i = 0; i < GRID_N * GRID_N; ++i) s_head[i] = -1;
    s_n = 0;
    m->ntrees = m->nrocks = 0;

    uint64_t rs = baker_stream_seed(m->seed, FEAT_TREES);
    const uint32_t salt = (uint32_t)rng_next(&rs);
    const int tree_cand = m->design ? DESIGN_TREE_CANDIDATES : TREE_CANDIDATES;   /* design: forests as dense as the picture */
    for (int k = 0; k < tree_cand; ++k) {
        /* Fixed 7 draws per candidate. */
        const double x = 4.0 + rng_unit(&rs) * 992.0, z = 4.0 + rng_unit(&rs) * 992.0;
        const double u_keep = rng_unit(&rs), u_size = rng_unit(&rs), ra = rng_unit(&rs), rb = rng_unit(&rs);
        const double u_var = rng_unit(&rs);
        const double f = noise2(x / 150.0, z / 150.0, salt) * 0.7 + noise2(x / 45.0, z / 45.0, salt + 1u) * 0.3;
        double dens = smooth01((f - 0.55) / 0.12) * 0.78 + 0.025;
        if (m->design) {                                     /* tree cover traced from the picture */
            const int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5), ix = zi * HM_N + xi;
            dens = m->forest[ix] / 255.0 * 0.95 + 0.012;
            if (m->field[ix] || m->wclass[ix]) dens = 0.0;
            dens *= 1.0 - m->rocky[ix] / 255.0 * 0.6;
        }
        const double h = hm_bilinear(m, x, z);
        if (h < MAP_SEA_LEVEL_M + 0.8) continue;
        if (h > 40.0) dens *= 0.3;
        if (u_keep >= dens) continue;
        if (slope_at(m, x, z) > 0.7 || on_road(m, x, z) || on_pad(m, x, z, 6.0)) continue;
        if (near_bridge(m, x, z, 3.0) || in_footprint(m, x, z, 2.5)) continue;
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
        double p = 0.085 + 2.2 * clampd(sl - 0.12, 0.0, 0.5) + (h > 36.0 ? 0.25 : 0.0);
        if (m->design) {
            const int ix = (int)(z / HM_STEP_M + 0.5) * HM_N + (int)(x / HM_STEP_M + 0.5);
            p += m->rocky[ix] / 255.0 * 0.35;
            if (m->field[ix] || m->wclass[ix]) p = 0.0;
        }
        if (u_keep >= p) continue;
        if (on_road(m, x, z) || on_pad(m, x, z, 4.0) || near_bridge(m, x, z, 2.0) || in_footprint(m, x, z, 1.5)) continue;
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
    for (int i = 0; i < m->ndecos; ++i) {
        const Deco *d = &m->decos[i];
        if (d->finish == FINISH_WHEEL) contact_disc(m,d->x0,d->z0,3.2,0.68);
        if (d->finish == FINISH_TRACK) {
            for (int j=0;j<=2;++j) {
                const double t=j*0.5;
                contact_disc(m,d->x0+(d->x1-d->x0)*t,d->z0+(d->z1-d->z0)*t,3.0,0.62);
            }
        }
    }
    for (int i = 0; i < m->ntrees; ++i) {
        const Tree *t = &m->trees[i];
        contact_disc(m, t->x, t->z, t->r * 1.8, 0.47);
        /* Soft canopy shade baked opposite the sun, fading towards the tip. */
        for (int j = 1; j <= 3; ++j) {
            double d = t->h * 0.24 * j;
            contact_disc(m, t->x - d * MAP_SUN_X, t->z - d * MAP_SUN_Z,
                         t->r * (2.1 - 0.19 * j), 0.37 - 0.04 * j);
        }
    }
    for (int i = 0; i < m->nrocks; ++i) contact_disc(m, m->rocks[i].x, m->rocks[i].z, m->rocks[i].r * 1.9, 0.48);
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

/* One vertex: lit colour o (0..255 scale) desaturated 15 %, position quantised chunk-local. */
static void put_vertex(Emit *e, const double p[3], const double o[3], uint8_t detail)
{
    const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
    uint8_t *v = bytes_grow(e->vb, MAP_VERTEX_STRIDE);
    le_wr16(v + 0, (uint16_t)q16((p[0] - e->ox) * MAP_POS_UNITS));
    le_wr16(v + 2, (uint16_t)q16(p[1] * MAP_POS_UNITS));
    le_wr16(v + 4, (uint16_t)q16((p[2] - e->oz) * MAP_POS_UNITS));
    le_wr16(v + 6, 0);
    v[8] = c8(lum + (o[0] - lum) * 0.85); v[9] = c8(lum + (o[1] - lum) * 0.85); v[10] = c8(lum + (o[2] - lum) * 0.85);
    v[11] = detail;
    if (p[1] < *e->ymin) *e->ymin = p[1];
    if (p[1] > *e->ymax) *e->ymax = p[1];
}

static void put_tri(Emit *e, uint32_t base)
{
    uint8_t *ix = bytes_grow(e->ib, 6);
    le_wr16(ix, (uint16_t)base); le_wr16(ix + 2, (uint16_t)(base + 1)); le_wr16(ix + 4, (uint16_t)(base + 2));
    e->tris++;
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
        put_vertex(e, p[k], o, detail);
    }
    put_tri(e, base);
}

static void rot(double c, double s, double lx, double lz, double *wx, double *wz)
{
    *wx = lx * c - lz * s;
    *wz = lx * s + lz * c;
}

/* ---- Pines ---------------------------------------------------------------------
 *   LOD0 small/mid (h < 10.5): 18 + 2 extra points per tier = 24 tris
 *   LOD0 tall:                 24 + 2 extra points per tier = 32 tris
 *   LOD1:                      two triangular tiers 3 + 3 = 6 (same layered outline)
 * Tiers narrow towards the top; each ring is jagged (per-vertex reach and droop:
 * the longest branches hang lowest) and turned by a per-tier angle; the top
 * leans a little. Every ring vertex stays inside the old bottom-tier hexagon.
 * Colour: per-tree tint
 * between blue-green and yellow-green; light tips, dark inner needles under
 * the tier above, a lit leader at the top. All variation comes from a hash of
 * the tree position (no RNG draws). */

static uint32_t tree_salt(const Tree *t)
{
    uint32_t h = (uint32_t)(int32_t)(t->x * 16.0) * 0x9E3779B1u ^ (uint32_t)(int32_t)(t->z * 16.0) * 0x85EBCA6Bu;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}

static double hash01(uint32_t salt, int k)
{
    uint32_t h = salt ^ (uint32_t)(k + 1) * 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return (double)(h & 0xFFFF) / 65535.0;
}

/* Pull a tree-local xz offset inside the hexagon of circumradius r (vertices at 0, 60, ... deg). */
static void clamp_hex(double *lx, double *lz, double r)
{
    const double a = 0.86602540378443865;
    double m = *lz < 0.0 ? -*lz : *lz;
    const double d1 = a * *lx + 0.5 * *lz, d2 = -a * *lx + 0.5 * *lz;
    if ((d1 < 0.0 ? -d1 : d1) > m) m = d1 < 0.0 ? -d1 : d1;
    if ((d2 < 0.0 ? -d2 : d2) > m) m = d2 < 0.0 ? -d2 : d2;
    const double lim = a * r;
    if (m > lim) { *lx *= lim / m; *lz *= lim / m; }
}

/* Flat-shaded triangle with per-vertex albedo: wrapped sun, sky fill brighter on
 * up-facing faces (foliage lets light through, so shadow sides are not black). */
static void lit_tri(Emit *e, const double p[3][3], const double alb[3][3], const double ao[3], double sun,
                    double wrap, double amb, const double centre[3], uint8_t detail)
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
    const double sky = amb * (0.82 + 0.18 * ny);
    const uint32_t base = e->vb->size / MAP_VERTEX_STRIDE - e->v0;
    for (int k = 0; k < 3; ++k) {
        double o[3];
        for (int c = 0; c < 3; ++c) o[c] = alb[k][c] * (amb_c[c] * sky * ao[k] + sun_c[c] * 0.92 * ndl * sun * (0.35 + 0.65 * ao[k]));
        put_vertex(e, p[k], o, detail);
    }
    put_tri(e, base);
}

typedef struct Tier {
    int    n;                 /* ring vertices: 3, 5 or 6 */
    double y_ring, y_apex;    /* fractions of the tree height */
    double rad;               /* fraction of the canopy radius */
    double ao_ring, ao_apex;
    int    top;               /* the leader: lit apex, leaning */
} Tier;

static const double k_pent[5][2] = {
    { 1.0, 0.0 }, { 0.30901699437494742, 0.95105651629515357 }, { -0.80901699437494742, 0.58778525229247313 },
    { -0.80901699437494742, -0.58778525229247313 }, { 0.30901699437494742, -0.95105651629515357 },
};

/* One foliage tier: a fan from a jagged ring to the apex. (rc, rs) turns the ring
 * in the tree's local frame; jag = 1 jitters reach and droop per vertex. */
static void emit_tier(Emit *e, const Tree *t, uint32_t salt, int ti, const Tier *d, double rc, double rs, int jag,
                      const double tint[3], double sun)
{
    const double H = t->h, R = d->rad * t->r;
    double ring[6][3], tip[6][3];
    for (int k = 0; k < d->n; ++k) {
        double dx, dz;
        if (d->n == 5) { dx = k_pent[k][0]; dz = k_pent[k][1]; }
        else if (d->n == 6) { dx = k_hex[k][0]; dz = k_hex[k][1]; }
        else { dx = k_hex[k * 2][0]; dz = k_hex[k * 2][1]; }
        const double u = jag ? hash01(salt, 16 + ti * 8 + k) : 1.0;
        const double reach = R * (0.75 + 0.25 * u), droop = H * (jag ? 0.005 + 0.075 * u : 0.02);
        double lx, lz, wx, wz;
        rot(rc, rs, dx * reach, dz * reach, &lx, &lz);
        clamp_hex(&lx, &lz, t->r);
        rot(t->c, t->s, lx, lz, &wx, &wz);
        ring[k][0] = t->x + wx; ring[k][1] = t->y + d->y_ring * H - droop; ring[k][2] = t->z + wz;
        /* Warmer outer needles, +/-12% per tip. */
        const double v = 0.88 + 0.24 * hash01(salt, 64 + ti * 8 + k);
        tip[k][0] = tint[0] * 1.21 * v; tip[k][1] = tint[1] * 1.17 * v; tip[k][2] = tint[2] * 1.02 * v;
    }
    double apex[3] = { t->x, t->y + d->y_apex * H, t->z };
    double in[3];
    if (d->top) {
        const double lean = 0.022 * H;
        apex[0] += (hash01(salt, 2) * 2.0 - 1.0) * lean;
        apex[2] += (hash01(salt, 3) * 2.0 - 1.0) * lean;
        in[0] = tint[0] * 1.10; in[1] = tint[1] * 1.08; in[2] = tint[2] * 0.95;   /* fresh leader */
    } else {
        in[0] = tint[0] * 0.74; in[1] = tint[1] * 0.80; in[2] = tint[2] * 0.92;   /* inner needles, bluish shade */
    }
    const double centre[3] = { t->x, t->y + (d->y_ring + (d->y_apex - d->y_ring) * 0.3) * H, t->z };
    for (int k = 0; k < d->n; ++k) {
        const int k1 = (k + 1) % d->n;
        const double p[3][3] = { { ring[k][0], ring[k][1], ring[k][2] }, { ring[k1][0], ring[k1][1], ring[k1][2] },
                                 { apex[0], apex[1], apex[2] } };
        const double alb[3][3] = { { tip[k][0], tip[k][1], tip[k][2] }, { tip[k1][0], tip[k1][1], tip[k1][2] },
                                   { in[0], in[1], in[2] } };
        const double ao[3] = { d->ao_ring, d->ao_ring, d->ao_apex };
        if (jag && (k == 0 || k == d->n / 2)) {
            /* Fold two edges up and inward to separate drooping boughs. */
            const double notch[3] = { t->x + 0.32 * (p[0][0] + p[1][0] - 2 * t->x),
                                      t->y + (d->y_ring + 0.065) * H,
                                      t->z + 0.32 * (p[0][2] + p[1][2] - 2 * t->z) };
            for (int j = 0; j < 2; ++j) {
                double face[3][3], col[3][3];
                memcpy(face, p, sizeof face);
                memcpy(col, alb, sizeof col);
                memcpy(face[j], notch, sizeof notch);
                for (int c = 0; c < 3; ++c) col[j][c] = tint[c] * 0.68;
                lit_tri(e, face, col, ao, sun, 0.45, 0.80, centre, 190);
            }
        } else lit_tri(e, p, alb, ao, sun, 0.45, 0.80, centre, 190);
    }
}

static void emit_tree(Emit *e, const Map *m, const Tree *t, int lod)
{
    static const double blue[3] = { 43, 84, 69 }, base[3] = { 57, 91, 47 }, yellow[3] = { 88, 106, 45 };
    static const double bark[3] = { 0x5C, 0x43, 0x2E };
    const uint32_t salt = tree_salt(t);
    const double sun = sun_vis(m, t->x, t->z), H = t->h;
    /* Per-tree tint: blue-green .. base .. yellow-green, brightness from var (0.9..1.1) +-5 %. */
    const double hue = hash01(salt, 0), bright = t->var * (0.95 + 0.10 * hash01(salt, 1));
    double tint[3];
    for (int c = 0; c < 3; ++c)
        tint[c] = bright * (hue < 0.5 ? blue[c] + (base[c] - blue[c]) * hue * 2.0 : base[c] + (yellow[c] - base[c]) * (hue - 0.5) * 2.0);
    if (lod == 1) {
        /* Two triangular tiers inside the old hexagon: lower on hex vertices 0/2/4, upper on 1/3/5. */
        static const Tier lo = { 3, 0.13, 0.66, 1.00, 0.84, 0.40, 0 }, hi = { 3, 0.44, 1.00, 0.62, 0.95, 1.00, 1 };
        emit_tier(e, t, salt, 0, &lo, 1.0, 0.0, 0, tint, sun);
        emit_tier(e, t, salt, 1, &hi, 0.5, 0.86602540378443865, 0, tint, sun);
        return;
    }
    /* Trunk: open triangular pyramid tapering into the crown (3 tris), same base as the collider. */
    const double w = 0.035 * H, y0 = -0.3, ya = 0.55 * H;
    const double centre[3] = { t->x, t->y + 0.3 * ya, t->z };
    double bk[3][3];
    for (int k = 0; k < 3; ++k) {
        double ax, az;
        rot(t->c, t->s, k_hex[k * 2][0] * w, k_hex[k * 2][1] * w, &ax, &az);
        bk[k][0] = t->x + ax; bk[k][1] = t->y + y0; bk[k][2] = t->z + az;
    }
    for (int k = 0; k < 3; ++k) {
        const int k1 = (k + 1) % 3;
        const double p[3][3] = { { bk[k][0], bk[k][1], bk[k][2] }, { bk[k1][0], bk[k1][1], bk[k1][2] },
                                 { t->x, t->y + ya, t->z } };
        const double alb[3][3] = { { bark[0], bark[1], bark[2] }, { bark[0], bark[1], bark[2] },
                                   { bark[0] * 0.8, bark[1] * 0.8, bark[2] * 0.8 } };
        const double ao[3] = { 0.55, 0.55, 0.40 };
        lit_tri(e, p, alb, ao, sun, 0.15, 0.80, centre, 245);
        const uint16_t plane = fabs(p[0][0]-p[1][0]) > fabs(p[0][2]-p[1][2]) ? 1 : 2;
        for (int i = 1; i <= 3; ++i)
            le_wr16(e->vb->p + e->vb->size - i * MAP_VERTEX_STRIDE + 6, plane);
    }
    static const Tier small[3] = {
        { 5, 0.19, 0.60, 1.00, 0.84, 0.36, 0 }, { 5, 0.41, 0.81, 0.74, 0.90, 0.42, 0 }, { 5, 0.62, 1.00, 0.47, 0.96, 1.00, 1 },
    };
    static const Tier tall[4] = {
        { 6, 0.17, 0.51, 1.00, 0.82, 0.34, 0 }, { 5, 0.35, 0.68, 0.80, 0.86, 0.38, 0 },
        { 5, 0.52, 0.84, 0.59, 0.91, 0.44, 0 }, { 5, 0.69, 1.00, 0.37, 0.97, 1.00, 1 },
    };
    const Tier *tiers = H < 10.5 ? small : tall;
    const int nt = H < 10.5 ? 3 : 4;
    for (int i = 0; i < nt; ++i) {
        double rc, rs;
        unit_vec(hash01(salt, 4 + i * 2), hash01(salt, 5 + i * 2), &rc, &rs);
        emit_tier(e, t, salt, i, &tiers[i], rc, rs, 1, tint, sun);
    }
}

static double jitter(uint32_t salt, int k)
{
    uint32_t h = salt ^ (uint32_t)k * 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return 0.8 + 0.4 * (double)(h & 0xFFFF) / 65535.0;
}

static void emit_rock(Emit *e, const Map *m, const Rock *r, int lod)
{
    const double warmth = hash01(r->salt, 33);
    const double stone[3] = { 103 + 36 * warmth, 113 + 10 * warmth, 119 - 21 * warmth };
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
        ring1[k][0] = r->x + ax; ring1[k][1] = r->y + (0.64 + 0.17 * mx) * r->h * j1; ring1[k][2] = r->z + az;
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
        const double ao_a[3] = { 0.36, 0.36, 0.85 }, ao_b[3] = { 0.85, 0.36, 0.85 }, ao_c[3] = { 0.94, 0.94, 1.05 };
        const double vein = r->var * (0.88 + 0.22 * hash01(r->salt, k + 40));
        tri(e, a, ao_a, stone, vein, sun, 0.0, centre, 235);
        tri(e, b, ao_b, stone, vein, sun, 0.0, centre, 235);
        tri(e, c, ao_c, stone, r->var, sun, 0.0, centre, 210);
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
