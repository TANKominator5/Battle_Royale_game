/* Survive Royale baker - stage 15: bot landing points (M24, PLAN.md 7.3).
 * MAP_LANDING_COUNT points spread round the towns, farms and the compound
 * (own stream FEAT_LANDING): outside the buildings, above the water, on
 * gentle ground, at least 1 m from every collider, in the walkable region.
 * The game picks 20 per match. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

#define CLEAR_M 1.0

typedef struct LBox { double x0, z0, x1, z1; int cyl; } LBox;
static LBox s_b[MAP_MAX_COLLIDERS];
static int s_n;

static int clear_of_colliders(double x, double z)
{
    for (int i = 0; i < s_n; ++i) {
        const LBox *b = &s_b[i];
        if (b->cyl) {
            const double cx = 0.5 * (b->x0 + b->x1), cz = 0.5 * (b->z0 + b->z1), r = 0.5 * (b->x1 - b->x0) + CLEAR_M;
            if ((x - cx) * (x - cx) + (z - cz) * (z - cz) < r * r) return 0;
        } else if (x > b->x0 - CLEAR_M && x < b->x1 + CLEAR_M && z > b->z0 - CLEAR_M && z < b->z1 + CLEAR_M) {
            return 0;
        }
    }
    return 1;
}

static int point_ok(const Map *m, double x, double z)
{
    if (x < 20.0 || z < 20.0 || x > 980.0 || z > 980.0) return 0;
    if (hm_bilinear(m, x, z) < MAP_SEA_LEVEL_M + 0.5) return 0;
    const double gx = hm_bilinear(m, x + 1.0, z) - hm_bilinear(m, x - 1.0, z);
    const double gz = hm_bilinear(m, x, z + 1.0) - hm_bilinear(m, x, z - 1.0);
    if (gx * gx + gz * gz > 0.6 * 0.6) return 0;
    return clear_of_colliders(x, z) && reach_ok(x, z);
}

int landing_place(const Map *m, const Bytes *coll, uint32_t ncoll, LandPt *out, MapStats *st)
{
    s_n = 0;
    for (uint32_t i = 0; i < ncoll && i < MAP_MAX_COLLIDERS; ++i) {
        const uint8_t *e = coll->p + i * MAP_COLLIDER_SIZE;
        if (!(e[MCL_FLAGS] & (MAP_COLL_MOVE | MAP_COLL_SHOT))) continue;
        LBox *b = &s_b[s_n++];
        b->x0 = (int16_t)le_rd16(e + MCL_MINX) / 16.0; b->z0 = (int16_t)le_rd16(e + MCL_MINZ) / 16.0;
        b->x1 = (int16_t)le_rd16(e + MCL_MAXX) / 16.0; b->z1 = (int16_t)le_rd16(e + MCL_MAXZ) / 16.0;
        b->cyl = e[MCL_TYPE] == MAP_COLL_CYL;
    }
    uint64_t rs = baker_stream_seed(m->seed, FEAT_LANDING);
    int n = 0;
    /* Design maps: every place first gets 2 points (small places like a cliff top or an island need more tries). */
    if (m->design)
        for (int si = 0; si < m->nsites; ++si) {
            const Site *s = &m->sites[si];
            for (int k = 0, got = 0; k < 400 && got < 2 && n < (int)MAP_LANDING_COUNT; ++k) {
                const double a = rng_unit(&rs) * 6.2831853, d = rng_unit(&rs);
                const double rad = s->r * (0.35 + 0.9 * d);
                const double x = s->x + cos(a) * rad, z = s->z + sin(a) * rad;
                if (!point_ok(m, x, z)) continue;
                int near = 0;
                for (int q = 0; q < n; ++q)
                    if ((out[q].x - x) * (out[q].x - x) + (out[q].z - z) * (out[q].z - z) < 12.0 * 12.0) near = 1;
                if (near) continue;
                LandPt *p = &out[n++];
                p->x = x; p->z = z; p->y = hm_bilinear(m, x, z); p->site = si;
                ++got;
            }
        }
    /* Round-robin over the sites; fixed draws per attempt. */
    for (int round = 0; round < 60 && n < (int)MAP_LANDING_COUNT; ++round)
        for (int si = 0; si < m->nsites && n < (int)MAP_LANDING_COUNT; ++si) {
            const Site *s = &m->sites[si];
            const double a = rng_unit(&rs) * 6.2831853, d = rng_unit(&rs);
            const double rad = m->design ? s->r * (0.35 + 0.9 * d) : s->r + 6.0 + d * 30.0;   /* design: inside the place too */
            const double x = s->x + cos(a) * rad, z = s->z + sin(a) * rad;
            if (!point_ok(m, x, z)) continue;
            int near = 0;
            for (int k = 0; k < n; ++k)
                if ((out[k].x - x) * (out[k].x - x) + (out[k].z - z) * (out[k].z - z) < 12.0 * 12.0) near = 1;
            if (near) continue;
            LandPt *p = &out[n++];
            p->x = x; p->z = z; p->y = hm_bilinear(m, x, z); p->site = si;
        }
    st->landing = n;
    st->landing_site_min = 999;
    for (int si = 0; si < m->nsites; ++si) {
        int c = 0;
        for (int i = 0; i < n; ++i) c += out[i].site == si;
        if (c < st->landing_site_min) st->landing_site_min = c;
        if (getenv("BAKER_DEBUG")) fprintf(stderr, "landing site %d (%s): %d\n", si, m->sites[si].name, c);
    }
    st->landing_bad = 0;
    for (int i = 0; i < n; ++i) if (!point_ok(m, out[i].x, out[i].z)) st->landing_bad++;
    return n;
}
