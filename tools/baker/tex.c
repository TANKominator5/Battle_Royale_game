/* Survive Royale baker - detail texture + ETC1 encoder (no libraries).
 *
 * Detail texture: 256x256 tileable grain in G, masonry in R, panels in B (mean ~0.5, so the
 * shader's  colour * mix(1, tex * 2, weight)  keeps the baked colour on
 * average), periodic value noise in three octaves plus fine speckle, box-
 * filtered mipmaps down to 1x1 (wrap-around). Stored twice:
 *   ETC1 (4 bpp, own encoder: differential or individual mode, both flips,
 *         best intensity table per sub-block)  and  RGB565 (fallback). */
#include <stdlib.h>
#include <string.h>

#include "baker.h"
#include "propsfile.h"

#define TS PROPS_DETAIL_SIZE

/* ---- Texture content ------------------------------------------------------ */

static uint32_t hash2(uint32_t x, uint32_t y, uint32_t s)
{
    uint32_t h = x * 0x8DA6B343u ^ y * 0xD8163841u ^ s * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15; h *= 0x27D4EB2Du; h ^= h >> 16;
    return h;
}

/* Periodic value noise: lattice of `cells` per side wraps around the tile. */
static double pnoise(int x, int y, int cells, uint32_t s)
{
    const double fx = (double)x * cells / TS, fy = (double)y * cells / TS;
    const int ix = (int)fx, iy = (int)fy;
    double tx = fx - ix, ty = fy - iy;
    tx = tx * tx * (3.0 - 2.0 * tx);
    ty = ty * ty * (3.0 - 2.0 * ty);
    const uint32_t x0 = (uint32_t)(ix % cells), x1 = (uint32_t)((ix + 1) % cells);
    const uint32_t y0 = (uint32_t)(iy % cells), y1 = (uint32_t)((iy + 1) % cells);
    const double a = (hash2(x0, y0, s) & 0xFFFF) / 65535.0, b = (hash2(x1, y0, s) & 0xFFFF) / 65535.0;
    const double c = (hash2(x0, y1, s) & 0xFFFF) / 65535.0, d = (hash2(x1, y1, s) & 0xFFFF) / 65535.0;
    const double ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return ab + (cd - ab) * ty;
}

/* Upper right 128x128 of the blue channel. Coordinates are local pixels;
 * prop_face in mesh_terrain.c samples inside each patch in two-pixel units. */
static int industrial(int u, int v, int noise)
{
    if (v < 32) {
        const int tone = (int)(hash2(u / 8, 3, 8) & 31) - 15;
        return (u % 8 < 2 ? 85 : u % 8 < 4 ? 153 : 136) + tone + noise;
    }
    if (u < 80) {
        if (v >= 96) { /* One steel shoe, across the belt: joint, cleat, bolt heads. */
            const int t = v-96, dx = abs(u-40)-22, dy = t-21;
            if (t < 7 || t >= 26) return 32 + noise/2;
            if (t == 7 || t == 25) return 189 + noise;
            if (t >= 10 && t <= 15) return (t < 13 ? 224 : 68) + noise;
            if (dx*dx + dy*dy <= 12) return dy < 0 ? 197 : 57;
            return 126 + noise + (int)(hash2(u/3,6,17)&15);
        }
        const int y = v - 32;
        if (u < 6 || u >= 74 || y < 6 || y >= 58) return 83 + noise;
        if (y == 6 || y == 57 || u == 6 || u == 73) return 186;
        if (u >= 58 && u < 70 && y > 41 && y < 53)
            return (y == 45 || y == 49) && u < 68 ? 72 : 203;
        static const int rib[6] = { 78, 109, 152, 165, 140, 125 };
        return rib[u % 6] + noise + (y - 32) / 3;
    }
    const int x = u - 80;
    if (v < 80) { /* diagonal brace over planks */
        const int y = v - 32;
        if (x < 6 || x >= 42 || y < 6 || y >= 42) return 94 + noise;
        if (abs(x-y) < 3) return 166 + noise;
        return (x % 7 == 0 || abs(x-y) == 3 ? 78 : 133) + noise;
    }
    /* Rolled sheet: riveted joint, rings and rain stains below the rim. */
    const int y = v - 80;
    const int streak = (int)(hash2(x / 2, 4, 61) & 15);
    if (y == 5 || y == 40 || y == 21 || x == 24) return 86;
    if (y == 6 || y == 41 || y == 22 || x == 25) return 164;
    if (x == 22 && y % 5 == 0) return 65;
    return 134 + noise / 2 - (y > 24 ? streak : 0);
}

