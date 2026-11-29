/* Survive Royale - collision queries (see collide.h). */
#include "world/collide.h"

#include <math.h>
#include <string.h>

#include "config.h"

#define GRID_N      ((int)MAP_GRID_COUNT)
#define BLOCK_STEPS 8                                   /* heightmap steps per terrain block */
#define HM_STEP_M   (1000.0f / (float)(MAP_HM_RES - 1))
#define BLOCK_M     (HM_STEP_M * (float)BLOCK_STEPS)    /* 15.625 m */

/* Per-query stamps: each collider is tested once even if listed in several cells. */
static uint16_t s_stamp[MAP_MAX_COLLIDERS];
static uint16_t s_query;

static uint16_t next_query(void)
{
    if (++s_query == 0) {                               /* wrapped: clear the stamps */
        memset(s_stamp, 0, sizeof s_stamp);
        s_query = 1;
    }
    return s_query;
}

void collider_finish(Collider *c)
{
    c->cx = 0.5f * (c->x0 + c->x1);
    c->cz = 0.5f * (c->z0 + c->z1);
    c->r = 0.5f * (c->x1 - c->x0);
    const float hx = 0.5f * (c->x1 - c->x0), hz = 0.5f * (c->z1 - c->z0);
    c->rb = c->type == MAP_COLL_CYL ? c->r : sqrtf(hx * hx + hz * hz);
}

#define RCELL_M (1000.0f / (float)WORLD_RGRID_N)

static int rcell_of(float v)
{
    int c = (int)(v * ((float)WORLD_RGRID_N / 1000.0f));
    return c < 0 ? 0 : (c >= WORLD_RGRID_N ? WORLD_RGRID_N - 1 : c);
}

static int cell_of(float v)
{
    int c = (int)(v / MAP_GRID_CELL_M);
    return c < 0 ? 0 : (c >= GRID_N ? GRID_N - 1 : c);
}

/* ---- Character push-out --------------------------------------------------- */

int collide_resolve(const World *w, float *px, float *pz, float feet_y, float height, float radius)
{
    if (!w->ncolliders) return 0;
    int moved = 0;
    for (int iter = 0; iter < 3; ++iter) {
        int pushed = 0;
        const uint16_t q = next_query();
        const float x = *px, z = *pz;
        for (int cz = cell_of(z - radius); cz <= cell_of(z + radius); ++cz)
            for (int cx = cell_of(x - radius); cx <= cell_of(x + radius); ++cx) {
                const int cell = cz * GRID_N + cx;
                const uint16_t *idx = w->grid_idx + w->grid_first[cell];
                for (uint32_t k = 0; k < w->grid_count[cell]; ++k) {
                    const uint16_t i = idx[k];
                    if (s_stamp[i] == q) continue;
                    s_stamp[i] = q;
                    const Collider *c = &w->colliders[i];
                    if (!(c->flags & MAP_COLL_MOVE)) continue;
                    if (c->y1 <= feet_y + COLL_STEP_M || c->y0 >= feet_y + height) continue;
                    if (c->type == MAP_COLL_CYL) {
                        const float dx = *px - c->cx, dz = *pz - c->cz, rr = c->r + radius, d2 = dx * dx + dz * dz;
                        if (d2 >= rr * rr) continue;
                        if (d2 < 1e-8f) { *px = c->cx + rr; pushed = 1; continue; }
                        const float d = sqrtf(d2), k2 = (rr - d) / d;
                        *px += dx * k2;
                        *pz += dz * k2;
                        pushed = 1;
                    } else {
                        const float qx = *px < c->x0 ? c->x0 : (*px > c->x1 ? c->x1 : *px);
                        const float qz = *pz < c->z0 ? c->z0 : (*pz > c->z1 ? c->z1 : *pz);
                        const float dx = *px - qx, dz = *pz - qz, d2 = dx * dx + dz * dz;
                        if (d2 >= radius * radius) continue;
                        if (d2 < 1e-10f) {                   /* centre inside: leave by the nearest face */
                            const float l = *px - c->x0, r = c->x1 - *px, f = *pz - c->z0, b = c->z1 - *pz;
                            float m = l; int side = 0;
                            if (r < m) { m = r; side = 1; }
                            if (f < m) { m = f; side = 2; }
                            if (b < m) { side = 3; }
                            if (side == 0) *px = c->x0 - radius;
                            else if (side == 1) *px = c->x1 + radius;
                            else if (side == 2) *pz = c->z0 - radius;
                            else *pz = c->z1 + radius;
                        } else {
                            const float d = sqrtf(d2), k2 = (radius - d) / d;
                            *px += dx * k2;
                            *pz += dz * k2;
                        }
                        pushed = 1;
                    }
                }
            }
        if (!pushed) break;
        moved = 1;
    }
    return moved;
}

