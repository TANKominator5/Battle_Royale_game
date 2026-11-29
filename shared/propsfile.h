/*
 * Survive Royale - props.bin format: baked non-map assets (textures now;
 * small meshes later). Same container as map.bin (shared/mapfile.h: 128-byte
 * header, 32-byte section table entries, 16-byte aligned sections, header +
 * body CRC32) with its own magic. Map-specific header fields are written but
 * not checked for props.
 */
#ifndef SR_PROPSFILE_H
#define SR_PROPSFILE_H

#include "mapfile.h"

#define PROPSFILE_MAGIC     0x52504252u   /* "BRPR" read as little-endian u32 */
#define PROPSFILE_VERSION   1u

/* Section ids (frozen). Texture sections hold every mip level from the base
 * size down to 1x1, concatenated, no padding:
 *   MS_COUNT = number of levels, MS_STRIDE = base width (= height, POT). */
enum PropsSectionId {
    PROPSEC_DETAIL_ETC1 = 1,   /* GL_ETC1_RGB8_OES blocks, 8 bytes per 4x4 (min 1 block) */
    PROPSEC_DETAIL_565  = 2    /* RGB565 little-endian, w*h*2 bytes per level */
};

#define PROPS_DETAIL_SIZE   256u
#define PROPS_DETAIL_REPEAT_M 8.0f         /* world metres per detail-texture tile */

static inline uint32_t props_etc1_level_bytes(uint32_t size)
{
    const uint32_t b = (size + 3u) / 4u;
    return b * b * 8u;
}
static inline uint32_t props_565_level_bytes(uint32_t size) { return size * size * 2u; }

#endif /* SR_PROPSFILE_H */
