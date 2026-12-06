/* Survive Royale baker - stage 14: helicopter flight paths (M20, PLAN.md 6.1).
 * MAP_FLIGHT_COUNT straight lines across the island at FLIGHT_ALT_M; the game
 * picks one per match. A candidate passes if it crosses >= 450 m of land and
 * passes within 150 m of >= 2 POIs (towns or the compound); accepted lines
 * must differ from each other (angle >= 20 deg or offset >= 120 m). Own
 * stream FEAT_FLIGHT, two draws per candidate (no RNG spent on rejection). */
#include <math.h>

#include "baker.h"

#define CANDIDATES   400
#define HALF_LEN_M   760.0           /* from the line's centre point: starts and ends over the sea */
#define POI_DIST_M   150.0
#define MIN_LAND_M   450.0

int flight_paths(const Map *m, FlightPath *out, MapStats *st)
{
    uint64_t rs = baker_stream_seed(m->seed, FEAT_FLIGHT);
    int n = 0;
    for (int k = 0; k < CANDIDATES && n < MAP_FLIGHT_COUNT; ++k) {
        const double ang = rng_unit(&rs) * 3.14159265358979, off = (rng_unit(&rs) * 2.0 - 1.0) * 280.0;
        const double dx = cos(ang), dz = sin(ang), nx = -dz, nz = dx;
        const double cx = 500.0 + nx * off, cz = 500.0 + nz * off;
        /* land along the line (10 m steps inside the map) */
        double land = 0.0;
        for (double t = -HALF_LEN_M; t <= HALF_LEN_M; t += 10.0) {
            const double x = cx + dx * t, z = cz + dz * t;
            if (x < 0.0 || z < 0.0 || x > 1000.0 || z > 1000.0) continue;
            if (hm_bilinear(m, x, z) > MAP_SEA_LEVEL_M + 0.5) land += 10.0;
        }
        if (land < MIN_LAND_M) continue;
        int pois = 0;
        for (int i = 0; i < m->nsites; ++i) {
            const Site *s = &m->sites[i];
            if (s->type != MAP_SITE_TOWN && s->type != MAP_SITE_COMPOUND) continue;
            const double ex = s->x - cx, ez = s->z - cz, along = ex * dx + ez * dz, perp = fabs(ex * nx + ez * nz);
            if (fabs(along) <= HALF_LEN_M && perp <= POI_DIST_M) ++pois;
        }
        if (pois < 2) continue;
        int distinct = 1;
        for (int j = 0; j < n && distinct; ++j) {
            double da = fabs(ang - out[j].ang);
            if (da > 3.14159265358979 * 0.5) da = 3.14159265358979 - da;
            if (da < 20.0 * 3.14159265358979 / 180.0 && fabs(off - out[j].off) < 120.0) distinct = 0;
        }
        if (!distinct) continue;
        /* Alternate the direction of travel so not every flight comes from the same side. */
        const double sgn = (n & 1) ? -1.0 : 1.0;
        FlightPath *f = &out[n++];
        f->x0 = cx - sgn * dx * HALF_LEN_M; f->z0 = cz - sgn * dz * HALF_LEN_M;
        f->x1 = cx + sgn * dx * HALF_LEN_M; f->z1 = cz + sgn * dz * HALF_LEN_M;
        f->alt = FLIGHT_ALT_M;
        f->pois = pois;
        f->land = land;
        f->ang = ang; f->off = off;
    }
    st->flight_paths = n;
    return n;
}
