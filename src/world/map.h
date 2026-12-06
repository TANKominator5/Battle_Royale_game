/*
 * Survive Royale - map.bin loader + validator (PLAN.md 6.3). The game never
 * generates terrain: it only loads the baked file.
 *
 * Load: AAssetManager_open(AASSET_MODE_BUFFER) on the uncompressed asset
 * (aapt -0 bin) gives a pointer into the mmapped APK (no copy). Validate the
 * header, sizes, both CRCs and every section/chunk range; copy the
 * CPU-resident sections (heightmap, chunk table) into static storage.
 * The mapping stays open only until the renderer has uploaded the terrain
 * VB/IB (world_geometry_release); after a GL context loss the renderer
 * reacquires it (world_geometry_acquire) to upload again.
 * A failure is reported on screen, never a crash.
 */
#ifndef SR_MAP_H
#define SR_MAP_H

#include <android/asset_manager.h>
#include <stdint.h>

#include "mapfile.h"

typedef struct MapInfo {
    int      ok;
    char     error[96];
    uint64_t seed;
    uint32_t version, file_size, sections;
    float    h_min_m, h_max_m;
    float    t_open_ms, t_validate_ms, t_copy_ms, t_total_ms;
    int      asset_allocated;    /* 1 = Android made a heap copy (asset was compressed!) */
    char     stats[256];         /* baker stats line from the STATS section */
} MapInfo;

typedef struct ChunkLod {
    uint32_t vb_offset;          /* bytes into the terrain VB */
    uint32_t vcount;
    uint32_t ib_offset;          /* bytes into the terrain IB */
    uint32_t icount;
} ChunkLod;

typedef struct ChunkInfo {
    ChunkLod lod[2];
    float    min_y, max_y;       /* metres, incl. skirts */
    float    min_x, max_x, min_z, max_z;   /* exact geometry extent, chunk-local metres (v5) */
} ChunkInfo;

typedef struct MapLoot {
    float    x, y, z;            /* floor point, metres */
    uint8_t  tier, cat;          /* 1..3, MAP_LOOT_CAT_* */
} MapLoot;

typedef struct MapFlight {
    float    x0, z0, x1, z1, alt;   /* metres; the ends lie over the sea */
    int      pois;
} MapFlight;

typedef struct MapLanding { float x, y, z; int site; } MapLanding;   /* M24 bot landing point */

typedef struct MapDoor {
    float    hx, hz, y;          /* hinge (world), bottom of the leaf */
    float    w, h;               /* leaf size */
    uint8_t  dir_closed, dir_open;   /* 0 +X, 1 +Z, 2 -X, 3 -Z */
    uint16_t house, coll;        /* owning building, MAP_COLL_DOOR collider */
} MapDoor;

typedef struct MapHouse {
    float    x, z, y;            /* centre, floor */
    float    half_w, half_d;     /* unrotated */
    float    door_x, door_z;     /* waypoint outside the door */
    uint8_t  type, rot, site;
} MapHouse;

/* Decoded Collider16 (world metres). Cylinders: centre (cx, cz), radius r. */
typedef struct Collider {
    float    x0, y0, z0, x1, y1, z1;
    float    cx, cz, r;
    float    rb;                 /* xz bounding radius (cylinder: r; box: half diagonal) for cheap ray rejection */
    uint8_t  type, flags;        /* MAP_COLL_BOX / MAP_COLL_CYL; MAP_COLL_MOVE | SHOT | CAMERA */
    uint16_t owner;
} Collider;

#define WORLD_BLOCK_N    64      /* terrain max-height blocks per side (8 x 8 heightmap steps) */

/* Ray grid entry: what the quick rejection needs, packed per cell so a ray
 * reads contiguous memory (M13b). idx bit 15 = building group. */
typedef struct RayEntry {
    float    cx, cz, rb;         /* xz centre, xz bounding radius */
    uint16_t idx;                /* collider index, or 0x8000 | group */
    uint16_t flags;              /* collider flags (group: union of its pieces) */
} RayEntry;
/* A run of up to WORLD_RBLOCK_PIECES consecutive colliders of one building with
 * their joint box: a ray inside a building's box skips whole runs it cannot
 * touch (M14b: town buildings have ~75 pieces each). */
typedef struct RayBlock {
    float    box[6];             /* min xyz, max xyz */
    uint16_t first, count;       /* collider range */
    uint16_t flags, pad;         /* union of the pieces' flags */
} RayBlock;
#define WORLD_RBLOCK_PIECES 8
#define WORLD_RBLOCK_MAX    (MAP_MAX_COLLIDERS / WORLD_RBLOCK_PIECES + MAP_MAX_HOUSES)
#define WORLD_RGRID_N    64      /* ray grid cells per side (15.625 m), derived from the colliders at load */
#define WORLD_RGRID_MAX_IDX 16384u

