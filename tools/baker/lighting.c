/* Survive Royale baker - terrain palette + baked lighting (PLAN.md 5.1/5.2).
 *
 * Per heightmap sample:
 *   albedo  style-bible palette: grass <-> dry grass by height + noise, dirt
 *           patches, rock on steep slopes / high ground, sand at the shore
 *   sun     Lambert x soft heightfield shadow (ray-march towards the sun)
 *   ambient sky-tinted, x horizon AO (8 directions, 4 radii)
 *   final   albedo * (ambient * ao + sun), desaturated 15 %
 * Detail-texture weight per sample (vertex alpha): grass/dirt 255, rock 170,
 * sand 140, under water 90.
 * Exactly-rounded ops only (sqrt, floor, + - * /): bit-reproducible. */
#include <math.h>
#include <string.h>

#include "baker.h"

static double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

static void mix3(double o[3], const double a[3], const double b[3], double t)
{
    t = clamp01(t);
    for (int k = 0; k < 3; ++k) o[k] = a[k] + (b[k] - a[k]) * t;
}

/* Bilinear quantised height at world metres. */
static double hm_bilinear(const Map *m, double x, double z)
{
    double fx = x / HM_STEP_M, fz = z / HM_STEP_M;
    if (fx < 0.0) fx = 0.0;
    if (fz < 0.0) fz = 0.0;
    if (fx > HM_N - 1.0001) fx = HM_N - 1.0001;
    if (fz > HM_N - 1.0001) fz = HM_N - 1.0001;
    const int ix = (int)fx, iz = (int)fz;
    const double tx = fx - ix, tz = fz - iz;
    const double a = hq_m(m, ix, iz) + (hq_m(m, ix + 1, iz) - hq_m(m, ix, iz)) * tx;
    const double b = hq_m(m, ix, iz + 1) + (hq_m(m, ix + 1, iz + 1) - hq_m(m, ix, iz + 1)) * tx;
    return a + (b - a) * tz;
}

/* Integer-hash value noise (same scheme as the heightmap, own salt). */
static uint32_t hash3(int32_t x, int32_t z, uint32_t s)
{
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)z * 0xD8163841u ^ s * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15; h *= 0x27D4EB2Du; h ^= h >> 16;
    return h;
}
static double vnoise(double x, double z, uint32_t s)
{
    const double fx = floor(x), fz = floor(z);
    const int32_t ix = (int32_t)fx, iz = (int32_t)fz;
    double tx = x - fx, tz = z - fz;
    tx = tx * tx * (3.0 - 2.0 * tx);
    tz = tz * tz * (3.0 - 2.0 * tz);
    const double a = (hash3(ix, iz, s) & 0xFFFF) / 65535.0, b = (hash3(ix + 1, iz, s) & 0xFFFF) / 65535.0;
    const double c = (hash3(ix, iz + 1, s) & 0xFFFF) / 65535.0, d = (hash3(ix + 1, iz + 1, s) & 0xFFFF) / 65535.0;
    const double ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return ab + (cd - ab) * tz;
}
static double fbm2(double x, double z, double wl, uint32_t s)
{
    return (vnoise(x / wl, z / wl, s) * 0.65 + vnoise(x * 2.0 / wl, z * 2.0 / wl, s + 7u) * 0.35);
}

