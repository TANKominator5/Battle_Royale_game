/* Survive Royale - collision queries (see collide.h). */
#include "world/collide.h"

#include <math.h>
#include <string.h>

#include "config.h"

/* The locked map stores collision shapes and building owners, not a
 * material per triangle. Match the building types in baker/buildings.c. */
int impact_surface(const World *w, const RayHit *hit)
{
    if (hit->kind == RAY_HIT_TERRAIN) return IMPACT_DIRT;
    if (hit->kind != RAY_HIT_COLLIDER) return IMPACT_NONE;
    const Collider *c = &w->colliders[hit->collider];
    if (c->flags & MAP_COLL_DOOR) return IMPACT_WOOD;
    if (c->flags & MAP_COLL_FLOOR) return IMPACT_STONE;
    if (c->owner < w->nhouses) {
        switch (w->houses[c->owner].type) {
        case 4: case 9: return IMPACT_WOOD;             /* barn, cabin */
        case 5: case 14: case 15: return IMPACT_METAL; /* shed, hangar, warehouse */
        }
    }
    /* Pine trunks are tall, narrow cylinders; rocks are squat. */
    if (c->type == MAP_COLL_CYL && c->y1 - c->y0 > 12.0f * c->r) return IMPACT_WOOD;
    return IMPACT_STONE;
}

#define GRID_N      ((int)MAP_GRID_COUNT)
#define BLOCK_STEPS 8                                   /* heightmap steps per terrain block */
#define HM_STEP_M   (1000.0f / (float)(MAP_HM_RES - 1))
#define BLOCK_M     (HM_STEP_M * (float)BLOCK_STEPS)    /* 15.625 m */

/* Per-query stamps: each collider is tested once even if listed in several cells. */
static uint16_t s_stamp[MAP_MAX_COLLIDERS];
static uint16_t s_query;

static uint16_t s_gstamp[MAP_MAX_HOUSES];               /* building groups, same query counter */