/* ---- Ray vs collider ------------------------------------------------------- */

static int ray_box(const Collider *c, const float o[3], const float d[3], float max_t, float *t_out, float n[3])
{
    const float lo[3] = { c->x0, c->y0, c->z0 }, hi[3] = { c->x1, c->y1, c->z1 };
    float t0 = 0.0f, t1 = max_t;
    int axis = -1;
    float sign = 0.0f;
    for (int k = 0; k < 3; ++k) {
        if (fabsf(d[k]) < 1e-9f) {
            if (o[k] < lo[k] || o[k] > hi[k]) return 0;
            continue;
        }
        const float inv = 1.0f / d[k];
        float a = (lo[k] - o[k]) * inv, b = (hi[k] - o[k]) * inv, s = -1.0f;
        if (a > b) { const float t = a; a = b; b = t; s = 1.0f; }
        if (a > t0) { t0 = a; axis = k; sign = s; }
        if (b < t1) t1 = b;
        if (t0 > t1) return 0;
    }
    if (axis < 0) return 0;                              /* origin inside: ignored */
    *t_out = t0;
    n[0] = n[1] = n[2] = 0.0f;
    n[axis] = sign;
    return 1;
}

static int ray_cyl(const Collider *c, const float o[3], const float d[3], float max_t, float *t_out, float n[3])
{
    const float ox = o[0] - c->cx, oz = o[2] - c->cz, r2 = c->r * c->r;
    const float a = d[0] * d[0] + d[2] * d[2];
    const int inside_xz = ox * ox + oz * oz <= r2;
    if (a > 1e-12f) {
        const float b = ox * d[0] + oz * d[2], cc = ox * ox + oz * oz - r2;
        const float disc = b * b - a * cc;
        if (disc < 0.0f) return 0;
        const float t = (-b - sqrtf(disc)) / a;
        if (t >= 0.0f && t <= max_t) {
            const float y = o[1] + d[1] * t;
            if (y >= c->y0 && y <= c->y1) {
                *t_out = t;
                n[0] = (ox + d[0] * t) / c->r; n[1] = 0.0f; n[2] = (oz + d[2] * t) / c->r;
                return 1;
            }
        }
    }
    /* Caps: entering through the top or bottom disc. */
    if (fabsf(d[1]) < 1e-9f) return 0;
    const float yc = d[1] < 0.0f ? c->y1 : c->y0;
    if ((d[1] < 0.0f && o[1] < yc) || (d[1] > 0.0f && o[1] > yc)) return 0;
    if (inside_xz && o[1] >= c->y0 && o[1] <= c->y1) return 0;   /* origin inside: ignored */
    const float t = (yc - o[1]) / d[1];
    if (t < 0.0f || t > max_t) return 0;
    const float hx = ox + d[0] * t, hz = oz + d[2] * t;
    if (hx * hx + hz * hz > r2) return 0;
    *t_out = t;
    n[0] = 0.0f; n[1] = d[1] < 0.0f ? 1.0f : -1.0f; n[2] = 0.0f;
    return 1;
}

