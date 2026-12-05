/* Survive Royale baker - stage 2: water (PLAN.md 6.1).
 * One sea along a random map edge (noisy coastline 35..145 m in, sloping
 * seabed) and, with 70 % probability, one inland lake in the lowest of 64
 * candidate spots. Both share the single water plane at MAP_SEA_LEVEL_M, so
 * the game draws one flat surface. Own stream FEAT_WATER. */
#include <math.h>

#include "baker.h"

#define SEABED_M   (MAP_SEA_LEVEL_M - 5.5)
#define LAKEBED_M  (MAP_SEA_LEVEL_M - 3.5)
#define ISLAND_BAND_M 60.0

static double edge_dist(int edge, double x, double z, double *along)
{
    switch (edge) {
    case 0:  *along = x; return z;              /* north: z = 0 */
    case 1:  *along = z; return 1000.0 - x;     /* east */
    case 2:  *along = x; return 1000.0 - z;     /* south */
    default: *along = z; return x;              /* west */
    }
}

void water_apply(Map *m)
{
    uint64_t rs = baker_stream_seed(m->seed, FEAT_WATER);
    m->coast_edge = (int)(rng_next(&rs) % 4u);
    const uint32_t salt_coast = (uint32_t)rng_next(&rs), salt_lake = (uint32_t)rng_next(&rs);

    /* Sea: blend towards the seabed within ~80 m of a noisy coastline. */
    for (int zi = 0; zi < HM_N; ++zi)
        for (int xi = 0; xi < HM_N; ++xi) {
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
            double along;
            const double d = edge_dist(m->coast_edge, x, z, &along);
            const double c = 90.0 + (noise2(along / 160.0, 0.5, salt_coast) * 0.7 +
                                     noise2(along / 55.0, 7.5, salt_coast) * 0.3 - 0.5) * 110.0;
            if (d > c + 80.0) continue;
            const double w = smooth01((d - (c - 45.0)) / 125.0);
            double *h = &m->h[zi * HM_N + xi];
            *h = SEABED_M + (*h - SEABED_M) * w;
        }

    /* Island (M14 polish): every other edge also slopes down to a beach and a deep
     * seabed at the border, so the map ends in water on all sides (no cliff over
     * nothing from the helicopter) and the sea apron rings the whole map. */
    for (int zi = 0; zi < HM_N; ++zi)
        for (int xi = 0; xi < HM_N; ++xi) {
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
            double d = x;
            if (z < d) d = z;
            if (1000.0 - x < d) d = 1000.0 - x;
            if (1000.0 - z < d) d = 1000.0 - z;
            if (d >= ISLAND_BAND_M) continue;
            const double w = smooth01(d / ISLAND_BAND_M);
            double *h = &m->h[zi * HM_N + xi];
            const double target = SEABED_M + (*h - SEABED_M) * w;
            if (target < *h) *h = target;
        }

    /* Lake: lowest of 64 candidates far from the coast and the other edges. */
    m->has_lake = rng_unit(&rs) < 0.7;
    double best_h = 1e9, bx = 0.0, bz = 0.0;
    for (int k = 0; k < 64; ++k) {
        const double x = 150.0 + rng_unit(&rs) * 700.0, z = 150.0 + rng_unit(&rs) * 700.0;
        double along;
        if (edge_dist(m->coast_edge, x, z, &along) < 300.0) continue;
        const double h = h_bilinear(m, x, z);
        if (h < best_h) { best_h = h; bx = x; bz = z; }
    }
    const double r = 38.0 + rng_unit(&rs) * 22.0;
    if (best_h > 1e8) m->has_lake = 0;
    if (!m->has_lake) return;
    m->lake_x = bx; m->lake_z = bz; m->lake_r = r;
    const int i0 = (int)((bx - 2.0 * r) / HM_STEP_M), i1 = (int)((bx + 2.0 * r) / HM_STEP_M) + 1;
    const int j0 = (int)((bz - 2.0 * r) / HM_STEP_M), j1 = (int)((bz + 2.0 * r) / HM_STEP_M) + 1;
    for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
        for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M, dx = x - bx, dz = z - bz;
            const double dn = sqrt(dx * dx + dz * dz) / r + (noise2(x / 28.0, z / 28.0, salt_lake) - 0.5) * 0.4;
            if (dn > 1.8) continue;
            const double w = smooth01((dn - 0.6) / 1.0);
            double *h = &m->h[zi * HM_N + xi];
            *h = LAKEBED_M + (*h - LAKEBED_M) * w;
        }
}