static uint16_t next_query(void)
{
    if (++s_query == 0) {                               /* wrapped: clear the stamps */
        memset(s_stamp, 0, sizeof s_stamp);
        memset(s_gstamp, 0, sizeof s_gstamp);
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

/* ---- Roofs (M21: parachute landings) -------------------------------------- */

#define ROOF_FLAGS (MAP_COLL_SHOT | MAP_COLL_CAMERA)

static int is_roof_box(const Collider *c)
{
    return c->type == MAP_COLL_BOX && c->flags == ROOF_FLAGS && c->owner != MAP_COLL_OWNER_NONE;
}

void collider_mark_roof(Collider *c)
{
    if (is_roof_box(c) && c->y1 - c->y0 < 0.3f) c->flags |= MAP_COLL_FLOOR;   /* flat slab: walkable */
}

int collide_gable_roof(const World *w, float x, float z, float *top, float *dx, float *dz)
{
    if (!w->ncolliders) return 0;
    const int cell = cell_of(z) * GRID_N + cell_of(x);
    const uint16_t *idx = w->grid_idx + w->grid_first[cell];
    const uint32_t n = w->grid_count[cell];
    int found = 0;
    float best = -1e9f;
    for (uint32_t k = 0; k < n; ++k) {
        const Collider *lo = &w->colliders[idx[k]];
        if (!is_roof_box(lo) || lo->y1 - lo->y0 < 0.3f) continue;
        if (x < lo->x0 || x > lo->x1 || z < lo->z0 || z > lo->z1) continue;
        const Collider *up = 0;                          /* the ridge box stacked on this one */
        for (uint32_t j = 0; j < n && !up; ++j) {
            const Collider *u = &w->colliders[idx[j]];
            if (u != lo && is_roof_box(u) && u->owner == lo->owner && fabsf(u->y0 - lo->y1) < 0.05f) up = u;
        }
        if (!up) continue;                               /* this is the ridge box itself */
        const float ex = (lo->x1 - lo->x0) * 0.5f, ez = (lo->z1 - lo->z0) * 0.5f;
        const float cx = (lo->x0 + lo->x1) * 0.5f, cz = (lo->z0 + lo->z1) * 0.5f;
        const int span_z = (up->z1 - up->z0) < (lo->z1 - lo->z0) * 0.75f;   /* the ridge box is narrow across the span */
        const float s = span_z ? fabsf(z - cz) : fabsf(x - cx), L = span_z ? ez : ex;
        float t = lo->y0 + (up->y1 - lo->y0) * (1.0f - s / L);
        if (t < lo->y0) t = lo->y0;
        if (t <= best) continue;
        best = t;
        found = 1;
        *dx = span_z ? 0.0f : (x >= cx ? 1.0f : -1.0f);
        *dz = span_z ? (z >= cz ? 1.0f : -1.0f) : 0.0f;
    }
    if (found) *top = best;
    return found;
}

/* ---- Window vault ---------------------------------------------------------- */

/* Is a character cylinder free here (collide_resolve would move it at most a little)? */
static int spot_free(const World *w, float x, float z, float feet_y, float height, float radius)
{
    float px = x, pz = z;
    return !collide_resolve(w, &px, &pz, feet_y, height, radius) || fabsf(px - x) + fabsf(pz - z) <= 0.15f;
}

int collide_find_window(const World *w, float x, float feet_y, float z, float yaw_deg, WindowHit *out)
{
    if (!w->ncolliders) return 0;
    const float ya = yaw_deg * 0.017453293f, fx = sinf(ya), fz = -cosf(ya);
    /* Candidate panes from every grid cell the reach touches (a window just
     * across a 31.25 m cell border was missed before M31b). */
    enum { MAXC = 24 };
    uint16_t cand[MAXC];
    int nc = 0;
    const float rr = VAULT_REACH_M + 0.5f;
    for (int gz = cell_of(z - rr); gz <= cell_of(z + rr); ++gz)
        for (int gx = cell_of(x - rr); gx <= cell_of(x + rr); ++gx) {
            const int cell = gz * GRID_N + gx;
            const uint16_t *idx = w->grid_idx + w->grid_first[cell];
            for (uint32_t k = 0; k < w->grid_count[cell] && nc < MAXC; ++k) {
                const Collider *c = &w->colliders[idx[k]];
                if (c->type != MAP_COLL_BOX || c->flags != MAP_COLL_CAMERA || c->owner == MAP_COLL_OWNER_NONE) continue;
                if (c->x1 < x - rr || c->x0 > x + rr || c->z1 < z - rr || c->z0 > z + rr) continue;
                int dup = 0;
                for (int j = 0; j < nc; ++j) dup |= cand[j] == idx[k];
                if (!dup) cand[nc++] = idx[k];
            }
        }
    float best = 1e9f;
    int found = 0;
    for (int k = 0; k < nc; ++k) {
        const Collider *c = &w->colliders[cand[k]];
        const float rise = c->y0 - feet_y;
        if (rise < VAULT_SILL_MIN_M || rise > VAULT_SILL_MAX_M || c->y1 - c->y0 < VAULT_OPEN_MIN_M) continue;
        const float ex = c->x1 - c->x0, ez = c->z1 - c->z0;
        const int thin_x = ex < ez;                       /* the pane lies across x: the wall normal is x */
        const float width = thin_x ? ez : ex;
        if (width < VAULT_WIDTH_MIN_M) continue;
        const float cx = (c->x0 + c->x1) * 0.5f, cz = (c->z0 + c->z1) * 0.5f;
        const float half_t = (thin_x ? ex : ez) * 0.5f;
        const float d = thin_x ? x - cx : z - cz;         /* signed distance to the pane plane */
        const float lat = thin_x ? z - cz : x - cx;       /* along the wall */
        if (fabsf(d) > VAULT_REACH_M + half_t || fabsf(d) < half_t) continue;
        if (fabsf(lat) > width * 0.5f + 0.15f) continue;
        const float nx = thin_x ? (d > 0.0f ? -1.0f : 1.0f) : 0.0f, nz = thin_x ? 0.0f : (d > 0.0f ? -1.0f : 1.0f);
        if (fx * nx + fz * nz < VAULT_FACING_COS) continue;   /* must face the window */
        if (fabsf(d) >= best) continue;
        float l = lat;                                    /* go through square, the shoulders inside the jambs */
        float lim = width * 0.5f - VAULT_BODY_HALF_M;
        if (lim < 0.0f) lim = 0.0f;
        if (l > lim) l = lim;
        if (l < -lim) l = -lim;
        const float dist = half_t + VAULT_LAND_M;
        const float tx = thin_x ? cx + nx * dist : cx + l, tz = thin_x ? cz + l : cz + nz * dist;
        /* Over the sill: room for the bent body just beyond the wall and at the landing point. */
        const float mx = thin_x ? cx + nx * (half_t + 0.3f) : cx + l, mz = thin_x ? cz + l : cz + nz * (half_t + 0.3f);
        const float over_y = c->y0 + VAULT_CLEAR_M, over_h = VAULT_TUCK_H_M - COLL_STEP_M;
        if (!spot_free(w, mx, mz, over_y, over_h, PLAYER_RADIUS_M * 0.7f) ||
            !spot_free(w, tx, tz, over_y, over_h, PLAYER_RADIUS_M * 0.8f))
            continue;
        /* The ground or floor beyond (not above the sill: that would be a wall of earth). */
        float g = world_height(w, tx, tz);
        if (g > c->y0 + 0.3f || MAP_SEA_LEVEL_M - g > PLAYER_WADE_MAX_M) continue;
        const float f = collide_floor_top(w, tx, tz, c->y0 + 0.3f);
        if (f > g) g = f;
        /* A short drop ends standing there: the whole body must fit (not under a stair flight). */
        if (c->y0 - g <= VAULT_DROP_MAX_M && !spot_free(w, tx, tz, g, PLAYER_HEIGHT_M, PLAYER_RADIUS_M)) continue;
        best = fabsf(d);
        out->to[0] = tx; out->to[1] = g; out->to[2] = tz;
        out->sill = c->y0;
        out->top = c->y1;
        out->nx = nx; out->nz = nz;
        out->pane = cand[k];
        found = 1;
    }
    return found;
}

/* ---- Character push-out --------------------------------------------------- */

/* An opening or open door leaf (its closed blocker is switched off) is a thin
 * wall from the hinge at the leaf's current angle: push the circle off it. */
static int push_door_leaves(const World *w, float *px, float *pz, float feet_y, float height, float radius)
{
    if (!w->door_angle || !w->coll_off) return 0;
    int pushed = 0;
    const float rr = radius + 0.5f * MAP_DOOR_THICK_M;
    for (int i = 0; i < w->ndoors; ++i) {
        const MapDoor *d = &w->doors[i];
        if (!w->coll_off[d->coll]) continue;                  /* closed: the baked blocker does it */
        if (d->y + d->h <= feet_y + COLL_STEP_M || d->y >= feet_y + height) continue;
        const float ex = *px - d->hx, ez = *pz - d->hz, reach = d->w + rr;
        if (ex * ex + ez * ez > reach * reach) continue;
        const float cx = d->dir_closed == 0 ? 1.0f : (d->dir_closed == 2 ? -1.0f : 0.0f);
        const float cz = d->dir_closed == 1 ? 1.0f : (d->dir_closed == 3 ? -1.0f : 0.0f);
        const float ox = d->dir_open == 0 ? 1.0f : (d->dir_open == 2 ? -1.0f : 0.0f);
        const float oz = d->dir_open == 1 ? 1.0f : (d->dir_open == 3 ? -1.0f : 0.0f);
        const float a = w->door_angle[i] * 3.14159265f / 180.0f, ca = cosf(a), sa = sinf(a);
        const float ux = cx * ca + ox * sa, uz = cz * ca + oz * sa;
        float t = ex * ux + ez * uz;
        if (t < 0.0f) t = 0.0f;
        if (t > d->w) t = d->w;
        const float dx = ex - ux * t, dz = ez - uz * t, d2 = dx * dx + dz * dz;
        if (d2 >= rr * rr) continue;
        if (d2 < 1e-10f) {                                    /* on the leaf line: leave sideways */
            *px += -uz * rr; *pz += ux * rr;
        } else {
            const float dd = sqrtf(d2), k = (rr - dd) / dd;
            *px += dx * k; *pz += dz * k;
        }
        pushed = 1;
    }
    return pushed;
}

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
                    if (!(c->flags & MAP_COLL_MOVE) || (w->coll_off && w->coll_off[i])) continue;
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
        if (push_door_leaves(w, px, pz, feet_y, height, radius)) pushed = 1;
        if (!pushed) break;
        moved = 1;
    }
    return moved;
}

