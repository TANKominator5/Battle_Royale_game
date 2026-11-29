/* Survive Royale baker - top-down preview image (24-bit BMP, no libraries).
 * One pixel per heightmap sample (513x513, ~1.95 m/px), north (z = 0) at the top.
 * Colours from the style bible + a simple NW hillshade. */
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static void lerp_rgb(const int a[3], const int b[3], double t, double out[3])
{
    for (int k = 0; k < 3; ++k) out[k] = a[k] + (b[k] - a[k]) * t;
}

static void put_u32(uint8_t *p, uint32_t v) { le_wr32(p, v); }

int preview_write_bmp(const Map *m, const char *path)
{
    static const int water[3] = { 0x4F, 0x7A, 0x8C }, deep[3] = { 0x2F, 0x4E, 0x5E };
    static const int sand[3] = { 0xB9, 0xAD, 0x88 }, grass[3] = { 0x6F, 0x7B, 0x3F };
    static const int dry[3] = { 0xA8, 0x9A, 0x55 }, rock[3] = { 0x77, 0x74, 0x6C };
    const int w = HM_N, h = HM_N;
    const int row = (w * 3 + 3) & ~3;
    const uint32_t data_size = (uint32_t)(row * h), file_size = 54u + data_size;
    uint8_t *buf = (uint8_t *)calloc(1, file_size);
    if (!buf) return 1;

    buf[0] = 'B'; buf[1] = 'M';
    put_u32(buf + 2, file_size);
    put_u32(buf + 10, 54);
    put_u32(buf + 14, 40);
    put_u32(buf + 18, (uint32_t)w);
    put_u32(buf + 22, (uint32_t)(-h));          /* negative height: top-down rows */
    buf[26] = 1; buf[28] = 24;
    put_u32(buf + 34, data_size);

    for (int zi = 0; zi < h; ++zi) {
        uint8_t *px = buf + 54 + zi * row;
        for (int xi = 0; xi < w; ++xi) {
            const double ht = m->h[zi * HM_N + xi];
            double c[3];
            if (ht < MAP_SEA_LEVEL_M) {
                double t = (MAP_SEA_LEVEL_M - ht) / 6.0;
                lerp_rgb(water, deep, t > 1.0 ? 1.0 : t, c);
            } else if (ht < MAP_SEA_LEVEL_M + 1.2) {
                lerp_rgb(sand, sand, 0.0, c);
            } else if (ht < 34.0) {
                lerp_rgb(grass, dry, (ht - 11.2) / 22.8, c);
            } else {
                double t = (ht - 34.0) / 8.0;
                lerp_rgb(dry, rock, t > 1.0 ? 1.0 : t, c);
            }
            if (ht >= MAP_SEA_LEVEL_M) {          /* hillshade, light from the north-west */
                const int x0 = xi > 0 ? xi - 1 : xi, z0 = zi > 0 ? zi - 1 : zi;
                const double d = (m->h[zi * HM_N + xi] - m->h[z0 * HM_N + x0]) / HM_STEP_M;
                double s = 1.0 + d * 1.6;
                if (s < 0.55) s = 0.55;
                if (s > 1.35) s = 1.35;
                for (int k = 0; k < 3; ++k) c[k] *= s;
            }
            for (int k = 0; k < 3; ++k) if (c[k] > 255.0) c[k] = 255.0;
            px[xi * 3 + 0] = (uint8_t)c[2];       /* BMP stores BGR */
            px[xi * 3 + 1] = (uint8_t)c[1];
            px[xi * 3 + 2] = (uint8_t)c[0];
        }
    }
    FILE *f = fopen(path, "wb");
    if (!f) { free(buf); return 2; }
    const size_t wrote = fwrite(buf, 1, file_size, f);
    fclose(f);
    free(buf);
    return wrote == file_size ? 0 : 3;
}
