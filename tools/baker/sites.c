/* Survive Royale baker - stage 3: sites, stage 5a: pads (PLAN.md 6.1).
 * Towns: 4..6 by Poisson-disk over a fixed list of 4096 candidates from the
 * SITES stream (no RNG spent on rejection): mean slope < 8 deg and >= 3 m
 * above water within 50 m, 180 m spacing, 60 m from the edges.
 * Compound: the flattest 90 x 90 m square (scan every 8 m), >= 3 m above
 * water, >= 200 m (centre to centre) from every town.
 * Pads: towns flatten to their mean height within 45 m (blend to 75 m);
 * the compound flattens its square (blend 30 m). */
#include <math.h>
#include <string.h>

#include "baker.h"

#define TOWN_CHECK_R   58.0
#define TOWN_PAD_R     58.0
#define TOWN_BLEND_M   30.0
#define TOWN_SPACING   180.0
#define EDGE_MARGIN    60.0
#define SLOPE_MAX      0.1405     /* tan(8 deg) */
#define DRY_MARGIN_M   3.0
#define COMP_HALF      45.0
#define COMP_BLEND_M   30.0
#define COMP_FROM_TOWN 200.0
#define CANDIDATES     4096

/* Mean gradient + minimum height over a disc (samples every 2nd step). */
static void disc_stats(const Map *m, double cx, double cz, double r, double *mean_slope, double *h_min, double *h_mean)
{
    const int i0 = (int)((cx - r) / HM_STEP_M), i1 = (int)((cx + r) / HM_STEP_M);
    const int j0 = (int)((cz - r) / HM_STEP_M), j1 = (int)((cz + r) / HM_STEP_M);
    double gs = 0.0, hs = 0.0, lo = 1e9;
    int n = 0;
    for (int zi = j0; zi <= j1; zi += 2)
        for (int xi = i0; xi <= i1; xi += 2) {
            if (xi < 1 || zi < 1 || xi >= HM_N - 1 || zi >= HM_N - 1) continue;
            const double dx = xi * HM_STEP_M - cx, dz = zi * HM_STEP_M - cz;
            if (dx * dx + dz * dz > r * r) continue;
            const double *h = &m->h[zi * HM_N + xi];
            const double gx = (h[1] - h[-1]) / (2.0 * HM_STEP_M), gz = (h[(int)HM_N] - h[-(int)HM_N]) / (2.0 * HM_STEP_M);
            gs += sqrt(gx * gx + gz * gz);
            hs += h[0];
            if (h[0] < lo) lo = h[0];
            ++n;
        }
    *mean_slope = n ? gs / n : 1e9;
    *h_min = lo;
    *h_mean = n ? hs / n : 0.0;
}

