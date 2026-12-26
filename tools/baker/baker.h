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
    double   slope;                /* mean gradient over the pad before flattening */
    int      type;                 /* MAP_SITE_TOWN / MAP_SITE_COMPOUND */
    int      pad;                  /* flatten the pad (design maps: 0 for hills, quarry, cliffs) */
    int      tier;                 /* design maps: loot quality 0..3 (milestone 3) */
    int      special;              /* design maps: a landmark place (no automatic buildings) */
    char     name[24];             /* design maps: shown on the full map */
} Site;

#define MAX_ROADS       48
#define MAX_ROAD_PTS    1024       /* per road, after resampling */
typedef struct Road {
    int      a, b;                 /* site indices */
    int      asphalt;
    int      n;
    double   x[MAX_ROAD_PTS], z[MAX_ROAD_PTS], y[MAX_ROAD_PTS];
    double   length_m, grade_max;  /* grade measured on the carved heightmap */
    uint8_t  bridge[MAX_ROAD_PTS]; /* design maps: 1 = point on a bridge deck over water */
    uint8_t  junction[MAX_ROAD_PTS]; /* shared sample, set before the carve */
    int      gate_end;               /* last section meets the compound threshold */
} Road;

/* Design maps: bridge spans (road bridges are found over water; foot bridges are listed). */
#define MAX_BRIDGES     24
typedef struct Bridge { double x0, z0, x1, z1, y, half_w; int foot, pier; } Bridge;   /* pier: only the x0 end meets land */

/* Design maps: props built from axis-aligned boxes (pool, loungers, tanks, ...). */
#define MAX_DECOS       4096
enum { DECO_BOX = 0, DECO_OBOX = 1, DECO_CYL = 2, DECO_WEDGE = 3, DECO_STAIR = 4, DECO_HIDDEN = 5, DECO_BEAM = 6 };   /* hidden: collider only;
                                                     * BEAM: a box along the 3D segment (x0,y0,z0)-(x1,y1,z1), half width r0, half height r1 */
/* Host-only surface tags. The baked vertex carries the atlas coordinates. */
enum { FINISH_NONE, FINISH_CARGO, FINISH_CRATE, FINISH_TRACK, FINISH_TANK,
       FINISH_WOOD, FINISH_CONCRETE, FINISH_GLASS, FINISH_GRILLE, FINISH_RAIL, FINISH_WHEEL,
       FINISH_FRAME, FINISH_BUCKET, FINISH_PIN };
typedef struct Deco {
    uint8_t finish;
    double   x0, z0, x1, z1, y0, y1;  /* BOX / WEDGE: AABB; OBOX: segment (x0,z0)-(x1,z1); CYL: centre in x0,z0 */
    double   rgb[3];                /* albedo 0..255 */
    uint8_t  flags;                 /* collider flags (0 = no collider) */
    uint8_t  small;                 /* skipped in the far (LOD1) meshes */
    uint8_t  collision_only;        /* keep original oriented bounds without emitting faces */
    uint8_t  shape;                 /* DECO_* */
    uint8_t  nseg;                  /* CYL: sides (0 = 8); WEDGE: high edge 0 -z, 1 +x, 2 +z, 3 -x; STAIR: steps */
    uint8_t  dir;                   /* STAIR: climbs towards 0 -z, 1 +x, 2 +z, 3 -x (y0 foot, y1 top tread) */
    double   r0, r1;                /* CYL: bottom / top radius; OBOX: half width in r0 */
} Deco;

/* Stair deco geometry: t runs from the foot edge (0) to the top edge (len) along the climb, u across it. */
static inline void stair_frame(const Deco *d, int *along_x, double *t0, double *sgn, double *len, double *u0, double *u1)
{
    *along_x = d->dir & 1;
    *sgn = (d->dir == 1 || d->dir == 2) ? 1.0 : -1.0;
    *t0 = d->dir == 1 ? d->x0 : d->dir == 3 ? d->x1 : d->dir == 2 ? d->z0 : d->z1;
    *len = *along_x ? d->x1 - d->x0 : d->z1 - d->z0;
    *u0 = *along_x ? d->z0 : d->x0;
    *u1 = *along_x ? d->z1 : d->x1;
}
static inline void stair_pt(int along_x, double t0, double sgn, double t, double u, double *x, double *z)
{
    if (along_x) { *x = t0 + sgn * t; *z = u; } else { *z = t0 + sgn * t; *x = u; }
}