static void ray_colliders(const World *w, const float o[3], const float d[3], float max_t, unsigned flags, RayHit *hit)
{
    if (!w->ncolliders || !flags || !w->rgrid_first) return;
    const uint16_t q = next_query();
    /* xz direction for the cheap rejection (perpendicular distance to the ray line). */
    const float hor = sqrtf(d[0] * d[0] + d[2] * d[2]);
    const int vertical = hor < 1e-6f;
    const float ux = vertical ? 0.0f : d[0] / hor, uz = vertical ? 0.0f : d[2] / hor;
    /* Clip the ray to the grid square [0, 1000]^2. */
    float t = 0.0f, t_end = max_t;
    for (int k = 0; k < 3; k += 2) {
        if (fabsf(d[k]) < 1e-9f) {
            if (o[k] < 0.0f || o[k] > 1000.0f) return;
            continue;
        }
        float a = (0.0f - o[k]) / d[k], b = (1000.0f - o[k]) / d[k];
        if (a > b) { const float s = a; a = b; b = s; }
        if (a > t) t = a;
        if (b < t_end) t_end = b;
    }
    if (t > t_end) return;
    const float sx = o[0] + d[0] * t, sz = o[2] + d[2] * t;
    int cx = rcell_of(sx), cz = rcell_of(sz);
    const int step_x = d[0] > 0.0f ? 1 : -1, step_z = d[2] > 0.0f ? 1 : -1;
    const float inf = 1e30f;
    const float dtx = fabsf(d[0]) > 1e-9f ? RCELL_M / fabsf(d[0]) : inf;
    const float dtz = fabsf(d[2]) > 1e-9f ? RCELL_M / fabsf(d[2]) : inf;
    float tx = fabsf(d[0]) > 1e-9f ? ((float)(cx + (step_x > 0)) * RCELL_M - o[0]) / d[0] : inf;
    float tz = fabsf(d[2]) > 1e-9f ? ((float)(cz + (step_z > 0)) * RCELL_M - o[2]) / d[2] : inf;
    for (;;) {
        const int cell = cz * WORLD_RGRID_N + cx;
        const uint16_t *idx = w->rgrid_idx + w->rgrid_first[cell];
        for (uint32_t k = 0; k < w->rgrid_count[cell]; ++k) {
            const uint16_t i = idx[k];
            const Collider *c = &w->colliders[i];
            if (!(c->flags & flags)) continue;
            if (!vertical) {                                   /* line misses the bounding circle? */
                const float ex = c->cx - o[0], ez = c->cz - o[2];
                const float perp = ex * uz - ez * ux, along = ex * ux + ez * uz;
                if (perp > c->rb || perp < -c->rb || along < -c->rb) continue;
            }
            if (s_stamp[i] == q) continue;
            s_stamp[i] = q;
            float th, n[3];
            const float lim = hit->kind ? hit->t : max_t;
            const int got = c->type == MAP_COLL_CYL ? ray_cyl(c, o, d, lim, &th, n) : ray_box(c, o, d, lim, &th, n);
            if (got && (!hit->kind || th < hit->t)) {
                hit->kind = RAY_HIT_COLLIDER;
                hit->t = th;
                hit->collider = (int)i;
                hit->normal[0] = n[0]; hit->normal[1] = n[1]; hit->normal[2] = n[2];
            }
        }
        const float t_exit = tx < tz ? tx : tz;
        if (hit->kind && hit->t <= t_exit) return;       /* nothing later can be nearer */
        if (t_exit > t_end) return;
        if (tx < tz) { cx += step_x; tx += dtx; if (cx < 0 || cx >= WORLD_RGRID_N) return; }
        else         { cz += step_z; tz += dtz; if (cz < 0 || cz >= WORLD_RGRID_N) return; }
    }
}

/* ---- Ray vs terrain -------------------------------------------------------- */

/* The bilinear surface's gradient components are bounded by the largest
 * neighbour differences along x and z inside the block. */
void collide_block_max(const uint16_t *h, float *out_max, float *out_slope)
{
    const int R = (int)MAP_HM_RES;
    for (int bz = 0; bz < WORLD_BLOCK_N; ++bz)
        for (int bx = 0; bx < WORLD_BLOCK_N; ++bx) {
            uint16_t m = 0;
            int gx = 0, gz = 0;
            for (int zi = bz * BLOCK_STEPS; zi <= (bz + 1) * BLOCK_STEPS; ++zi)
                for (int xi = bx * BLOCK_STEPS; xi <= (bx + 1) * BLOCK_STEPS; ++xi) {
                    const int v = h[zi * R + xi];
                    if (v > m) m = (uint16_t)v;
                    if (xi < (bx + 1) * BLOCK_STEPS) { const int dd = h[zi * R + xi + 1] - v; if ((dd < 0 ? -dd : dd) > gx) gx = dd < 0 ? -dd : dd; }
                    if (zi < (bz + 1) * BLOCK_STEPS) { const int dd = h[(zi + 1) * R + xi] - v; if ((dd < 0 ? -dd : dd) > gz) gz = dd < 0 ? -dd : dd; }
                }
            const float sx = (float)gx / MAP_HEIGHT_UNITS / HM_STEP_M, sz = (float)gz / MAP_HEIGHT_UNITS / HM_STEP_M;
            out_max[bz * WORLD_BLOCK_N + bx] = (float)m / MAP_HEIGHT_UNITS;
            if (out_slope) out_slope[bz * WORLD_BLOCK_N + bx] = sqrtf(sx * sx + sz * sz) + 0.01f;
        }
}

