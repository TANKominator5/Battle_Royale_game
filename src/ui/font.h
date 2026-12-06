/*
 * Survive Royale - built-in 5x7 bitmap font (own design, ASCII 32..126;
 * lowercase is drawn with the uppercase glyphs).
 *
 * M18: the baker compiles this table and bakes the atlas into ui.bin
 * (top-left 128 x 128 of the UI texture, next to the HUD font); the game
 * only builds it at runtime as a fallback when ui.bin is missing.
 *
 * Texture: FONT_TEX_W x FONT_TEX_H, GL_LUMINANCE_ALPHA.
 *   rows 0..47:  16x6 cells of 8x8 px; glyph pixels at (cell + 1, cell + 1);
 *                cell 95 is solid white (untextured quads)
 *   rows 64..127: anti-aliased shapes for controls (M3): disc and ring,
 *                SHAPE_SIZE px each
 * Text, rectangles and control shapes share one texture and one draw call.
 */
#ifndef SR_FONT_H
#define SR_FONT_H

#include <stdint.h>

#define FONT_TEX_W      128
#define FONT_TEX_H      128
#define SHAPE_SIZE      64

enum { SHAPE_DISC = 0, SHAPE_RING = 1 };
#define FONT_CELL       8
#define FONT_GLYPH_W    5
#define FONT_GLYPH_H    7
#define FONT_ADVANCE    6     /* glyph + 1 px spacing */
#define FONT_LINE_H     9

/* Fills `out` (FONT_TEX_W * FONT_TEX_H * 2 bytes, LA88) with the atlas. */
void font_build_atlas(uint8_t *out);

/* Texel rectangle of a character's glyph (x0,y0 inclusive, x1,y1 exclusive). */
void font_glyph_rect(char c, int *x0, int *y0, int *x1, int *y1);

/* The 5x7 rows of a glyph ("..#.. ...", '#' = set), or NULL (the baker
 * reuses them for the HUD font's capitals, digits and punctuation). */
const char *font_glyph_rows(char c);

/* Texel coordinates of the centre of the solid white cell. */
void font_white_texel(float *u, float *v);

/* Texel rectangle of a control shape (SHAPE_DISC / SHAPE_RING). */
void font_shape_rect(int shape, float *x0, float *y0, float *x1, float *y1);

#endif /* SR_FONT_H */
