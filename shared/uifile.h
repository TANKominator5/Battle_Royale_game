/*
 * Survive Royale - ui.bin format (M18): the UI texture and the HUD font.
 * Same container as map.bin (shared/mapfile.h) with its own magic, baked by
 * tools/baker (--ui-out). Kept out of props.bin so the locked map files stay
 * byte-identical (config/map_lock.txt).
 *
 * Atlas: UI_ATLAS_W x UI_ATLAS_H LA88 (L = 255 fill / 0 outline, A = coverage).
 *   (0, 0) .. (128, 128): the 5x7 dev font, white cell and control shapes
 *                         (same layout as src/ui/font.c, baked instead of
 *                         generated at runtime);
 *   the rest:             the HUD font, own design (stroke font from 5x9 cell
 *                         grids, upper and lower case, baked dark outline).
 * Metrics: UI_GLYPH_COUNT records for ASCII 32..126.
 */
#ifndef SR_UIFILE_H
#define SR_UIFILE_H

#include "mapfile.h"

#define UIFILE_MAGIC        0x49554252u   /* "RBUI" read as little-endian u32 */
#define UIFILE_VERSION      3u            /* v2: weapon silhouettes; v3 (M22): scope mask + ring */
#define UI_ATLAS_W          256u
#define UI_ATLAS_H          512u          /* v2: weapon silhouettes below y 256 */
#define UI_GLYPH_FIRST      32
#define UI_GLYPH_COUNT      95

enum UiSectionId {
    UISEC_ATLAS   = 1,      /* UI_ATLAS_W * UI_ATLAS_H * 2 bytes */
    UISEC_GLYPHS  = 2,      /* UI_GLYPH_COUNT records of UI_GLYPH_SIZE */
    UISEC_ICONS   = 3       /* UI_ICON_COUNT records of UI_ICON_SIZE: weapon silhouettes */
};

/* HUD font geometry, atlas pixels: the line box runs from y = 0 (ascender
 * top = cap top) to UI_FONT_LINE_PX; glyph bitmaps are placed relative to
 * the pen at the top of that box. */
#define UI_FONT_CAP_PX      14            /* cap height incl. stroke */
#define UI_FONT_LINE_PX     20

/* Weapon silhouettes (shared/weapon_shapes.h order), white with a dark
 * outline, below the glyphs (y >= 256). Record: u16 x, y, w, h. */
#define UI_ICON_COUNT   11            /* = WEAPON_SHAPE_COUNT */
#define UI_ICON_SIZE    8
#define UI_ICON_W       62
#define UI_ICON_H       26
#define UI_ICON_Y       256           /* 4 per row from here */
/* M22 sights: quarter textures of a circle whose centre is their bottom-right
 * corner (mirror the UVs for the other quarters). MASK: opaque outside the
 * circle (scope view). RING: a thin anti-aliased ring (red dot housing). */
#define UI_QUARTER_S    128
#define UI_MASK_X       0
#define UI_MASK_Y       352
#define UI_RING_X       128
#define UI_RING_Y       352

#define UI_GLYPH_SIZE   8
#define UGL_X       0   /* u8 atlas x */
#define UGL_Y       1   /* u8 atlas y */
#define UGL_W       2   /* u8 */
#define UGL_H       3   /* u8 */
#define UGL_XOFF    4   /* int8: bitmap left - pen x */
#define UGL_YOFF    5   /* int8: bitmap top - line top */
#define UGL_ADV     6   /* u8 advance */

#endif /* SR_UIFILE_H */