/* Blue quadrants: pantiles, boards and props, road surface and concrete slabs. */
static int surface(int x, int y, int channel, int grain)
{
    const int noise = (grain - 128) / 2;
    if (channel == 1) {
        /* Fine ground flecks over a quieter low-frequency pattern. */
        const int speck = (int)(hash2(x, y, 115) & 63) - 32;
        return 128 + noise + speck + (int)(pnoise(x, y, 96, 103) * 42) - 21;
    }
    if (channel == 0) {
        const int course = y / 16;
        const int u = (x + 16 * (course & 1)) & 255;
        const int tone = (int)(hash2(u / 32, course, 73) & 31) - 15;
        return (y % 16 < 2 || u % 32 < 2 ? 173 : y % 16 < 4 ? 92 : 128 + tone) + noise;
    }
    const int u = x % 128, v = y % 128;
    if (y < 128 && x < 128) {
        const int ridge = u % 8 < 4 ? 18 : -14;
        return (v % 8 < 2 ? 77 : v % 8 < 4 ? 152 : 132) + ridge + noise;
    }
    if (y < 128) return industrial(u, v, noise);
    if (x < 128) {
        /* Mirror along the road at each segment end to meet without seams. */
        const int side = u < 64 ? u : 127 - u;
        const int grit = (int)(hash2(u, v, 197) & 63) - 32;
        const int edge = side < 10 + (grit + 32) / 16 ? 45 : 0;
        const int rut = (side > 17 && side < 27) || (side > 43 && side < 53) ? -13 : 0;
        return 128 + edge + rut + noise + grit;
    }
    if (v < 48) return (u % 24 < 2 || v % 8 == 0 ? 87 : 133) + noise;
    /* Lower 128x80: field cloth. Break up broad patches with a second
     * scale of flecks, then add a faint diagonal twill. */
    const double patch = 0.58*pnoise(u,v,24,71) + 0.29*pnoise(u,v,58,93) + 0.13*pnoise(u,v,124,51);
    const int dye = patch < 0.36 ? 60 : patch < 0.49 ? 106 : patch < 0.64 ? 148 : 202;
    return dye + ((u+v)%3 ? -3 : 6) + noise/2;
}

static void make_levels(uint8_t *lv[9], int channel)
{
    for (int y = 0; y < TS; ++y)
        for (int x = 0; x < TS; ++x) {
            const double n = 0.45 * pnoise(x, y, 8, 11u) + 0.30 * pnoise(x, y, 32, 23u) + 0.15 * pnoise(x, y, 64, 37u)
                           + 0.10 * ((hash2((uint32_t)x, (uint32_t)y, 51u) & 0xFF) / 255.0);
            double v = 0.5 + (n - 0.5) * 0.55;                    /* about +-14 % around 0.5 */
            if (v < 0.0) v = 0.0;
            if (v > 1.0) v = 1.0;
            lv[0][y * TS + x] = (uint8_t)surface(x, y, channel, (int)(v * 255.0 + 0.5));
        }
    for (int l = 1, s = TS / 2; s >= 1; ++l, s /= 2)
        for (int y = 0; y < s; ++y)
            for (int x = 0; x < s; ++x) {
                const uint8_t *p = lv[l - 1];
                const int ps = s * 2;
                const int sum = p[(2 * y) * ps + 2 * x] + p[(2 * y) * ps + 2 * x + 1] +
                                p[(2 * y + 1) * ps + 2 * x] + p[(2 * y + 1) * ps + 2 * x + 1];
                lv[l][y * s + x] = (uint8_t)((sum + 2) / 4);
            }
}

/* ---- ETC1 encoder ------------------------------------------------------------ */

static const int k_etc_table[8][2] = { {2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183} };

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

/* Best table + per-pixel modifier indices for one sub-block of 8 pixels with
 * base colour `base` (expanded to 8 bits). Returns the squared error. */
static int fit_subblock(const int px[8][3], const int base[3], int *table, int idx[8])
{
    int best_err = 0x7FFFFFFF;
    for (int t = 0; t < 8; ++t) {
        int err = 0, tmp[8];
        for (int p = 0; p < 8; ++p) {
            int be = 0x7FFFFFFF, bi = 0;
            for (int m = 0; m < 4; ++m) {
                const int mod = (m & 1) ? k_etc_table[t][1] : k_etc_table[t][0];
                const int dm = (m & 2) ? -mod : mod;
                int e = 0;
                for (int k = 0; k < 3; ++k) { const int d = clamp255(base[k] + dm) - px[p][k]; e += d * d; }
                if (e < be) { be = e; bi = m; }
            }
            err += be;
            tmp[p] = bi;
        }
        if (err < best_err) { best_err = err; *table = t; memcpy(idx, tmp, sizeof tmp); }
    }
    return best_err;
}

/* Pixel coordinates of sub-block s (0/1) entry p (0..7) for a flip mode. */
static void sub_xy(int flip, int s, int p, int *x, int *y)
{
    if (!flip) { *x = s * 2 + p / 4; *y = p % 4; }   /* two 2x4 blocks side by side */
    else       { *x = p % 4; *y = s * 2 + p / 4; }   /* two 4x2 blocks stacked */
}

