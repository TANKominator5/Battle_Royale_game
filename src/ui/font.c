/* Survive Royale - built-in 5x7 bitmap font (see font.h). */
#include "ui/font.h"

#include <math.h>
#include <string.h>

/* Each glyph: 7 rows of 5 columns, '#' = set, rows separated by spaces. */
typedef struct Glyph {
    char        c;
    const char *rows;
} Glyph;

static const Glyph k_glyphs[] = {
    { ' ',  "..... ..... ..... ..... ..... ..... ....." },
    { '!',  "..#.. ..#.. ..#.. ..#.. ..#.. ..... ..#.." },
    { '"',  ".#.#. .#.#. .#.#. ..... ..... ..... ....." },
    { '#',  ".#.#. .#.#. ##### .#.#. ##### .#.#. .#.#." },
    { '$',  "..#.. .#### #.#.. .###. ..#.# ####. ..#.." },
    { '%',  "##... ##..# ...#. ..#.. .#... #..## ...##" },
    { '&',  ".##.. #..#. #.#.. .#... #.#.# #..#. .##.#" },
    { '\'', "..#.. ..#.. .#... ..... ..... ..... ....." },
    { '(',  "...#. ..#.. .#... .#... .#... ..#.. ...#." },
    { ')',  ".#... ..#.. ...#. ...#. ...#. ..#.. .#..." },
    { '*',  "..... ..#.. #.#.# .###. #.#.# ..#.. ....." },
    { '+',  "..... ..#.. ..#.. ##### ..#.. ..#.. ....." },
    { ',',  "..... ..... ..... ..... .##.. ..#.. .#..." },
    { '-',  "..... ..... ..... ##### ..... ..... ....." },
    { '.',  "..... ..... ..... ..... ..... .##.. .##.." },
    { '/',  "..... ....# ...#. ..#.. .#... #.... ....." },
    { '0',  ".###. #...# #..## #.#.# ##..# #...# .###." },
    { '1',  "..#.. .##.. ..#.. ..#.. ..#.. ..#.. .###." },
    { '2',  ".###. #...# ....# ...#. ..#.. .#... #####" },
    { '3',  "##### ...#. ..#.. ...#. ....# #...# .###." },
    { '4',  "...#. ..##. .#.#. #..#. ##### ...#. ...#." },
    { '5',  "##### #.... ####. ....# ....# #...# .###." },
    { '6',  "..##. .#... #.... ####. #...# #...# .###." },
    { '7',  "##### ....# ...#. ..#.. .#... .#... .#..." },
    { '8',  ".###. #...# #...# .###. #...# #...# .###." },
    { '9',  ".###. #...# #...# .#### ....# ...#. .##.." },
    { ':',  "..... .##.. .##.. ..... .##.. .##.. ....." },
    { ';',  "..... .##.. .##.. ..... .##.. ..#.. .#..." },
    { '<',  "...#. ..#.. .#... #.... .#... ..#.. ...#." },
    { '=',  "..... ..... ##### ..... ##### ..... ....." },
    { '>',  ".#... ..#.. ...#. ....# ...#. ..#.. .#..." },
    { '?',  ".###. #...# ....# ...#. ..#.. ..... ..#.." },
    { '@',  ".###. #...# ....# .##.# #.#.# #.#.# .###." },
    { 'A',  ".###. #...# #...# #...# ##### #...# #...#" },
    { 'B',  "####. #...# #...# ####. #...# #...# ####." },
    { 'C',  ".###. #...# #.... #.... #.... #...# .###." },
    { 'D',  "###.. #..#. #...# #...# #...# #..#. ###.." },
    { 'E',  "##### #.... #.... ####. #.... #.... #####" },
    { 'F',  "##### #.... #.... ####. #.... #.... #...." },
    { 'G',  ".###. #...# #.... #.### #...# #...# .####" },
    { 'H',  "#...# #...# #...# ##### #...# #...# #...#" },
    { 'I',  ".###. ..#.. ..#.. ..#.. ..#.. ..#.. .###." },
    { 'J',  "..### ...#. ...#. ...#. ...#. #..#. .##.." },
    { 'K',  "#...# #..#. #.#.. ##... #.#.. #..#. #...#" },
    { 'L',  "#.... #.... #.... #.... #.... #.... #####" },
    { 'M',  "#...# ##.## #.#.# #.#.# #...# #...# #...#" },
    { 'N',  "#...# #...# ##..# #.#.# #..## #...# #...#" },
    { 'O',  ".###. #...# #...# #...# #...# #...# .###." },
    { 'P',  "####. #...# #...# ####. #.... #.... #...." },
    { 'Q',  ".###. #...# #...# #...# #.#.# #..#. .##.#" },
    { 'R',  "####. #...# #...# ####. #.#.. #..#. #...#" },
    { 'S',  ".#### #.... #.... .###. ....# ....# ####." },
    { 'T',  "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#.." },
    { 'U',  "#...# #...# #...# #...# #...# #...# .###." },
    { 'V',  "#...# #...# #...# #...# #...# .#.#. ..#.." },
    { 'W',  "#...# #...# #...# #.#.# #.#.# #.#.# .#.#." },
    { 'X',  "#...# #...# .#.#. ..#.. .#.#. #...# #...#" },
    { 'Y',  "#...# #...# #...# .#.#. ..#.. ..#.. ..#.." },
    { 'Z',  "##### ....# ...#. ..#.. .#... #.... #####" },
    { '[',  ".###. .#... .#... .#... .#... .#... .###." },
    { '\\', "..... #.... .#... ..#.. ...#. ....# ....." },
    { ']',  ".###. ...#. ...#. ...#. ...#. ...#. .###." },
    { '^',  "..#.. .#.#. #...# ..... ..... ..... ....." },
    { '_',  "..... ..... ..... ..... ..... ..... #####" },
    { '`',  ".#... ..#.. ...#. ..... ..... ..... ....." },
    { '{',  "...#. ..#.. ..#.. .#... ..#.. ..#.. ...#." },
    { '|',  "..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#.." },
    { '}',  ".#... ..#.. ..#.. ...#. ..#.. ..#.. .#..." },
    { '~',  "..... ..... .#... #.#.# ...#. ..... ....." },
};