/* World AABB of a deco {x0, z0, x1, z1}. */
static inline void deco_aabb(const Deco *d, double out[4])
{
    if (d->shape == DECO_CYL) {
        const double r = d->r0 > d->r1 ? d->r0 : d->r1;
        out[0] = d->x0 - r; out[1] = d->z0 - r; out[2] = d->x0 + r; out[3] = d->z0 + r;
    } else if (d->shape == DECO_OBOX) {
        out[0] = (d->x0 < d->x1 ? d->x0 : d->x1) - d->r0; out[2] = (d->x0 < d->x1 ? d->x1 : d->x0) + d->r0;
        out[1] = (d->z0 < d->z1 ? d->z0 : d->z1) - d->r0; out[3] = (d->z0 < d->z1 ? d->z1 : d->z0) + d->r0;
    } else if (d->shape == DECO_BEAM) {
        const double r = d->r0 > d->r1 ? d->r0 : d->r1;
        out[0] = (d->x0 < d->x1 ? d->x0 : d->x1) - r; out[2] = (d->x0 < d->x1 ? d->x1 : d->x0) + r;
        out[1] = (d->z0 < d->z1 ? d->z0 : d->z1) - r; out[3] = (d->z0 < d->z1 ? d->z1 : d->z0) + r;
    } else { out[0] = d->x0; out[1] = d->z0; out[2] = d->x1; out[3] = d->z1; }
}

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

#define HOUSE_WALL_T    0.25       /* outer walls */
#define HOUSE_PART_T    0.15       /* interior partition */
#define HOUSE_SINK      0.3        /* ground-floor walls go this far below the floor */
#define HOUSE_SLAB_T    0.2        /* upper floor slab */
#define HOUSE_EAVES     0.4        /* roof overhang over the eaves walls */
#define HOUSE_GABLE_OVER 0.3       /* roof overhang over the gable walls */
#define HOUSE_RISE      0.45       /* roof rise per metre of half span */
#define HOUSE_PARAPET   0.6        /* flat roofs */
#define ARCH_RISE       0.28       /* barrel roof rise per metre of span */
#define COMP_WALL_HALF  40.0       /* compound perimeter: half side of the walled square */
#define STAIR_STEPS     15         /* 0.2 m rises on 3 m storeys (reference buildings: 0.20 m rise, 0.28-0.30 m tread) */
#define STAIR_RUN       0.28
#define STAIR_W         1.6        /* flights run along a side wall (reference buildings: wide flights against a wall) */

enum { ROOF_GABLE_X = 0, ROOF_GABLE_Z = 1, ROOF_FLAT = 2, ROOF_ARCH_Z = 3 };  /* ridge along local x / z; arch: barrel along z */
enum { MAT_PLASTER = 0, MAT_WOOD = 1, MAT_METAL = 2, MAT_CONCRETE = 3, MAT_BUNKER = 4 };
enum { OPEN_WINDOW = 0, OPEN_DOOR = 1, OPEN_GAP = 2 };            /* door = hinged leaf; gap = no leaf */

typedef struct OpenDef { double f, width, v0, v1; int kind; } OpenDef;   /* centre at f * wall length */
typedef struct BType {
    const char *name;
    double   w, d, h;              /* footprint (w along the front, local x), storey height */
    int      storeys, roof, mat, stairs;          /* storeys 1..5; stairs: switchback flights up every storey */
    double   partition_x;          /* interior wall along z at this local x (0 = none) */
    int      nopen[5][4];          /* [storey][front, back, left, right] */
    OpenDef  open[5][4][8];        /* up to 8 doors / windows per wall (grand hotel) */
    int      roof_access;          /* a last flight up through a hatch onto the flat roof */
    double   stair_x, stair_w;     /* first flight's left edge (local x) and width; 0 = along the left wall, STAIR_W */
    double   stair_z;              /* flights start this far in from the front wall (0 = 0.6 m) */
    int      stair_n;              /* steps per flight (0 = STAIR_STEPS) */
    double   stair_run;            /* tread depth (0 = STAIR_RUN) */
    /* Landmarks (milestone 2): facade colour override, two-tone base storey, slab trim bands, storey stripes */
    double   wall_rgb[3];          /* outer walls (all 0 = the material palette) */
    double   roof_rgb[3];          /* roof (all 0 = the roof palette) */
    int      two_tone;             /* ground storey 22% darker */
    int      trim;                 /* a protruding band at every slab line and under the parapet */
    int      stripe;               /* odd storeys in stripe_rgb (lighthouse) */
    double   stripe_rgb[3];
} BType;
extern const BType k_btypes[MAP_HOUSE_TYPES];
enum { HOUSE_CROWNMERE = 10 };

typedef struct House {
    double   x, z, y;              /* centre, floor */
    double   w, d;                 /* unrotated footprint */
    int      type, rot, site;
    int      wall_style, roof_style;
    double   door_x, door_z;       /* waypoint 1.5 m outside the main door */
    double   var;                  /* tint 0.94..1.06 */
    double   lift;                 /* design maps: floor raised this far above its pad (stands on a podium) */
    int      pad_only;             /* retain the grading of a removed building */
} House;

