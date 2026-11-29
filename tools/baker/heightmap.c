/* Survive Royale baker - terrain heightmap (stage 1 of PLAN.md 6.1). */
#include <math.h>

#include "baker.h"

uint64_t baker_stream_seed(uint64_t map_seed, uint32_t feature_id)
{
    uint64_t z = map_seed ^ (0x9E3779B97F4A7C15ull * (uint64_t)feature_id);
    z += 0x9E3779B97F4A7C15ull;                       /* SplitMix64 */
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static uint32_t hash3(int32_t x, int32_t z, uint32_t s)
{
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)z * 0xD8163841u ^ s * 0xCB1AB31Fu;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    h *= 0x27D4EB2Du;
    h ^= h >> 16;
    return h;
}

static double lattice(int32_t ix, int32_t iz, uint32_t s)
{
    return (double)(hash3(ix, iz, s) & 0xFFFFFFu) / 16777215.0;    /* [0,1] */
}

static double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

/* Value noise in [0,1], unit lattice spacing. */
static double value_noise(double x, double z, uint32_t s)
{
    const double fx = floor(x), fz = floor(z);
    const int32_t ix = (int32_t)fx, iz = (int32_t)fz;
    const double tx = fade(x - fx), tz = fade(z - fz);
    const double a = lattice(ix, iz, s), b = lattice(ix + 1, iz, s);
    const double c = lattice(ix, iz + 1, s), d = lattice(ix + 1, iz + 1, s);
    const double ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return ab + (cd - ab) * tz;
}

/* Fractal sum, normalised to [0,1]. wavelength in metres. */
static double fbm(double x, double z, double wavelength, int octaves, uint32_t s)
{
    double sum = 0.0, amp = 1.0, norm = 0.0, f = 1.0 / wavelength;
    for (int o = 0; o < octaves; ++o) {
        sum += value_noise(x * f, z * f, s + (uint32_t)o * 0x9E37u) * amp;
        norm += amp;
        amp *= 0.5;
        f *= 2.0;
    }
    return sum / norm;
}

/* Rolling hills: domain-warped fBm, contrast-shaped with t*sqrt(t)
 * (exactly-rounded ops only), range ~4..44 m. Water bodies and the
 * coastline are carved in M10 (own stream FEAT_WATER). */
void heightmap_generate(Map *m)
{
    const uint64_t ss = baker_stream_seed(m->seed, FEAT_TERRAIN);
    const uint32_t s_base = (uint32_t)ss, s_warp = (uint32_t)(ss >> 32);
    for (int zi = 0; zi < HM_N; ++zi) {
        for (int xi = 0; xi < HM_N; ++xi) {
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
            const double wx = (fbm(x, z, 300.0, 2, s_warp) - 0.5) * 80.0;
            const double wz = (fbm(x + 517.0, z + 263.0, 300.0, 2, s_warp ^ 0xA5A5A5A5u) - 0.5) * 80.0;
            double t = fbm(x + wx, z + wz, 420.0, 5, s_base);
            t = (t - 0.2) / 0.6;                                     /* stretch the middle */
            if (t < 0.0) t = 0.0;
            if (t > 1.0) t = 1.0;
            m->h[zi * HM_N + xi] = 4.0 + 40.0 * t * sqrt(t);
        }
    }
}

void heightmap_quantize(Map *m)
{
    for (int i = 0; i < HM_N * HM_N; ++i) {
        double v = m->h[i] * (double)MAP_HEIGHT_UNITS + 0.5;
        if (v < 0.0) v = 0.0;
        if (v > 65535.0) v = 65535.0;
        m->hq[i] = (uint16_t)v;
    }
}

double hq_m(const Map *m, int xi, int zi)
{
    if (xi < 0) xi = 0;
    if (zi < 0) zi = 0;
    if (xi > HM_N - 1) xi = HM_N - 1;
    if (zi > HM_N - 1) zi = HM_N - 1;
    return (double)m->hq[zi * HM_N + xi] / (double)MAP_HEIGHT_UNITS;
}

void heightmap_stats(const Map *m, MapStats *s)
{
    double sum = 0.0, slope_sum = 0.0;
    long water = 0, n = 0;
    s->h_min = 1e9; s->h_max = -1e9; s->slope_max_pct = 0.0;
    for (int zi = 0; zi < HM_N; ++zi)
        for (int xi = 0; xi < HM_N; ++xi) {
            const double h = m->h[zi * HM_N + xi];
            if (h < s->h_min) s->h_min = h;
            if (h > s->h_max) s->h_max = h;
            sum += h;
            if (h < MAP_SEA_LEVEL_M) ++water;
            if (xi + 1 < HM_N && zi + 1 < HM_N) {
                const double dx = (m->h[zi * HM_N + xi + 1] - h) / HM_STEP_M;
                const double dz = (m->h[(zi + 1) * HM_N + xi] - h) / HM_STEP_M;
                const double g = sqrt(dx * dx + dz * dz) * 100.0;      /* percent grade */
                slope_sum += g;
                ++n;
                if (g > s->slope_max_pct) s->slope_max_pct = g;
            }
        }
    s->h_mean = sum / (double)(HM_N * HM_N);
    s->water_pct = 100.0 * (double)water / (double)(HM_N * HM_N);
    s->slope_mean_pct = slope_sum / (double)n;
}

int stats_format(const Map *m, const MapStats *s, char *buf, int cap)
{
    /* Fixed decimals: identical text for identical doubles on any CRT. */
    return snprintf(buf, (size_t)cap,
                    "seed=%llu h_min=%.2f h_max=%.2f h_mean=%.2f water_pct=%.2f slope_max_pct=%.1f slope_mean_pct=%.2f terrain_verts=%u tris_lod0=%u tris_lod1=%u",
                    (unsigned long long)m->seed, s->h_min, s->h_max, s->h_mean, s->water_pct,
                    s->slope_max_pct, s->slope_mean_pct, s->terrain_vertices, s->terrain_tris_lod0, s->terrain_tris_lod1);
}
