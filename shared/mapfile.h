/*
 * Survive Royale - map.bin format (PLAN.md section 6.2). Shared by the host
 * baker (writer) and the game (reader). Constants and byte offsets only: no
 * generation code may live in shared/.
 *
 * Rules: little-endian, fixed-width fields, explicit byte offsets (never raw
 * struct dumps), sections 16-byte aligned, CRC32 (IEEE) checks.
 *
 * Layout v1:
 *   [0,128)            header (MH_* offsets below)
 *   [128, 128+32*N)    section table, N entries of 32 bytes (MS_* offsets)
 *   sections           each at a 16-byte aligned offset
 * file_crc   = CRC32 of bytes [128, file_size)
 * header_crc = CRC32 of bytes [0, 128) with the header_crc field set to 0
 */
#ifndef SR_MAPFILE_H
#define SR_MAPFILE_H

#include <stdint.h>

#define MAPFILE_MAGIC         0x504D5242u   /* "BRMP" read as little-endian u32 */
#define MAPFILE_VERSION       9u           /* v2 (M6): + terrain chunks, VB, IB; v3 (M10): + sites, roads, sea apron;
                                             * v4 (M12): + colliders, collision grid; v5 (M13): + houses;
                                             * v6 (M13b): building types, farms, doors, floors; v7 (M16): + loot points;
                                             * v8 (M20): + helicopter flight paths */
#define MAPFILE_HEADER_SIZE   128u
#define MAPFILE_SECTION_SIZE  32u
#define MAPFILE_ALIGN         16u
#define MAPFILE_MAX_SECTIONS  32u

/* World constants carried in the header (the game checks them). */
#define MAP_SIZE_MM           1000000u      /* 1000 m */
#define MAP_HM_RES            513u          /* heightmap samples per side */
#define MAP_CHUNK_COUNT       16u           /* 16 x 16 chunks of 62.5 m */
#define MAP_GRID_COUNT        32u           /* 32 x 32 cells of 31.25 m */
#define MAP_HEIGHT_UNITS      256.0f        /* u16 heightmap units per metre */
#define MAP_SEA_LEVEL_M       10.0f
/* Sun direction (towards the sun), unit length: azimuth 40 deg clockwise from
 * -Z, elevation 25 deg. Exact constants (no trig) so the baker's lighting and
 * the game's sky glow agree bit-for-bit. */
#define MAP_SUN_X             0.5826f
#define MAP_SUN_Y             0.4226f
#define MAP_SUN_Z             (-0.6943f)

/* Header byte offsets (all u32 unless noted). */
#define MH_MAGIC          0
#define MH_VERSION        4
#define MH_SEED_LO        8
#define MH_SEED_HI        12
#define MH_MAP_SIZE_MM    16
#define MH_HM_RES         20
#define MH_CHUNK_COUNT    24
#define MH_GRID_COUNT     28
#define MH_SECTION_COUNT  32
#define MH_SECTION_TABLE  36   /* offset of the section table (= 128) */
#define MH_FILE_SIZE      40
#define MH_FILE_CRC       44
#define MH_HEADER_CRC     48
/* 52..127 reserved, zero */

/* Section table entry byte offsets (all u32). */
#define MS_ID      0
#define MS_OFFSET  4
#define MS_SIZE    8
#define MS_CRC     12
#define MS_COUNT   16   /* elements */
#define MS_STRIDE  20   /* bytes per element (0 = opaque) */
/* 24..31 reserved, zero */

/* Section ids: values are frozen forever; new sections append new ids. */
enum MapSectionId {
    MAPSEC_HEIGHTMAP  = 1,  /* u16[MAP_HM_RES^2], row-major (z rows, x columns) */
    MAPSEC_CHUNKS     = 2,  /* MAP_CHUNK_COUNT^2 entries of MAP_CHUNK_ENTRY_SIZE (MC_* offsets) */
    MAPSEC_VB_TERRAIN = 3,  /* terrain vertices, MAP_VERTEX_STRIDE bytes each */
    MAPSEC_IB_TERRAIN = 4,  /* u16 indices, relative to each draw's first vertex */
    MAPSEC_SITES      = 5,  /* MAP_SITE_SIZE records (MSI_* offsets), count = sites */
    MAPSEC_ROADS      = 6,  /* MAP_ROADPT_SIZE road polyline points (MRP_*), grouped by road id */
    MAPSEC_APRON      = 7,  /* sea beyond the map edge: u32 nv, u32 ni, nv world vertices in
                             * MAP_APRON_UNITS per metre (absolute x/z), ni u16 indices */
    MAPSEC_COLLIDERS  = 8,  /* MAP_COLLIDER_SIZE records (Collider16, MCL_* offsets) */
    MAPSEC_GRID       = 9,  /* MAP_GRID_COUNT^2 cells {u16 first, u16 count}, then u16 collider
                             * indices; count = index entries, stride 0 */
    MAPSEC_HOUSES     = 10, /* MAP_HOUSE_SIZE records (MHO_* offsets) */
    MAPSEC_DOORS      = 11, /* MAP_DOOR_SIZE records (MDR_* offsets) */
    MAPSEC_LOOT       = 12, /* MAP_LOOT_SIZE records (MLT_* offsets): baked loot points (M16) */
    MAPSEC_FLIGHT     = 13, /* MAP_FLIGHT_COUNT records (MFL_* offsets): helicopter flight paths (M20) */
    MAPSEC_LANDING    = 14, /* MAP_LANDING_COUNT records (MLD_* offsets): bot landing points (M24) */
    MAPSEC_STATS      = 15  /* ASCII baker stats line, informational */
};