void sites_place(Map *m)
{
    uint64_t rs = baker_stream_seed(m->seed, FEAT_SITES);
    const int want = 4 + (int)(rng_next(&rs) % 3u);
    static double cand[CANDIDATES][2];
    for (int k = 0; k < CANDIDATES; ++k) {
        cand[k][0] = EDGE_MARGIN + rng_unit(&rs) * (1000.0 - 2.0 * EDGE_MARGIN);
        cand[k][1] = EDGE_MARGIN + rng_unit(&rs) * (1000.0 - 2.0 * EDGE_MARGIN);
    }
    m->nsites = 0;
    for (int k = 0; k < CANDIDATES && m->nsites < want; ++k) {
        const double x = cand[k][0], z = cand[k][1];
        int far = 1;
        for (int s = 0; s < m->nsites && far; ++s) {
            const double dx = x - m->sites[s].x, dz = z - m->sites[s].z;
            if (dx * dx + dz * dz < TOWN_SPACING * TOWN_SPACING) far = 0;
        }
        if (!far) continue;
        double slope, lo, mean;
        disc_stats(m, x, z, TOWN_CHECK_R, &slope, &lo, &mean);
        if (slope >= SLOPE_MAX || lo < MAP_SEA_LEVEL_M + DRY_MARGIN_M) continue;
        Site *st = &m->sites[m->nsites++];
        st->x = x; st->z = z; st->r = TOWN_PAD_R; st->type = MAP_SITE_TOWN;
        st->slope = slope;                         /* before flattening (M13 check) */
        disc_stats(m, x, z, 30.0, &slope, &lo, &st->y);
    }

    /* Compound: flattest square. */
    double best = 1e9, bx = 0.0, bz = 0.0, by = 0.0;
    for (double cz = EDGE_MARGIN + COMP_HALF; cz <= 1000.0 - EDGE_MARGIN - COMP_HALF; cz += 8.0)
        for (double cx = EDGE_MARGIN + COMP_HALF; cx <= 1000.0 - EDGE_MARGIN - COMP_HALF; cx += 8.0) {
            int ok = 1;
            for (int s = 0; s < m->nsites && ok; ++s) {
                const double dx = cx - m->sites[s].x, dz = cz - m->sites[s].z;
                if (dx * dx + dz * dz < COMP_FROM_TOWN * COMP_FROM_TOWN) ok = 0;
            }
            if (!ok) continue;
            const int i0 = (int)((cx - COMP_HALF) / HM_STEP_M), i1 = (int)((cx + COMP_HALF) / HM_STEP_M);
            const int j0 = (int)((cz - COMP_HALF) / HM_STEP_M), j1 = (int)((cz + COMP_HALF) / HM_STEP_M);
            double lo = 1e9, hi = -1e9, sum = 0.0;
            int n = 0;
            for (int zi = j0; zi <= j1; zi += 2)
                for (int xi = i0; xi <= i1; xi += 2) {
                    const double h = m->h[zi * HM_N + xi];
                    if (h < lo) lo = h;
                    if (h > hi) hi = h;
                    sum += h;
                    ++n;
                }
            if (lo < MAP_SEA_LEVEL_M + DRY_MARGIN_M) continue;
            if (hi - lo < best) { best = hi - lo; bx = cx; bz = cz; by = sum / n; }
        }
    if (best < 1e8 && m->nsites < (int)MAP_MAX_SITES) {
        Site *st = &m->sites[m->nsites++];
        st->x = bx; st->z = bz; st->r = COMP_HALF; st->y = by; st->type = MAP_SITE_COMPOUND;
        st->slope = best / (2.0 * COMP_HALF);
    }
}

void pads_apply(Map *m)
{
    for (int s = 0; s < m->nsites; ++s) {
        const Site *st = &m->sites[s];
        if (m->design && !st->pad) continue;                 /* hills, quarry, ruins keep their shape */
        const int comp = st->type == MAP_SITE_COMPOUND;
        const double blend = comp ? COMP_BLEND_M : TOWN_BLEND_M, reach = st->r + blend;
        const int i0 = (int)((st->x - reach) / HM_STEP_M) - 1, i1 = (int)((st->x + reach) / HM_STEP_M) + 1;
        const int j0 = (int)((st->z - reach) / HM_STEP_M) - 1, j1 = (int)((st->z + reach) / HM_STEP_M) + 1;
        for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
            for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
                const double dx = xi * HM_STEP_M - st->x, dz = zi * HM_STEP_M - st->z;
                double d;
                if (comp) {
                    const double ax = dx < 0.0 ? -dx : dx, az = dz < 0.0 ? -dz : dz;
                    d = ax > az ? ax : az;
                } else {
                    d = sqrt(dx * dx + dz * dz);
                }
                if (d >= reach || (m->design && m->wclass[zi * HM_N + xi])) continue;   /* never fill water */
                const double w = d <= st->r ? 1.0 : smooth01((reach - d) / blend);
                double *h = &m->h[zi * HM_N + xi];
                *h += (st->y - *h) * w;
            }
    }
}