typedef struct MapSite {
    float    x, z, r, y;         /* metres (r: pad radius, compound: half side) */
    int      type;               /* MAP_SITE_TOWN / MAP_SITE_COMPOUND */
} MapSite;

typedef struct World {
    MapInfo         info;
    const uint16_t *heights;     /* MAP_HM_RES^2, 1/256 m, NULL if not loaded */
    ChunkInfo       chunks[MAP_CHUNK_COUNT * MAP_CHUNK_COUNT];
    int             nsites, towns;
    MapSite         sites[MAP_MAX_SITES];
    uint32_t        road_points;
    int             nroad_pts;   /* road polylines (M24 bot navigation) */
    float           road_x[MAP_MAX_ROAD_POINTS], road_z[MAP_MAX_ROAD_POINTS];
    uint8_t         road_id[MAP_MAX_ROAD_POINTS];
    int             nhouses;
    MapHouse        houses[MAP_MAX_HOUSES];
    int             ndoors;
    MapDoor         doors[MAP_MAX_DOORS];
    int             nloot;
    MapLoot         loot[MAP_MAX_LOOT];   /* baked loot points (M16); items rolled per match */
    int             nflight;
    MapFlight       flight[MAP_FLIGHT_COUNT];   /* helicopter paths (M20); one per match */
    int             nlanding;
    MapLanding      landing[MAP_LANDING_COUNT]; /* bot landing points (M24); 20 used per match */
    const uint8_t  *coll_off;    /* runtime (owned by the game): 1 = collider switched off (open door) */
    const float    *door_angle;  /* runtime (owned by the game): leaf angle in degrees, 0 closed .. 90 open */
    float           road_km;
    float           water_pct;   /* heightmap samples below sea level */
    float           apron_min[2], apron_max[2];   /* xz extent of the sea apron (empty if none) */
    /* Collision (M12): colliders + 32x32 grid of 31.25 m cells, terrain block maxima for rays. */
    const Collider *colliders;
    uint32_t        ncolliders;
    const uint16_t *grid_first, *grid_count, *grid_idx;
    uint32_t        grid_nidx;
    const float    *block_max;   /* WORLD_BLOCK_N^2, metres */
    const float    *block_slope; /* WORLD_BLOCK_N^2: steepest gradient of the bilinear surface in the block */
    const uint16_t *rgrid_first, *rgrid_count;   /* WORLD_RGRID_N^2 fine grid for rays */
    const RayEntry *rgrid_ent;
    const uint16_t *group_first, *group_count;   /* building group -> contiguous collider range */
    const float    *group_box;                   /* 6 floats per group: min xyz, max xyz */
    const RayBlock *rblock;                      /* runs of each group's pieces (may be NULL) */
    const uint16_t *group_blk_first, *group_blk_count;
    /* Geometry, valid only between acquire and release. */
    AAsset         *asset;
    const uint8_t  *vb, *ib;
    uint32_t        vb_size, ib_size;
    const uint8_t  *apron_vb, *apron_ib;          /* apron vertices (MAP_APRON_UNITS) + u16 indices */
    uint32_t        apron_vcount, apron_icount;
} World;

/* Generic container checks shared by map.bin and props.bin: magic, version,
 * header CRC, file size, section table, body CRC, section bounds. */
const char *container_validate(const uint8_t *data, uint32_t len, uint32_t magic, uint32_t version);
int container_find_section(const uint8_t *data, uint32_t id, uint32_t *off, uint32_t *size,
                           uint32_t *count, uint32_t *stride);

/* Pure validation of a whole map.bin image. Returns NULL if valid, else a
 * short reason. */
const char *map_validate(const uint8_t *data, uint32_t len);

/* Validates, copies heightmap + chunk table, leaves the geometry acquired. */
int   world_load(World *w, AAssetManager *am, const char *asset_name);
int   world_geometry_acquire(World *w, AAssetManager *am, const char *asset_name);
void  world_geometry_release(World *w);

/* Bilinear terrain height in metres at world (x, z), clamped to the map. */
float world_height(const World *w, float x_m, float z_m);

/* Dev: corrupts copies of the asset six ways and checks each verdict.
 * Returns the number of failed cases (0 = all good). */
int   map_selftest(AAssetManager *am, const char *asset_name);

#endif /* SR_MAP_H */