/* ---- Terrain meshes (M6) --------------------------------------------------
 * Vertex (12 bytes): int16 x, y, z, w | u8 r, g, b, a.
 * w=0: ground grain, 1/2: vertical grain XY/ZY, 3/4: brick XY/ZY.
 * w<0: blue-channel atlas coordinates, -(1 + u + 128*v), u,v in 2px units.
 *   x, z: chunk-local, MAP_POS_UNITS per metre (0..8000 for 62.5 m)
 *   y:    absolute height, MAP_POS_UNITS per metre
 *   rgb:  baked colour; a = detail-texture weight (0..255)
 * Chunk c = cz * MAP_CHUNK_COUNT + cx has its origin at (cx, cz) * MAP_CHUNK_M.
 * Each chunk has LOD0 (MAP_LOD0_QUADS^2 quads) and LOD1 (MAP_LOD1_QUADS^2),
 * both with MAP_SKIRT_M deep skirts around the edge (crack hiding). */
#define MAP_VERTEX_STRIDE     12u
#define MAP_SURFACE_UV(u,v) (-(1 + (u) + 128 * (v)))
#define MAP_POS_UNITS         128.0f
#define MAP_CHUNK_M           62.5f
#define MAP_LOD0_QUADS        16u
#define MAP_LOD1_QUADS        8u
#define MAP_SKIRT_M           4.0f
#define MAP_CHUNK_ENTRY_SIZE  64u
/* Chunk entry byte offsets (u32): offsets are bytes within the VB/IB sections. */
#define MC_LOD0_VB      0
#define MC_LOD0_VCOUNT  4
#define MC_LOD0_IB      8
#define MC_LOD0_ICOUNT  12
#define MC_LOD1_VB      16
#define MC_LOD1_VCOUNT  20
#define MC_LOD1_IB      24
#define MC_LOD1_ICOUNT  28
#define MC_MIN_Y        32   /* lowest y incl. skirts, MAP_POS_UNITS (signed in u32) */
#define MC_MAX_Y        36
#define MC_MIN_X        40   /* exact xz extent of all geometry (v5): chunk-local, MAP_POS_UNITS, signed */
#define MC_MAX_X        44   /*   (canopies and roofs can overhang the 62.5 m square) */
#define MC_MIN_Z        48
#define MC_MAX_Z        52
/* 56..63 reserved, zero */

/* ---- Sites, roads, sea (M10) ---------------------------------------------
 * Water: one flat plane at MAP_SEA_LEVEL_M (sea on one map edge + optional
 * lake at the same level), baked into the chunk meshes as opaque quads;
 * terrain cells fully under water are dropped. Roads are ribbons laid on the
 * carved terrain, also part of the chunk meshes. */
#define MAP_MAX_SITES         16u
#define MAP_SITE_SIZE         16u
#define MSI_X        0   /* u16, 1/16 m */
#define MSI_Z        2   /* u16, 1/16 m */
#define MSI_RADIUS   4   /* u16, 1/16 m (pad radius; compound: half side) */
#define MSI_Y        6   /* int16, MAP_POS_UNITS (pad height) */
#define MSI_TYPE     8   /* u8: MAP_SITE_TOWN or MAP_SITE_COMPOUND */
/* 9..15 reserved, zero */
#define MAP_SITE_TOWN         1u
#define MAP_SITE_COMPOUND     2u
#define MAP_SITE_FARM         3u   /* lone farm (v6): farmhouse + barn + shed, no road of its own */