float collide_floor_top(const World *w, float x, float z, float limit)
{
    float best = -1e9f;
    if (!w->ncolliders) return best;
    const int cell = cell_of(z) * GRID_N + cell_of(x);
    const uint16_t *idx = w->grid_idx + w->grid_first[cell];
    const float m = 0.15f;                               /* stand on an edge with the centre just off it */
    for (uint32_t k = 0; k < w->grid_count[cell]; ++k) {
        const Collider *c = &w->colliders[idx[k]];
        if (!(c->flags & MAP_COLL_FLOOR) || c->y1 > limit || c->y1 <= best) continue;
        if (x >= c->x0 - m && x <= c->x1 + m && z >= c->z0 - m && z <= c->z1 + m) best = c->y1;
    }
    return best;
}

/* ---- Ray vs collider ------------------------------------------------------- */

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

typedef struct RayCtx {
    const World *w;
    const float *o, *d;
    float ux, uz, max_t;
    float inv[3];                  /* 1/d per axis (0 where the ray is parallel: see par) */
    int par[3];                    /* axis k parallel to the ray */
    int vertical;
    unsigned flags;
    uint16_t q;
    RayHit *hit;
} RayCtx;

/* ray_box with the inverse direction precomputed once per ray (M14b: towns
 * test dozens of wall pieces per ray, the three divisions dominated). */