/* Bilinear height (same result as world_height) without divisions. */
static inline float hm_fast(const uint16_t *h, float x, float z)
{
    const float maxf = (float)(MAP_HM_RES - 1) - 0.001f;
    float fx = x * ((float)(MAP_HM_RES - 1) / 1000.0f), fz = z * ((float)(MAP_HM_RES - 1) / 1000.0f);
    fx = fx < 0.0f ? 0.0f : (fx > maxf ? maxf : fx);
    fz = fz < 0.0f ? 0.0f : (fz > maxf ? maxf : fz);
    const int ix = (int)fx, iz = (int)fz;
    const float tx = fx - (float)ix, tz = fz - (float)iz;
    const uint16_t *r0 = &h[iz * (int)MAP_HM_RES + ix], *r1 = r0 + MAP_HM_RES;
    const float a = (float)r0[0] + (float)(r0[1] - r0[0]) * tx, b = (float)r1[0] + (float)(r1[1] - r1[0]) * tx;
    return (a + (b - a) * tz) * (1.0f / MAP_HEIGHT_UNITS);
}

static void terrain_normal(const World *w, float x, float z, float n[3])
{
    const float e = HM_STEP_M;
    const float gx = (hm_fast(w->heights, x + e, z) - hm_fast(w->heights, x - e, z)) / (2.0f * e);
    const float gz = (hm_fast(w->heights, x, z + e) - hm_fast(w->heights, x, z - e)) / (2.0f * e);
    const float l = sqrtf(gx * gx + 1.0f + gz * gz);
    n[0] = -gx / l; n[1] = 1.0f / l; n[2] = -gz / l;
}

static void ray_terrain(const World *w, const float o[3], const float d[3], float max_t, RayHit *hit)
{
    if (!w->heights || !w->block_max) return;
    if (o[1] < hm_fast(w->heights, o[0], o[2])) {              /* starts underground */
        hit->kind = RAY_HIT_TERRAIN; hit->t = 0.0f; hit->collider = -1;
        hit->normal[0] = 0.0f; hit->normal[1] = 1.0f; hit->normal[2] = 0.0f;
        return;
    }
    float t = 0.0f, t_end = hit->kind ? hit->t : max_t;
    for (int k = 0; k < 3; k += 2) {                           /* clip to the map square */
        if (fabsf(d[k]) < 1e-9f) {
            if (o[k] < 0.0f || o[k] > 1000.0f) return;
            continue;
        }
        float a = (0.0f - o[k]) / d[k], b = (1000.0f - o[k]) / d[k];
        if (a > b) { const float s = a; a = b; b = s; }
        if (a > t) t = a;
        if (b < t_end) t_end = b;
    }
    if (t > t_end) return;
    const float inf = 1e30f;
    int bx = (int)((o[0] + d[0] * t) / BLOCK_M), bz = (int)((o[2] + d[2] * t) / BLOCK_M);
    if (bx > WORLD_BLOCK_N - 1) bx = WORLD_BLOCK_N - 1;
    if (bz > WORLD_BLOCK_N - 1) bz = WORLD_BLOCK_N - 1;
    if (bx < 0) bx = 0;
    if (bz < 0) bz = 0;
    const int step_x = d[0] > 0.0f ? 1 : -1, step_z = d[2] > 0.0f ? 1 : -1;
    /* Loss of clearance per metre along the ray is at most slope * horizontal + descent. */
    const float hor = sqrtf(d[0] * d[0] + d[2] * d[2]), descent = d[1] < 0.0f ? -d[1] : 0.0f;
    const float dtx = fabsf(d[0]) > 1e-9f ? BLOCK_M / fabsf(d[0]) : inf;
    const float dtz = fabsf(d[2]) > 1e-9f ? BLOCK_M / fabsf(d[2]) : inf;
    float tx = fabsf(d[0]) > 1e-9f ? ((float)(bx + (step_x > 0)) * BLOCK_M - o[0]) / d[0] : inf;
    float tz = fabsf(d[2]) > 1e-9f ? ((float)(bz + (step_z > 0)) * BLOCK_M - o[2]) / d[2] : inf;
    for (;;) {
        float t_out = tx < tz ? tx : tz;
        if (t_out > t_end) t_out = t_end;
        const float bmax = w->block_max[bz * WORLD_BLOCK_N + bx];
        const float y_in = o[1] + d[1] * t, y_out = o[1] + d[1] * t_out;
        if ((y_in < y_out ? y_in : y_out) <= bmax) {
            const float slope = w->block_slope ? w->block_slope[bz * WORLD_BLOCK_N + bx] : COLL_RAY_MAX_SLOPE;
            const float close_rate = 1.0f / (slope * hor + descent + 1e-3f);
            /* March inside the block: the step follows the clearance, which can
             * shrink by at most (COLL_RAY_MAX_SLOPE * horizontal + descent) per metre. */
            float tp = t, cp = 0.0f;
            for (float tc = t; ; ) {
                const float x = o[0] + d[0] * tc, y = o[1] + d[1] * tc, z = o[2] + d[2] * tc;
                const float clear = y - hm_fast(w->heights, x, z);
                if (clear <= 0.0f) {
                    /* Refine the crossing: false position (Illinois) on clearance, 3 steps.
                     * The ground between samples is smooth, so this lands within centimetres. */
                    float lo = tp, hi2 = tc, clo = cp > 0.0f ? cp : 1e-3f, chi = clear;
                    int side = 0;
                    for (int i = 0; i < 3 && tc > tp; ++i) {
                        const float m = hi2 - chi * (hi2 - lo) / (chi - clo);
                        const float cm = o[1] + d[1] * m - hm_fast(w->heights, o[0] + d[0] * m, o[2] + d[2] * m);
                        if (cm <= 0.0f) { hi2 = m; chi = cm; if (side == -1) clo *= 0.5f; side = -1; }
                        else            { lo = m; clo = cm; if (side == 1) chi *= 0.5f; side = 1; }
                    }
                    hit->kind = RAY_HIT_TERRAIN;
                    hit->t = hi2;
                    hit->collider = -1;
                    terrain_normal(w, o[0] + d[0] * hi2, o[2] + d[2] * hi2, hit->normal);
                    return;
                }
                if (tc >= t_out) break;
                float step = clear * close_rate;
                if (step < 0.25f) step = 0.25f;
                tp = tc;
                cp = clear;
                tc += step;
                if (tc > t_out) tc = t_out;
            }
        }
        if (t_out >= t_end) return;
        t = t_out;
        if (tx < tz) { bx += step_x; tx += dtx; if (bx < 0 || bx >= WORLD_BLOCK_N) return; }
        else         { bz += step_z; tz += dtz; if (bz < 0 || bz >= WORLD_BLOCK_N) return; }
    }
}