#define MAP_MAX_ROAD_POINTS   4096u
#define MAP_ROADPT_SIZE       8u
#define MRP_X        0   /* u16, 1/16 m */
#define MRP_Z        2   /* u16, 1/16 m */
#define MRP_Y        4   /* int16, MAP_POS_UNITS (road surface) */
#define MRP_ROAD     6   /* u8 road id (consecutive points with the same id form one polyline) */
#define MRP_FLAGS    7   /* u8: MAP_ROAD_ASPHALT */
#define MAP_ROAD_ASPHALT      1u
#define MAP_ROAD_WIDTH_M      6.0f

#define MAP_APRON_UNITS       16.0f     /* apron vertex units per metre (absolute, +-2 km) */

/* ---- Colliders (M12) ---------------------------------------------------------
 * Collider16: axis-aligned bounds (int16, MAP_COLL_UNITS per metre, absolute),
 * type, flags, owner. A cylinder is a vertical cylinder inscribed in its
 * (square) bounds: centre = mid, radius = half the x extent. Buildings rotate
 * only in 90 degree steps, so boxes stay axis-aligned. Grid: 32 x 32 cells of
 * MAP_GRID_CELL_M; a collider is listed in every cell its xz bounds touch. */
#define MAP_MAX_COLLIDERS     16384u   /* hand-made map: bridges + landmarks (was 8192) */
#define MAP_MAX_GRID_INDICES  32768u
#define MAP_COLLIDER_SIZE     16u
#define MAP_COLL_UNITS        16.0f
#define MAP_GRID_CELL_M       31.25f
#define MAP_GRID_HEADER_SIZE  (MAP_GRID_COUNT * MAP_GRID_COUNT * 4u)
#define MCL_MINX     0   /* int16 */
#define MCL_MINY     2
#define MCL_MINZ     4
#define MCL_MAXX     6
#define MCL_MAXY     8
#define MCL_MAXZ     10
#define MCL_TYPE     12  /* u8: MAP_COLL_BOX / MAP_COLL_CYL */
#define MCL_FLAGS    13  /* u8: MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA */
#define MCL_OWNER    14  /* u16: owning house / bunker, 0xFFFF = none */
#define MAP_COLL_BOX          1u
#define MAP_COLL_CYL          2u
#define MAP_COLL_MOVE         1u   /* blocks characters */
#define MAP_COLL_SHOT         2u   /* blocks bullets and sight */
#define MAP_COLL_CAMERA       4u   /* pushes the third-person camera in (walls; not thin trunks) */
#define MAP_COLL_DOOR         8u   /* door blocker: active only while its door is closed (owner = door) */
#define MAP_COLL_FLOOR        16u  /* walkable top (upper floors, stair steps) */
#define MAP_COLL_PERIMETER    32u  /* compound wall segment for both map views */
#define MAP_COLL_OWNER_NONE   0xFFFFu

/* ---- Houses (M13) -------------------------------------------------------------
 * Centre, floor height, footprint (unrotated W x D: W along the front wall,
 * front at local -Z), rotation in 90 degree steps (local -> world: rot 1 maps
 * local +X to world +Z), owning site, and the door waypoint 1.5 m outside the
 * door (for AI and loot later). Walls, roof and floor are in the chunk meshes,
 * their colliders in COLLIDERS (owner = house index). */
#define MAP_MAX_HOUSES        160u
#define MAP_HOUSE_TYPES       32u  /* 0 cottage, 1 family house, 2 two-storey, 3 flat-roof block, 4 barn, 5 shed,
                                    * 6 bunker, 7 watchtower (compound, M14), 8 resort lodge, 9 cabin, 10..12 grand
                                    * hotel + wings, 13..22 landmarks (hand-made map); 23..31 free */
#define MAP_HOUSE_SIZE        16u
#define MHO_X        0   /* u16, 1/16 m */
#define MHO_Z        2
#define MHO_Y        4   /* int16, MAP_POS_UNITS: floor */
#define MHO_TYPE     6   /* u8 building type 0..MAP_HOUSE_TYPES-1 */
#define MHO_ROT      7   /* u8 0..3 */
#define MHO_SITE     8   /* u8 */
#define MHO_HALF_W   9   /* u8, 1/4 m (unrotated) */
#define MHO_HALF_D   10  /* u8, 1/4 m (unrotated) */
#define MHO_FLAGS    11  /* u8: bit 0 two storeys; bits 4-5 wall style, bits 6-7 roof style */
#define MHO_DOOR_X   12  /* u16, 1/16 m: door waypoint */
#define MHO_DOOR_Z   14