void terrain_light(Map *m)
{
    static const double grass[3] = { 0x6F, 0x7B, 0x3F }, dry[3] = { 0xA8, 0x9A, 0x55 };
    static const double dirt[3] = { 0x8A, 0x7A, 0x5E }, rock[3] = { 0x77, 0x74, 0x6C };
    static const double sand[3] = { 0xB9, 0xAD, 0x88 }, under[3] = { 0x5E, 0x6B, 0x58 };
    static const double sun_c[3] = { 1.00, 0.91, 0.78 }, amb_c[3] = { 0.663, 0.714, 0.753 };
    static const int dir8[8][2] = { {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1} };
    static const double ao_r[4] = { 4.0, 8.0, 16.0, 32.0 };
    const double sx = MAP_SUN_X, sy = MAP_SUN_Y, sz = MAP_SUN_Z;
    const double sxz = sqrt(sx * sx + sz * sz), tan_sun = sy / sxz;
    const double dxs = sx / sxz, dzs = sz / sxz;
    double hmax = 0.0;
    for (int i = 0; i < HM_N * HM_N; ++i) if (hq_m(m, i % HM_N, i / HM_N) > hmax) hmax = hq_m(m, i % HM_N, i / HM_N);
    const uint32_t salt = (uint32_t)baker_stream_seed(m->seed, FEAT_TERRAIN) ^ 0xC0105EEDu;

    for (int zi = 0; zi < HM_N; ++zi) {
        for (int xi = 0; xi < HM_N; ++xi) {
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M, h = hq_m(m, xi, zi);
            const double gx = (hq_m(m, xi + 1, zi) - hq_m(m, xi - 1, zi)) / (2.0 * HM_STEP_M);
            const double gz = (hq_m(m, xi, zi + 1) - hq_m(m, xi, zi - 1)) / (2.0 * HM_STEP_M);
            const double slope = sqrt(gx * gx + gz * gz), nl = sqrt(gx * gx + 1.0 + gz * gz);
            const double n1 = fbm2(x, z, 70.0, salt), n2 = fbm2(x, z, 22.0, salt + 101u);

            /* ---- albedo ---- */
            double c[3], t[3];
            uint8_t weight = 255;
            if (h < MAP_SEA_LEVEL_M) {
                memcpy(c, under, sizeof c);
                weight = 90;
            } else {
                mix3(c, grass, dry, (h - 12.0) / 26.0 + (n1 - 0.5) * 0.9);
                if (n2 > 0.66) { mix3(t, c, dirt, (n2 - 0.66) / 0.14); memcpy(c, t, sizeof c); }
                if (h < MAP_SEA_LEVEL_M + 1.3) { mix3(t, sand, c, (h - MAP_SEA_LEVEL_M - 0.6) / 0.7); memcpy(c, t, sizeof c); weight = 140; }
                const double rk = clamp01((slope - 0.38) / 0.30) + clamp01((h - 37.0) / 6.0);
                if (rk > 0.0) { mix3(t, c, rock, rk); memcpy(c, t, sizeof c); if (rk > 0.5) weight = 170; }
            }

            /* ---- sun: Lambert x soft shadow (ray-march towards the sun) ---- */
            const double ndl = (-gx * sx + sy - gz * sz) / nl;
            double shadow = 1.0;
            if (ndl > 0.0) {
                for (double s = 3.0; s < 320.0; s += 3.0) {
                    const double ray = h + 0.4 + s * tan_sun;
                    if (ray > hmax) break;
                    const double ground = hm_bilinear(m, x + dxs * s, z + dzs * s);
                    const double clear = (ray - ground) / 2.0;          /* 2 m penumbra */
                    if (clear < shadow) shadow = clear < 0.0 ? 0.0 : clear;
                    if (shadow <= 0.0) break;
                }
            }
            const double sun = (ndl > 0.0 ? ndl : 0.0) * shadow;

            /* ---- horizon AO ---- */
            double occ = 0.0;
            for (int d = 0; d < 8; ++d) {
                const double len = (d & 1) ? 1.41421356 : 1.0;
                double best = 0.0;
                for (int r = 0; r < 4; ++r) {
                    const double steps = ao_r[r] / (HM_STEP_M * len);
                    const int ox = (int)(dir8[d][0] * steps + (dir8[d][0] >= 0 ? 0.5 : -0.5));
                    const int oz = (int)(dir8[d][1] * steps + (dir8[d][1] >= 0 ? 0.5 : -0.5));
                    const double tn = (hq_m(m, xi + ox, zi + oz) - h) / ao_r[r];
                    if (tn > best) best = tn;
                }
                occ += best / sqrt(1.0 + best * best);               /* sin(horizon angle) */
            }
            const double ao = 1.0 - 0.9 * (occ / 8.0);

            /* ---- combine, desaturate, store ---- */
            double o[3];
            for (int k = 0; k < 3; ++k) o[k] = c[k] * (amb_c[k] * 0.62 * ao + sun_c[k] * 1.05 * sun);
            const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
            float *dst = m->lit[zi * HM_N + xi];
            for (int k = 0; k < 3; ++k) dst[k] = (float)(lum + (o[k] - lum) * 0.85);
            m->detail[zi * HM_N + xi] = weight;
        }
    }
}