int world_raycast(const World *w, const float o[3], const float d[3], float max_t, unsigned flags, int terrain,
                  RayHit *hit)
{
    memset(hit, 0, sizeof *hit);
    hit->collider = -1;
    ray_colliders(w, o, d, max_t, flags, hit);
    if (terrain) ray_terrain(w, o, d, max_t, hit);             /* limited to the collider hit, if any */
    if (hit->kind)
        for (int k = 0; k < 3; ++k) hit->pos[k] = o[k] + d[k] * hit->t;
    return hit->kind;
}

/* ---- Grid builders --------------------------------------------------------- */

static int build_grid(const Collider *c, uint32_t n, int cells_n, uint16_t *first, uint16_t *count, uint16_t *idx,
                      uint32_t idx_cap)
{
    const float cell_m = 1000.0f / (float)cells_n;
    const int cells = cells_n * cells_n;
    memset(count, 0, sizeof(uint16_t) * (size_t)cells);
#define CELL(v) ((int)((v) / cell_m) < 0 ? 0 : ((int)((v) / cell_m) >= cells_n ? cells_n - 1 : (int)((v) / cell_m)))
    for (uint32_t i = 0; i < n; ++i)
        for (int cz = CELL(c[i].z0); cz <= CELL(c[i].z1); ++cz)
            for (int cx = CELL(c[i].x0); cx <= CELL(c[i].x1); ++cx) count[cz * cells_n + cx]++;
    uint32_t acc = 0;
    for (int k = 0; k < cells; ++k) { first[k] = (uint16_t)acc; acc += count[k]; count[k] = 0; }
    if (acc > idx_cap || acc > 65535u) return -1;
    for (uint32_t i = 0; i < n; ++i)
        for (int cz = CELL(c[i].z0); cz <= CELL(c[i].z1); ++cz)
            for (int cx = CELL(c[i].x0); cx <= CELL(c[i].x1); ++cx) {
                const int k = cz * cells_n + cx;
                idx[first[k] + count[k]++] = (uint16_t)i;
            }
#undef CELL
    return (int)acc;
}

int collide_build_grid(const Collider *c, uint32_t n, uint16_t *first, uint16_t *count, uint16_t *idx, uint32_t idx_cap)
{
    return build_grid(c, n, GRID_N, first, count, idx, idx_cap);
}

int collide_build_ray_grid(const Collider *c, uint32_t n, uint16_t *first, uint16_t *count, uint16_t *idx,
                           uint32_t idx_cap)
{
    return build_grid(c, n, WORLD_RGRID_N, first, count, idx, idx_cap);
}
