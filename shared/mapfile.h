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
#define MAPFILE_VERSION       1u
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
    MAPSEC_HEIGHTMAP = 1,   /* u16[MAP_HM_RES^2], row-major (z rows, x columns) */
    MAPSEC_STATS     = 15   /* ASCII baker stats line, informational */
};

/* RNG feature ids for per-feature streams (PLAN.md 6.1): frozen forever. */
enum MapFeatureId {
    FEAT_TERRAIN = 1, FEAT_WATER = 2, FEAT_SITES = 3, FEAT_ROADS = 4, FEAT_SETTLE = 5,
    FEAT_COMPOUND = 6, FEAT_TREES = 7, FEAT_ROCKS = 8, FEAT_LOOT = 9, FEAT_LANDING = 10,
    FEAT_FLIGHT = 11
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