static int ray_box_inv(const Collider *c, const RayCtx *r, float max_t, float *t_out, float n[3])
{
    const float lo[3] = { c->x0, c->y0, c->z0 }, hi[3] = { c->x1, c->y1, c->z1 };
    const float *o = r->o;
    float t0 = 0.0f, t1 = max_t;
    int axis = -1;
    float sign = 0.0f;
    for (int k = 0; k < 3; ++k) {
        if (r->par[k]) {
            if (o[k] < lo[k] || o[k] > hi[k]) return 0;
            continue;
        }
        float a = (lo[k] - o[k]) * r->inv[k], b = (hi[k] - o[k]) * r->inv[k], s = -1.0f;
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

/* Quick rejection: does the ray's xz line miss the bounding circle, or is it behind? */
static inline int line_misses(const RayCtx *r, float cx, float cz, float rb)
{
    if (r->vertical) return 0;
    const float ex = cx - r->o[0], ez = cz - r->o[2];
    const float perp = ex * r->uz - ez * r->ux, along = ex * r->ux + ez * r->uz;
    return perp > rb || perp < -rb || along < -rb;
}

/* Exact test of collider i (after the quick rejection). */
static void ray_test(const RayCtx *r, uint16_t i)
{
    const Collider *c = &r->w->colliders[i];
    if (r->w->coll_off && r->w->coll_off[i]) return;
    float th, n[3];
    RayHit *hit = r->hit;
    const float lim = hit->kind ? hit->t : r->max_t;
    const int got = c->type == MAP_COLL_CYL ? ray_cyl(c, r->o, r->d, lim, &th, n) : ray_box_inv(c, r, lim, &th, n);
    if (got && (!hit->kind || th < hit->t)) {
        hit->kind = RAY_HIT_COLLIDER;
        hit->t = th;
        hit->collider = (int)i;
        hit->normal[0] = n[0]; hit->normal[1] = n[1]; hit->normal[2] = n[2];
    }
}

/* Colliders that span several ray cells are tested once per query. */
static void ray_full(const RayCtx *r, uint16_t i)
{
    if (s_stamp[i] == r->q) return;
    s_stamp[i] = r->q;
    ray_test(r, i);
}

/* Does the segment [0, lim] touch the box (origin inside counts)? */
static int seg_box(const float *b, const RayCtx *r, float lim)
{
    const float *o = r->o;
    float t0 = 0.0f, t1 = lim;
    for (int k = 0; k < 3; ++k) {
        if (r->par[k]) {
            if (o[k] < b[k] || o[k] > b[3 + k]) return 0;
            continue;
        }
        float a = (b[k] - o[k]) * r->inv[k], c = (b[3 + k] - o[k]) * r->inv[k];
        if (a > c) { const float t = a; a = c; c = t; }
        if (a > t0) t0 = a;
        if (c < t1) t1 = c;
        if (t0 > t1) return 0;
    }
    return 1;
}

static void ray_colliders(const World *w, const float o[3], const float d[3], float max_t, unsigned flags, RayHit *hit)
{
    if (!w->ncolliders || !flags || !w->rgrid_first) return;
    RayCtx r;
    r.w = w; r.o = o; r.d = d; r.max_t = max_t; r.flags = flags; r.hit = hit;
    r.q = next_query();
    /* xz direction for the cheap rejection (perpendicular distance to the ray line). */
    const float hor = sqrtf(d[0] * d[0] + d[2] * d[2]);
    r.vertical = hor < 1e-6f;
    r.ux = r.vertical ? 0.0f : d[0] / hor;
    r.uz = r.vertical ? 0.0f : d[2] / hor;
    for (int k = 0; k < 3; ++k) {
        r.par[k] = fabsf(d[k]) < 1e-9f;
        r.inv[k] = r.par[k] ? 0.0f : 1.0f / d[k];
    }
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
        const RayEntry *ent = w->rgrid_ent + w->rgrid_first[cell];
        const uint32_t cnt = w->rgrid_count[cell];
        for (uint32_t k = 0; k < cnt; ++k) {
            const RayEntry *e = &ent[k];
            if (!(e->flags & flags) || line_misses(&r, e->cx, e->cz, e->rb)) continue;
            if (e->idx & 0x8000u) {                            /* a building: its box first */
                const uint16_t g = (uint16_t)(e->idx & 0x7FFFu);
                if (s_gstamp[g] == r.q) continue;
                s_gstamp[g] = r.q;
                if (!seg_box(&w->group_box[g * 6u], &r, hit->kind ? hit->t : max_t)) continue;
                if (w->rblock) {                                   /* runs with a joint box */
                    const RayBlock *b = w->rblock + w->group_blk_first[g];
                    for (uint16_t j = 0, nb = w->group_blk_count[g]; j < nb; ++j, ++b) {
                        if (!(b->flags & flags) || !seg_box(b->box, &r, hit->kind ? hit->t : max_t)) continue;
                        for (uint16_t i = b->first; i < b->first + b->count; ++i) {
                            const Collider *c = &w->colliders[i];
                            if ((c->flags & flags) && !line_misses(&r, c->cx, c->cz, c->rb)) ray_test(&r, i);
                        }
                    }
                    continue;
                }
                const uint16_t f0 = w->group_first[g], n = w->group_count[g];
                for (uint16_t i = 0; i < n; ++i) {
                    const Collider *c = &w->colliders[f0 + i];
                    if ((c->flags & flags) && !line_misses(&r, c->cx, c->cz, c->rb)) ray_test(&r, (uint16_t)(f0 + i));
                }
                continue;
            }
            ray_full(&r, e->idx);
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

static int build_grid(const Collider *c, uint32_t n, int cells_n, const int16_t *grp, const float *gbox, int ng,
                      uint16_t *first, uint16_t *count, uint16_t *idx, uint32_t idx_cap)
{
    const float cell_m = 1000.0f / (float)cells_n;
    const int cells = cells_n * cells_n;
    memset(count, 0, sizeof(uint16_t) * (size_t)cells);
#define CELL(v) ((int)((v) / cell_m) < 0 ? 0 : ((int)((v) / cell_m) >= cells_n ? cells_n - 1 : (int)((v) / cell_m)))
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            uint32_t acc = 0;
            for (int k = 0; k < cells; ++k) { first[k] = (uint16_t)acc; acc += count[k]; count[k] = 0; }
            if (acc > idx_cap || acc > 65535u) return -1;
        }
        for (uint32_t i = 0; i < n; ++i) {
            if (grp && grp[i] >= 0) continue;                 /* listed through its building */
            for (int cz = CELL(c[i].z0); cz <= CELL(c[i].z1); ++cz)
                for (int cx = CELL(c[i].x0); cx <= CELL(c[i].x1); ++cx) {
                    const int k = cz * cells_n + cx;
                    if (pass == 1) idx[first[k] + count[k]] = (uint16_t)i;
                    count[k]++;
                }
        }
        for (int g = 0; g < ng; ++g) {
            const float *b = &gbox[g * 6];
            for (int cz = CELL(b[2]); cz <= CELL(b[5]); ++cz)
                for (int cx = CELL(b[0]); cx <= CELL(b[3]); ++cx) {
                    const int k = cz * cells_n + cx;
                    if (pass == 1) idx[first[k] + count[k]] = (uint16_t)(0x8000u | (unsigned)g);
                    count[k]++;
                }
        }
    }
#undef CELL
    uint32_t total = 0;
    for (int k = 0; k < cells; ++k) total += count[k];
    return (int)total;
}

int collide_build_grid(const Collider *c, uint32_t n, uint16_t *first, uint16_t *count, uint16_t *idx, uint32_t idx_cap)
{
    return build_grid(c, n, GRID_N, NULL, NULL, 0, first, count, idx, idx_cap);
}

int collide_build_ray_blocks(const Collider *c, const uint16_t *group_first, const uint16_t *group_count, int ngroups,
                             RayBlock *blk, uint16_t *blk_first, uint16_t *blk_count, uint32_t cap)
{
    uint32_t nb = 0;
    for (int g = 0; g < ngroups; ++g) {
        blk_first[g] = (uint16_t)nb;
        blk_count[g] = 0;
        for (uint32_t k = 0; k < group_count[g]; k += WORLD_RBLOCK_PIECES) {
            if (nb >= cap) return -1;
            RayBlock *b = &blk[nb++];
            const uint32_t f = group_first[g] + k;
            const uint32_t m = group_count[g] - k < WORLD_RBLOCK_PIECES ? group_count[g] - k : WORLD_RBLOCK_PIECES;
            b->first = (uint16_t)f; b->count = (uint16_t)m; b->flags = 0; b->pad = 0;
            b->box[0] = b->box[1] = b->box[2] = 1e9f;
            b->box[3] = b->box[4] = b->box[5] = -1e9f;
            for (uint32_t i = f; i < f + m; ++i) {
                const Collider *q = &c[i];
                b->flags = (uint16_t)(b->flags | q->flags);
                if (q->x0 < b->box[0]) b->box[0] = q->x0;
                if (q->y0 < b->box[1]) b->box[1] = q->y0;
                if (q->z0 < b->box[2]) b->box[2] = q->z0;
                if (q->x1 > b->box[3]) b->box[3] = q->x1;
                if (q->y1 > b->box[4]) b->box[4] = q->y1;
                if (q->z1 > b->box[5]) b->box[5] = q->z1;
            }
            blk_count[g]++;
        }
    }
    return (int)nb;
}

int collide_build_ray_grid(const Collider *c, uint32_t n, const int16_t *coll_group, const float *group_box,
                           int ngroups, uint16_t *first, uint16_t *count, uint16_t *idx_scratch, RayEntry *ent,
                           uint32_t cap)
{
    const int total = build_grid(c, n, WORLD_RGRID_N, coll_group, group_box, ngroups, first, count, idx_scratch, cap);
    if (total < 0) return total;
    for (int k = 0; k < total; ++k) {
        const uint16_t e = idx_scratch[k];
        RayEntry *r = &ent[k];
        r->idx = e;
        if (e & 0x8000u) {
            const int g = e & 0x7FFF;
            const float *b = &group_box[g * 6];
            const float hx = 0.5f * (b[3] - b[0]), hz = 0.5f * (b[5] - b[2]);
            r->cx = 0.5f * (b[0] + b[3]); r->cz = 0.5f * (b[2] + b[5]);
            r->rb = sqrtf(hx * hx + hz * hz);
            r->flags = 0;
            for (uint32_t i = 0; i < n; ++i) if (coll_group && coll_group[i] == g) r->flags |= c[i].flags;
        } else {
            r->cx = c[e].cx; r->cz = c[e].cz; r->rb = c[e].rb; r->flags = c[e].flags;
        }
    }
    return total;
}
