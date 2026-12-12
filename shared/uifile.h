/*
 * Survive Royale - ui.bin format (M18): the UI texture and the HUD font.
 * Same container as map.bin (shared/mapfile.h) with its own magic, baked by
 * tools/baker (--ui-out). Kept out of props.bin so the locked map files stay
 * byte-identical (config/map_lock.txt).
 *
 * Atlas: UI_ATLAS_W x UI_ATLAS_H LA88 (L = 255 fill / 0 outline, A = coverage),
 * stored since v4 as RGBA in a UI_TEX_W x UI_TEX_H texture together with the map.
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
#define UIFILE_VERSION      6u            /* v2: weapon silhouettes; v3 (M22): scope mask + ring; v4: RGBA + map; v5: button icons; v6: place names */
#define UI_ATLAS_W          256u          /* the UI part (fonts, shapes, icons): x 0..255 of the texture */
#define UI_ATLAS_H          512u          /* v2: weapon silhouettes below y 256 */
/* v4 (user after M31: live map + minimap): the texture is UI_TEX_W x UI_TEX_H RGBA8888; the UI
 * part keeps its layout as (L, L, L, A); the island map picture (north = -Z at the top,
 * 1000 m across) sits at (UI_MAP_X, UI_MAP_Y), UI_MAP_S square, baked from the locked map. */
#define UI_TEX_W            512u
#define UI_TEX_H            512u
#define UI_MAP_X            256u
#define UI_MAP_Y            0u
#define UI_MAP_S            256u
/* v5 (user: icons instead of button text): white icons with a dark outline, UI_BTNICON_S
 * square, UI_BTNICON_PER_ROW per row from (UI_BTNICON_X, UI_BTNICON_Y), UI_BTNICON_PITCH apart. */
#define UI_BTNICON_X        256u
#define UI_BTNICON_Y        256u
#define UI_BTNICON_S        48u
#define UI_BTNICON_PITCH    50u
#define UI_BTNICON_PER_ROW  5u
enum UiButtonIcon {
    UBI_FIRE = 0, UBI_SCOPE, UBI_RELOAD, UBI_JUMP, UBI_VAULT, UBI_CROUCH, UBI_MED, UBI_BAG, UBI_PAUSE,
    UBI_DOOR_OPEN, UBI_DOOR_CLOSE, UBI_CHUTE, UBI_EXIT, UBI_CLOSE, UBI_COUNT
};
#define UI_GLYPH_FIRST      32
#define UI_GLYPH_COUNT      95

enum UiSectionId {
    UISEC_ATLAS   = 1,      /* v4: UI_TEX_W * UI_TEX_H * 4 bytes (RGBA) */
    UISEC_GLYPHS  = 2,      /* UI_GLYPH_COUNT records of UI_GLYPH_SIZE */
    UISEC_ICONS   = 3,      /* UI_ICON_COUNT records of UI_ICON_SIZE: weapon silhouettes */
    UISEC_NAMES   = 4       /* v6: up to UI_MAX_NAMES records of UI_NAME_SIZE: place names for the full map */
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

/* Place name: u16 x, u16 z (1/16 m), then the name, NUL-padded (capitals, digits, spaces). */
#define UI_MAX_NAMES    16
#define UI_NAME_SIZE    24
#define UI_NAME_LEN     20

#define UI_GLYPH_SIZE   8
#define UGL_X       0   /* u8 atlas x */
#define UGL_Y       1   /* u8 atlas y */
#define UGL_W       2   /* u8 */
#define UGL_H       3   /* u8 */
#define UGL_XOFF    4   /* int8: bitmap left - pen x */
#define UGL_YOFF    5   /* int8: bitmap top - line top */
#define UGL_ADV     6   /* u8 advance */

#endif /* SR_UIFILE_H */
