/*
 * Survive Royale - map.bin loader + validator (PLAN.md 6.3). The game never
 * generates terrain: it only loads the baked file.
 *
 * Load: AAssetManager_open(AASSET_MODE_BUFFER) on the uncompressed asset
 * (aapt -0 bin) gives a pointer into the mmapped APK (no copy). Validate
 * header, sizes, both CRCs and section bounds, copy the CPU-resident
 * sections into static storage, then close the asset so its pages leave
 * the process. A failure is reported on screen, never a crash.
 */
#ifndef SR_MAP_H
#define SR_MAP_H

#include <android/asset_manager.h>
#include <stdint.h>

typedef struct MapInfo {
    int      ok;
    char     error[96];
    uint64_t seed;
    uint32_t version, file_size, sections;
    float    h_min_m, h_max_m;
    float    t_open_ms, t_validate_ms, t_copy_ms, t_total_ms;
    int      asset_allocated;    /* 1 = Android made a heap copy (asset was compressed!) */
    char     stats[192];         /* baker stats line from the STATS section */
} MapInfo;

typedef struct World {
    MapInfo         info;
    const uint16_t *heights;     /* MAP_HM_RES^2, 1/256 m, NULL if not loaded */
} World;

/* Pure validation of a whole map.bin image. Returns NULL if valid, else a
 * short reason. On success *hm_offset is the HEIGHTMAP section offset. */
const char *map_validate(const uint8_t *data, uint32_t len, uint32_t *hm_offset);

int   world_load(World *w, AAssetManager *am, const char *asset_name);

/* Bilinear terrain height in metres at world (x, z), clamped to the map. */
float world_height(const World *w, float x_m, float z_m);

/* Dev: corrupts copies of the asset five ways and checks each is rejected.
 * Returns the number of failed cases (0 = all good). */
int   map_selftest(AAssetManager *am, const char *asset_name);

#endif /* SR_MAP_H */
