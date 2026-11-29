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
#define CHUNKS    (MAP_CHUNK_COUNT * MAP_CHUNK_COUNT)
#define CHUNK_SAMPLES 32                             /* heightmap steps per chunk side */

typedef struct Map {
    uint64_t seed;
    double   h[HM_N * HM_N];       /* metres, row-major (z, x) */
    uint16_t hq[HM_N * HM_N];      /* quantised heights (1/256 m): the single source for file + meshes */
    float    lit[HM_N * HM_N][3];  /* baked terrain colour per sample, 0..255 (lighting.c) */
    uint8_t  detail[HM_N * HM_N];  /* detail-texture weight per sample */
} Map;

typedef struct MapStats {
    double h_min, h_max, h_mean;
    double water_pct;              /* samples below sea level */
    double slope_max_pct, slope_mean_pct;
    uint32_t terrain_vertices, terrain_tris_lod0, terrain_tris_lod1;
} MapStats;

/* Growable byte buffer (host only). */
typedef struct Bytes { uint8_t *p; uint32_t size, cap; } Bytes;
void     bytes_put(Bytes *b, const void *src, uint32_t n);
uint8_t *bytes_grow(Bytes *b, uint32_t n);          /* returns pointer to n new zeroed bytes */

typedef struct TerrainMesh {
    uint8_t chunks[CHUNKS * MAP_CHUNK_ENTRY_SIZE];
    Bytes   vb, ib;
} TerrainMesh;

/* rng: SplitMix64 stream seeds per feature */
uint64_t baker_stream_seed(uint64_t map_seed, uint32_t feature_id);

void heightmap_generate(Map *m);
void heightmap_quantize(Map *m);
void heightmap_stats(const Map *m, MapStats *s);
double hq_m(const Map *m, int xi, int zi);           /* quantised height in metres, clamped indices */

void terrain_light(Map *m);
void terrain_mesh_build(const Map *m, TerrainMesh *t, MapStats *s);
void detail_texture_build(Bytes *etc1, Bytes *rgb565, uint32_t *levels);
void mesh_player_build(Bytes *out, uint32_t *vcount);

int  preview_write_bmp(const Map *m, const char *path);

typedef struct OutSection { uint32_t id, count, stride, size; const uint8_t *data; } OutSection;
/* Writes the map.bin container. Returns 0 on success. */
int  mapfile_write(uint32_t magic, uint32_t version, uint64_t seed, const OutSection *sec, uint32_t nsec, const char *path,
                   uint32_t *out_crc, uint32_t *out_size);

int  stats_format(const Map *m, const MapStats *s, char *buf, int cap);

#endif /* SR_BAKER_H */