/* ---- Doors (M13b) --------------------------------------------------------------
 * A hinged leaf. Closed, it runs from the hinge along DIR_CLOSED; open, along
 * DIR_OPEN (perpendicular, into the building). Directions: 0 +X, 1 +Z, 2 -X,
 * 3 -Z. COLL is the MAP_COLL_DOOR collider that fills the doorway while the
 * door is closed. */
#define MAP_MAX_DOORS         192u

/* ---- Loot points (M16, PLAN.md Q5) --------------------------------------------
 * Positions plus a quality tier and a category hint are baked; the concrete
 * item is rolled per match by the game. y is the floor the item lies on. */
#define MAP_MAX_LOOT          240u   /* hand-made map (milestone 3): landmark yards + roads (was 192) */
#define MAP_LOOT_SIZE         8u
#define MLT_X        0   /* u16, 1/16 m */
#define MLT_Z        2   /* u16, 1/16 m */
#define MLT_Y        4   /* int16, MAP_POS_UNITS */
#define MLT_TIER     6   /* u8 1..3 */
#define MLT_CAT      7   /* u8 MAP_LOOT_CAT_* */
/* ---- Flight paths (M20) ----------------------------------------------------
 * Straight lines from the sea across the island and out over the sea again,
 * at a fixed altitude; the game picks one per match. */
#define MAP_FLIGHT_COUNT      8u
#define MAP_FLIGHT_SIZE       12u
#define MFL_X0       0   /* int16, 1/8 m (may lie outside the 1 km map) */
#define MFL_Z0       2
#define MFL_X1       4
#define MFL_Z1       6
#define MFL_ALT      8   /* u16, 1/16 m above sea level 0 */
#define MFL_POIS     10  /* u8: towns / compound passed within 150 m */

/* ---- Bot landing points (M24) ------------------------------------------------
 * Where bots appear on the ground: near towns, farms and the compound, above
 * the water, at least 1 m from any collider, reachable on foot. The game
 * picks 20 of them per match. */
#define MAP_LANDING_COUNT     40u
#define MAP_LANDING_SIZE      8u
#define MLD_X        0   /* u16, 1/16 m */
#define MLD_Z        2   /* u16, 1/16 m */
#define MLD_Y        4   /* int16, MAP_POS_UNITS */
#define MLD_SITE     6   /* u8: nearest site index */

enum { MAP_LOOT_CAT_ANY = 0, MAP_LOOT_CAT_WEAPON = 1, MAP_LOOT_CAT_ARMOUR = 2, MAP_LOOT_CAT_MED = 3,
       MAP_LOOT_CAT_AMMO = 4, MAP_LOOT_CAT_COUNT = 5 };
#define MAP_DOOR_SIZE         24u
#define MDR_HINGE_X  0   /* int32, MAP_POS_UNITS */
#define MDR_HINGE_Z  4   /* int32 */
#define MDR_Y        8   /* int16, MAP_POS_UNITS: bottom of the leaf */
#define MDR_W        10  /* u16, MAP_POS_UNITS: leaf width */
#define MDR_H        12  /* u16, MAP_POS_UNITS: leaf height */
#define MDR_DIR_CLOSED 14 /* u8 0..3 */
#define MDR_DIR_OPEN 15  /* u8 0..3 */
#define MDR_HOUSE    16  /* u16 */
#define MDR_COLL     18  /* u16 collider index */
/* 20..23 reserved */
#define MAP_DOOR_THICK_M      0.05f

/* RNG feature ids for per-feature streams (PLAN.md 6.1): frozen forever. */
enum MapFeatureId {
    FEAT_TERRAIN = 1, FEAT_WATER = 2, FEAT_SITES = 3, FEAT_ROADS = 4, FEAT_SETTLE = 5,
    FEAT_COMPOUND = 6, FEAT_TREES = 7, FEAT_ROCKS = 8, FEAT_LOOT = 9, FEAT_LANDING = 10,
    FEAT_FLIGHT = 11, FEAT_FARMS = 12
};

/* ---- Little-endian access (portable on any host/target) ------------------ */

static inline uint32_t le_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint16_t le_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void le_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void le_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* ---- CRC32 (IEEE 802.3, reflected, poly 0xEDB88320) ---------------------- */

static inline uint32_t mapfile_crc32(uint32_t crc, const uint8_t *data, uint32_t len)
{
    static uint32_t table[256];
    static int ready = 0;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = 1;
    }
    crc = ~crc;
    for (uint32_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

#endif /* SR_MAPFILE_H */