#define FONT_FIRST   32
#define FONT_COUNT   95          /* ASCII 32..126 */
#define WHITE_CELL   95
#define CELLS_PER_ROW (FONT_TEX_W / FONT_CELL)
#define SHAPE_ROW_Y   64           /* shapes live below the glyph cells */

_Static_assert(SHAPE_ROW_Y + SHAPE_SIZE <= FONT_TEX_H, "shapes must fit in the atlas");
_Static_assert(2 * SHAPE_SIZE <= FONT_TEX_W, "two shapes side by side");

static int glyph_index(char c)
{
    unsigned char u = (unsigned char)c;
    if (u >= 'a' && u <= 'z') u = (unsigned char)(u - 'a' + 'A');
    if (u < FONT_FIRST || u >= FONT_FIRST + FONT_COUNT) u = '?';
    return (int)u - FONT_FIRST;
}

static void cell_origin(int cell, int *x, int *y)
{
    *x = (cell % CELLS_PER_ROW) * FONT_CELL;
    *y = (cell / CELLS_PER_ROW) * FONT_CELL;
}

void font_build_atlas(uint8_t *out)
{
    memset(out, 0, (size_t)FONT_TEX_W * FONT_TEX_H * 2);
    for (size_t i = 0; i < (size_t)FONT_TEX_W * FONT_TEX_H; ++i) out[i * 2] = 255;   /* luminance */

    for (size_t g = 0; g < sizeof k_glyphs / sizeof k_glyphs[0]; ++g) {
        int ox, oy;
        cell_origin(glyph_index(k_glyphs[g].c), &ox, &oy);
        const char *p = k_glyphs[g].rows;
        for (int row = 0; row < FONT_GLYPH_H; ++row) {
            for (int col = 0; col < FONT_GLYPH_W; ++col) {
                while (*p == ' ') ++p;
                if (*p == '#') {
                    const int x = ox + 1 + col, y = oy + 1 + row;
                    out[(y * FONT_TEX_W + x) * 2 + 1] = 255;                     /* alpha */
                }
                if (*p) ++p;
            }
        }
    }

    int wx, wy;
    cell_origin(WHITE_CELL, &wx, &wy);
    for (int y = wy; y < wy + FONT_CELL; ++y)
        for (int x = wx; x < wx + FONT_CELL; ++x) out[(y * FONT_TEX_W + x) * 2 + 1] = 255;

    /* Control shapes: anti-aliased disc and ring (1 px soft edge, 2 px margin). */
    const float c = SHAPE_SIZE * 0.5f, r_out = c - 2.0f, ring_w = SHAPE_SIZE * 0.045f;   /* thinner button borders (user) */
    for (int y = 0; y < SHAPE_SIZE; ++y) {
        for (int x = 0; x < SHAPE_SIZE; ++x) {
            const float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            const float dist = sqrtf(dx * dx + dy * dy);
            float disc = r_out + 0.5f - dist;           /* coverage of the outer edge */
            if (disc < 0.0f) disc = 0.0f;
            if (disc > 1.0f) disc = 1.0f;
            float inner = dist - (r_out - ring_w) + 0.5f;  /* coverage outside the hole */
            if (inner < 0.0f) inner = 0.0f;
            if (inner > 1.0f) inner = 1.0f;
            const int row = SHAPE_ROW_Y + y;
            out[(row * FONT_TEX_W + x) * 2 + 1] = (uint8_t)(disc * 255.0f + 0.5f);
            out[(row * FONT_TEX_W + SHAPE_SIZE + x) * 2 + 1] = (uint8_t)(disc * inner * 255.0f + 0.5f);
        }
    }
}

const char *font_glyph_rows(char c)
{
    for (size_t g = 0; g < sizeof k_glyphs / sizeof k_glyphs[0]; ++g)
        if (k_glyphs[g].c == c) return k_glyphs[g].rows;
    return NULL;
}

void font_shape_rect(int shape, float *x0, float *y0, float *x1, float *y1)
{
    *x0 = (float)(shape == SHAPE_RING ? SHAPE_SIZE : 0);
    *y0 = (float)SHAPE_ROW_Y;
    *x1 = *x0 + SHAPE_SIZE;
    *y1 = *y0 + SHAPE_SIZE;
}

void font_glyph_rect(char c, int *x0, int *y0, int *x1, int *y1)
{
    int ox, oy;
    cell_origin(glyph_index(c), &ox, &oy);
    *x0 = ox + 1;
    *y0 = oy + 1;
    *x1 = ox + 1 + FONT_GLYPH_W;
    *y1 = oy + 1 + FONT_GLYPH_H;
}

void font_white_texel(float *u, float *v)
{
    int wx, wy;
    cell_origin(WHITE_CELL, &wx, &wy);
    *u = (float)wx + FONT_CELL * 0.5f;
    *v = (float)wy + FONT_CELL * 0.5f;
}