/* House-local (x right along the front, z back; front wall at -d/2) -> world. */
static inline void house_to_world(const House *h, double lx, double lz, double *wx, double *wz)
{
    switch (h->rot & 3) {
    case 0:  *wx = h->x + lx; *wz = h->z + lz; break;
    case 1:  *wx = h->x - lz; *wz = h->z + lx; break;
    case 2:  *wx = h->x - lx; *wz = h->z - lz; break;
    default: *wx = h->x + lz; *wz = h->z - lx; break;
    }
}
/* World-axis half extents (walls only, or + roof overhang). */
static inline void house_half(const House *h, int with_roof, double *hx, double *hz)
{
    const double a = h->w * 0.5 + (with_roof ? HOUSE_GABLE_OVER : 0.0), b = h->d * 0.5 + (with_roof ? HOUSE_EAVES : 0.0);
    if (h->rot & 1) { *hx = b; *hz = a; } else { *hx = a; *hz = b; }
}

/* Baked door record (written to MAPSEC_DOORS). */
typedef struct DoorRec {
    double   hx, hz, y, w, h;      /* hinge (world), bottom, leaf size */
    int      dir_closed, dir_open, house;
    uint32_t coll;
} DoorRec;

typedef struct Map {
    uint64_t seed;
    double   h[HM_N * HM_N];       /* metres, row-major (z, x) */
    uint16_t hq[HM_N * HM_N];      /* quantised heights (1/256 m): the single source for file + meshes */
    float    lit[HM_N * HM_N][3];  /* baked terrain colour per sample, 0..255 (lighting.c) */
    float    light[HM_N * HM_N][3];/* light factor per sample (ambient*AO + sun*shadow), for ribbons/water */
    uint8_t  detail[HM_N * HM_N];  /* detail-texture weight per sample */
    uint8_t  roadmask[HM_N * HM_N];/* 0..255: road shoulder (dirt tint in the terrain colour) */
    /* Design maps (tools/baker/design.c; all zero for seed maps) */
    int      design;
    uint8_t  wclass[HM_N * HM_N];  /* 0 land, 1 sea, 2 lake, 3 river, 4 pond */
    uint8_t  forest[HM_N * HM_N];  /* tree cover 0..255 traced from the picture */
    uint8_t  field[HM_N * HM_N];   /* crops: 0 none, 1 golden, 2 ploughed, 3 green */
    uint8_t  rocky[HM_N * HM_N];   /* rocky hill tops 0..255 */
    int      nbridges;
    Bridge   bridges[MAX_BRIDGES];
    int      ndecos;
    Deco     decos[MAX_DECOS];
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
    int      loot_roads; /* prefix eligible for roadside loot; zero = all */
    Road     roads[MAX_ROADS];
    int      roads_failed;         /* A* found no path for this many edges */
    /* Statics (stage 8) */
    int      ntrees, nrocks;
    Tree     trees[MAX_TREES];
    Rock     rocks[MAX_ROCKS];
    /* Settlements (stage 6) */
    int      nhouses;
    House    houses[MAP_MAX_HOUSES];
    /* Compound perimeter (stage 7): wall pieces as world AABBs {x0, z0, x1, z1}, base height */
    int      nwalls, ngates;
    double   walls[96][4];
    double   wall_y;
    double   wall_rect[4];         /* perimeter {x0, z0, x1, z1} (design maps may set it; else the square) */
    double   east_gate_z;
} Map;