static void encode_block(const uint8_t rgb[4][4][3], uint8_t out[8])
{
    int best_err = 0x7FFFFFFF;
    for (int flip = 0; flip < 2; ++flip) {
        int px[2][8][3], avg[2][3] = { {0} };
        for (int s = 0; s < 2; ++s)
            for (int p = 0; p < 8; ++p) {
                int x, y;
                sub_xy(flip, s, p, &x, &y);
                for (int k = 0; k < 3; ++k) { px[s][p][k] = rgb[y][x][k]; avg[s][k] += rgb[y][x][k]; }
            }
        for (int mode = 0; mode < 2; ++mode) {          /* 0 = differential (5+3 bit), 1 = individual (4+4) */
            int q[2][3], base[2][3], ok = 1;
            for (int s = 0; s < 2; ++s)
                for (int k = 0; k < 3; ++k) {
                    const int a = (avg[s][k] + 4) / 8;
                    if (mode == 0) { q[s][k] = (a * 31 + 127) / 255; base[s][k] = (q[s][k] << 3) | (q[s][k] >> 2); }
                    else           { q[s][k] = (a * 15 + 127) / 255; base[s][k] = q[s][k] * 17; }
                }
            if (mode == 0)
                for (int k = 0; k < 3; ++k) { const int d = q[1][k] - q[0][k]; if (d < -4 || d > 3) ok = 0; }
            if (!ok) continue;
            int tab[2], idx[2][8];
            const int err = fit_subblock(px[0], base[0], &tab[0], idx[0]) + fit_subblock(px[1], base[1], &tab[1], idx[1]);
            if (err >= best_err) continue;
            best_err = err;
            memset(out, 0, 8);
            for (int k = 0; k < 3; ++k) {
                if (mode == 0) out[k] = (uint8_t)((q[0][k] << 3) | ((q[1][k] - q[0][k]) & 7));
                else           out[k] = (uint8_t)((q[0][k] << 4) | q[1][k]);
            }
            out[3] = (uint8_t)((tab[0] << 5) | (tab[1] << 2) | ((mode == 0) << 1) | flip);
            uint32_t msb = 0, lsb = 0;
            for (int s = 0; s < 2; ++s)
                for (int p = 0; p < 8; ++p) {
                    int x, y;
                    sub_xy(flip, s, p, &x, &y);
                    const int bit = x * 4 + y;                /* ETC1 pixel order: column-major */
                    /* modifier index m: bit0 = large/small, bit1 = negative -> ETC1 (msb,lsb):
                     * +small=00 +large=01 -small=10 -large=11 */
                    const int m = idx[s][p];
                    if (m & 2) msb |= 1u << bit;
                    if (m & 1) lsb |= 1u << bit;
                }
            out[4] = (uint8_t)(msb >> 8); out[5] = (uint8_t)msb;
            out[6] = (uint8_t)(lsb >> 8); out[7] = (uint8_t)lsb;
        }
    }
}

/* ---- Public --------------------------------------------------------------------- */

void detail_texture_build(Bytes *etc1, Bytes *rgb565, uint32_t *levels)
{
    uint8_t *lv[3][9];
    for (int c = 0; c < 3; ++c) {
        for (int l = 0, s = TS; s >= 1; ++l, s /= 2) lv[c][l] = (uint8_t *)calloc((size_t)s * s, 1);
        make_levels(lv[c], c);
    }
    uint32_t n = 0;
    for (int l = 0, s = TS; s >= 1; ++l, s /= 2, ++n) {
        /* Same three material masks in both formats. */
        for (int i = 0; i < s * s; ++i) {
            const uint16_t c = (uint16_t)(((lv[0][l][i] >> 3) << 11) | ((lv[1][l][i] >> 2) << 5) | (lv[2][l][i] >> 3));
            le_wr16(bytes_grow(rgb565, 2), c);
        }
        /* ETC1: blocks row-major; pixels outside small levels replicate the edge */
        const int bw = (s + 3) / 4;
        for (int by = 0; by < bw; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                uint8_t blk[4][4][3];
                for (int y = 0; y < 4; ++y)
                    for (int x = 0; x < 4; ++x) {
                        int sx = bx * 4 + x, sy = by * 4 + y;
                        if (sx >= s) sx = s - 1;
                        if (sy >= s) sy = s - 1;
                        for (int c = 0; c < 3; ++c) blk[y][x][c] = lv[c][l][sy * s + sx];
                    }
                encode_block(blk, bytes_grow(etc1, 8));
            }
    }
    for (int c = 0; c < 3; ++c) for (int l = 0; l < 9; ++l) free(lv[c][l]);
    *levels = n;
}
