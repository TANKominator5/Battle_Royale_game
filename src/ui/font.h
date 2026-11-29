/*
 * Survive Royale - built-in 5x7 bitmap font (own design, ASCII 32..126;
 * lowercase is drawn with the uppercase glyphs).
 *
 * DEV EXCEPTION (PLAN.md 2.1): the 1-bit glyph table is expanded into a
 * texture once at GL init. M18 replaces it with a baked font in props.bin,
 * after which no texture is generated at runtime.
 *
 * Texture: FONT_TEX_W x FONT_TEX_H, GL_LUMINANCE_ALPHA, 16x6 cells of 8x8 px.
 * Glyph pixels sit at (cell + 1, cell + 1); cell 95 is solid white (for
 * untextured quads), so text and rectangles share one texture and one draw.
 */
#ifndef SR_FONT_H
#define SR_FONT_H

#include <stdint.h>

#define FONT_TEX_W      128
#define FONT_TEX_H      64
#define FONT_CELL       8
#define FONT_GLYPH_W    5
#define FONT_GLYPH_H    7
#define FONT_ADVANCE    6     /* glyph + 1 px spacing */
#define FONT_LINE_H     9

/* Fills `out` (FONT_TEX_W * FONT_TEX_H * 2 bytes, LA88) with the atlas. */
void font_build_atlas(uint8_t *out);

/* Texel rectangle of a character's glyph (x0,y0 inclusive, x1,y1 exclusive). */
void font_glyph_rect(char c, int *x0, int *y0, int *x1, int *y1);

/* Texel coordinates of the centre of the solid white cell. */
void font_white_texel(float *u, float *v);

#endif /* SR_FONT_H */