typedef struct MapStats {
    double h_min, h_max, h_mean;
    double water_pct;              /* samples below sea level */
    double slope_max_pct, slope_mean_pct;
    uint32_t terrain_vertices, terrain_tris_lod0, terrain_tris_lod1;
    uint32_t chunk_tris_lod0_max, chunk_tris_lod1_max, water_tris, road_tris;
    double   road_m, road_grade_max_pct;
    int      towns, compound;
    double   comp_x, comp_z, comp_town_m;   /* compound centre, distance to the nearest town */
    int      loot, loot_indoor, loot_compound, loot_outdoor, loot_t3, loot_bad;   /* M16 */
    int      loot_t1, loot_t2, loot_site;   /* design maps: per tier, points in landmark yards */
    int      flight_paths;                  /* M20 */
    int      landing, landing_bad;          /* M24 */
    int      landing_site_min;              /* design maps: fewest landing points at one place */
    int      trees, rocks, trees_chunk_max;
    uint32_t static_tris_lod0, static_tris_lod1;
    /* View audit (stage 16): worst eye-height view */
    uint32_t audit_tris, audit_draws, audit_views;
    double   audit_x, audit_z, audit_yaw;
    uint32_t audit_alt_tris, audit_alt_draws;   /* at helicopter altitude (M20 budget) */
    uint32_t audit_air_tris;                    /* parachute descent views (milestone 3) */
    double   audit_air_x, audit_air_z, audit_air_h;
    uint32_t colliders, grid_indices, grid_cell_max;
    int      houses, houses_town_min, houses_town_max, farms, doors, two_storey, bunkers, towers, gates;
    double   pad_slope_max_pct;
    int      unreachable_sites, unreachable_doors;
    uint32_t house_tris_lod0, house_tris_lod1;
    uint32_t audit_town_tris, audit_town_draws;   /* worst view within 60 m of a town centre */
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
void roads_carve(Map *m);
int  road_add_design(Map *m, const double *x, const double *z, int n, int asphalt);   /* design maps */                            /* stage 5b: carve road bands, paint shoulders */
void roads_measure(Map *m, MapStats *s);             /* after quantize: grade on the final heights */
void farms_place(Map *m);                            /* lone farms (after roads): new MAP_SITE_FARM sites */
void settlements_place(Map *m);
void settlements_place_more(Map *m);                 /* the same, keeping existing buildings */                      /* stage 6: buildings in towns and farms */
void house_pads(Map *m);
int  house_add_explicit(Map *m, int type, int site, double x, double z, int rot, double y, double ustyle);                             /* flatten under each building */
void reach_check(const Map *m, MapStats *s);         /* walkable flood fill: sites + doors */
int  reach_ok(double x, double z);                    /* after reach_check: 1 if (x, z) is in the walkable region */
uint32_t house_emit(const Map *m, const House *h, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                    double *ymin, double *ymax, int parts);
/* Appends the colliders of every building (walls, partitions, floors, stairs,
 * roofs, door blockers) and fills the door records. */
void building_colliders(const Map *m, Bytes *coll, DoorRec *doors, int *ndoors);
/* Compound wall pieces whose centre lies in chunk (cx, cz): appended to its mesh. */
uint32_t compound_walls_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0,
                             double *ymin, double *ymax);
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
int  actors_write(const char *path);                  /* M15 soldier -> actors.bin; 0 = ok */
int  sounds_write(const char *path, const char *wav_dir); /* M30 sound effects -> sounds.bin (+ WAVs); 0 = ok */
int  ui_write(const char *path, const Map *m);        /* M18 UI atlas + HUD font (+ map picture, v4) -> ui.bin; 0 = ok */
/* Stage 12 (M16): loot points from the built colliders; returns the count. */
typedef struct LootPt { double x, y, z; int tier, cat, kind; } LootPt;   /* kind 0 indoor, 1 compound, 2 outdoor */
int  loot_place(const Map *m, const Bytes *coll, uint32_t ncoll, LootPt *pts, int cap, MapStats *st);
/* Stage 14 (M20): helicopter flight paths; returns the count (MAP_FLIGHT_COUNT when it passes). */
#define FLIGHT_ALT_M  120.0
typedef struct FlightPath { double x0, z0, x1, z1, alt, land, ang, off; int pois; } FlightPath;
int  flight_paths(const Map *m, FlightPath *out, MapStats *st);
typedef struct LandPt { double x, y, z; int site; } LandPt;
int  landing_place(const Map *m, const Bytes *coll, uint32_t ncoll, LandPt *out, MapStats *st);   /* M24 */

int  preview_write_bmp(const Map *m, const char *path);

/* Design maps (hand-made layout, design/map_layout.txt): stages 1-6 from the layout. */
int  design_load(const char *path);                  /* 0 = ok; prints the error */
void design_build(Map *m);                           /* terrain, water, sites, pads, roads, carve, fields, houses */
/* Bridge decks, piers and rails of chunk (cx, cz) / their colliders. */
uint32_t bridges_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                      double *ymin, double *ymax);
void bridge_colliders(const Map *m, Bytes *coll);
uint32_t decos_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                    double *ymin, double *ymax);
void audit_run(const Map *m, const TerrainMesh *t, uint32_t apron_tris, MapStats *s);
void colliders_build(const Map *m, Bytes *coll, uint32_t *ncoll, Bytes *grid, uint32_t *nidx, MapStats *s,
                     DoorRec *doors, int *ndoors);

typedef struct OutSection { uint32_t id, count, stride, size; const uint8_t *data; } OutSection;
/* Writes the map.bin container. Returns 0 on success. */
int  mapfile_write(uint32_t magic, uint32_t version, uint64_t seed, const OutSection *sec, uint32_t nsec, const char *path,
                   uint32_t *out_crc, uint32_t *out_size);

int  stats_format(const Map *m, const MapStats *s, char *buf, int cap);

#endif /* SR_BAKER_H */
