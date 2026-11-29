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

typedef struct Site {
    double   x, z, r;              /* centre, pad radius (compound: half side), metres */
    double   y;                    /* pad height */
    int      type;                 /* MAP_SITE_TOWN / MAP_SITE_COMPOUND */
} Site;

#define MAX_ROADS       16
#define MAX_ROAD_PTS    1024       /* per road, after resampling */
typedef struct Road {
    int      a, b;                 /* site indices */
    int      asphalt;
    int      n;
    double   x[MAX_ROAD_PTS], z[MAX_ROAD_PTS], y[MAX_ROAD_PTS];
    double   length_m, grade_max;  /* grade measured on the carved heightmap */
} Road;

#define MAX_TREES       8000
#define MAX_ROCKS       2000
typedef struct Tree {
    double   x, z, y;              /* base (y = ground) */
    double   h, r;                 /* height, canopy radius */
    double   c, s;                 /* rotation (unit vector, exact ops) */
    double   var;                  /* brightness variation 0.9..1.1 */
} Tree;
typedef struct Rock {
    double   x, z, y;
    double   r, h;
    double   c, s, var;
    uint32_t salt;                 /* per-rock vertex jitter (hash, no RNG draws) */
} Rock;

typedef struct Map {
    uint64_t seed;
    double   h[HM_N * HM_N];       /* metres, row-major (z, x) */
    uint16_t hq[HM_N * HM_N];      /* quantised heights (1/256 m): the single source for file + meshes */
    float    lit[HM_N * HM_N][3];  /* baked terrain colour per sample, 0..255 (lighting.c) */
    float    light[HM_N * HM_N][3];/* light factor per sample (ambient*AO + sun*shadow), for ribbons/water */
    uint8_t  detail[HM_N * HM_N];  /* detail-texture weight per sample */
    uint8_t  roadmask[HM_N * HM_N];/* 0..255: road shoulder (dirt tint in the terrain colour) */
    float    contact[HM_N * HM_N]; /* contact-patch multiplier under trees/rocks (1 = none) */
    float    shadow[HM_N * HM_N];  /* terrain sun visibility 0..1 (lighting.c), for statics */
    /* Water (stage 2) */
    int      coast_edge;           /* 0 = north (z=0), 1 = east, 2 = south, 3 = west */
    int      has_lake;
    double   lake_x, lake_z, lake_r;
    /* Sites (stage 3) and roads (stage 4) */
    int      nsites;
    Site     sites[MAP_MAX_SITES];
    int      nroads;
    Road     roads[MAX_ROADS];
    int      roads_failed;         /* A* found no path for this many edges */
    /* Statics (stage 8) */
    int      ntrees, nrocks;
    Tree     trees[MAX_TREES];
    Rock     rocks[MAX_ROCKS];
} Map;

typedef struct MapStats {
    double h_min, h_max, h_mean;
    double water_pct;              /* samples below sea level */
    double slope_max_pct, slope_mean_pct;
    uint32_t terrain_vertices, terrain_tris_lod0, terrain_tris_lod1;
    uint32_t chunk_tris_lod0_max, chunk_tris_lod1_max, water_tris, road_tris;
    double   road_m, road_grade_max_pct;
    int      towns, compound;
    int      trees, rocks, trees_chunk_max;
    uint32_t static_tris_lod0, static_tris_lod1;
    /* View audit (stage 16): worst eye-height view */
    uint32_t audit_tris, audit_draws, audit_views;
    double   audit_x, audit_z, audit_yaw;
    uint32_t audit_alt_tris, audit_alt_draws;   /* at helicopter altitude (M20 budget) */
    uint32_t colliders, grid_indices, grid_cell_max;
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

/* SplitMix64 sequence on a stream state; deterministic everywhere. */
static inline uint64_t rng_next(uint64_t *s)
{
    uint64_t z = (*s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static inline double rng_unit(uint64_t *s) { return (double)(rng_next(s) >> 11) * (1.0 / 9007199254740992.0); }
static inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline double smooth01(double t) { t = clampd(t, 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }

double noise2(double x, double z, uint32_t salt);    /* value noise in [0,1], unit lattice */
double h_bilinear(const Map *m, double x, double z); /* unquantised (m->h) height, metres */

void heightmap_generate(Map *m);
void water_apply(Map *m);                            /* stage 2: sea edge + optional lake */
void sites_place(Map *m);                            /* stage 3: towns (Poisson disk) + compound */
void roads_build(Map *m);                            /* stage 4: MST + 1 loop, A*, Chaikin, profile */
void pads_apply(Map *m);                             /* stage 5a: flatten site pads (before road routing) */
void roads_carve(Map *m);                            /* stage 5b: carve road bands, paint shoulders */
void roads_measure(Map *m, MapStats *s);             /* after quantize: grade on the final heights */
void statics_place(Map *m);                          /* stage 8: pines + rocks (after quantize) */
void statics_contact(Map *m);                        /* contact patches -> m->contact */
/* Appends the statics of chunk (cx, cz) at one LOD to a chunk mesh being built
 * (vertex indices relative to v0). Returns triangles added. */
uint32_t statics_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0,
                      double *ymin, double *ymax);
double hm_bilinear(const Map *m, double x, double z);/* quantised height, metres */
int  hm_in_water(const Map *m, int xi, int zi);
void heightmap_quantize(Map *m);
void heightmap_stats(const Map *m, MapStats *s);
double hq_m(const Map *m, int xi, int zi);           /* quantised height in metres, clamped indices */

void terrain_light(Map *m);
void terrain_mesh_build(const Map *m, TerrainMesh *t, MapStats *s);
void apron_mesh_build(const Map *m, Bytes *out, uint32_t *vcount);
void water_colour(const Map *m, double x, double z, double rgb[3]);
void detail_texture_build(Bytes *etc1, Bytes *rgb565, uint32_t *levels);
void mesh_player_build(Bytes *out, uint32_t *vcount);

int  preview_write_bmp(const Map *m, const char *path);
void audit_run(const Map *m, const TerrainMesh *t, uint32_t apron_tris, MapStats *s);
void colliders_build(const Map *m, Bytes *coll, uint32_t *ncoll, Bytes *grid, uint32_t *nidx, MapStats *s);

typedef struct OutSection { uint32_t id, count, stride, size; const uint8_t *data; } OutSection;
/* Writes the map.bin container. Returns 0 on success. */
int  mapfile_write(uint32_t magic, uint32_t version, uint64_t seed, const OutSection *sec, uint32_t nsec, const char *path,
                   uint32_t *out_crc, uint32_t *out_size);

int  stats_format(const Map *m, const MapStats *s, char *buf, int cap);

#endif /* SR_BAKER_H */
