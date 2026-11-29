/*
 * Survive Royale - map baker (host tool, PLAN.md section 6). NEVER compiled
 * into the APK: all generation lives here; the game only loads map.bin.
 *
 * Determinism: integer hashing for noise, only exactly-rounded float ops
 * (+ - * / sqrt floor) in anything that reaches map.bin, no CRT
 * transcendental functions, /fp:precise. Each feature draws from its own
 * RNG stream derived from MAP_SEED, so adding a feature never moves
 * existing ones.
 */
#ifndef SR_BAKER_H
#define SR_BAKER_H

#include <stdint.h>
#include <stdio.h>

#include "mapfile.h"

#define HM_N      MAP_HM_RES
#define HM_STEP_M (1000.0 / (double)(HM_N - 1))      /* 1.953125 m */

typedef struct Map {
    uint64_t seed;
    double   h[HM_N * HM_N];       /* metres, row-major (z, x) */
} Map;

typedef struct MapStats {
    double h_min, h_max, h_mean;
    double water_pct;              /* samples below sea level */
    double slope_max_pct, slope_mean_pct;
} MapStats;

/* rng: SplitMix64 stream seeds per feature */
uint64_t baker_stream_seed(uint64_t map_seed, uint32_t feature_id);

void heightmap_generate(Map *m);
void heightmap_stats(const Map *m, MapStats *s);

int  preview_write_bmp(const Map *m, const char *path);

/* Writes map.bin v1. Returns 0 on success; prints the CRC/size. */
int  mapfile_write(const Map *m, const MapStats *s, const char *path, uint32_t *out_crc, uint32_t *out_size);

int  stats_format(const Map *m, const MapStats *s, char *buf, int cap);

#endif /* SR_BAKER_H */
