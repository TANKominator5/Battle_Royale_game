/* Survive Royale baker - ui.bin (M18): UI atlas + the HUD font.
 *
 * The HUD font is our own design: each glyph is a 5 x 9 cell grid (capitals,
 * digits and punctuation reuse the game's 5x7 dev table in rows 0..6;
 * lowercase is drawn here with ascenders in rows 0..1 and descenders in rows
 * 7..8). Lit cells become a stroke: discs at the cell centres joined by
 * capsules to orthogonal neighbours (diagonals only where no orthogonal path
 * exists), rasterised with 4x4 supersampling, plus a dark outline from a
 * dilation of the fill. Advances are proportional to the inked columns.
 * The 5x7 dev font, white cell and control shapes are baked into the
 * top-left 128 x 128 (no texture is generated at runtime any more). */
#include <math.h>
#include <string.h>

#include "baker.h"
#include "uifile.h"
#include "ui/font.h"
#include "weapon_shapes.h"

#define PITCH    2.0            /* atlas px per grid cell */
#define STROKE_R 1.05           /* stroke radius, px */
#define OUTLINE  1.4            /* outline width, px */
#define PAD      3              /* bitmap margin around the inked cells, px (stroke + outline = 2.45) */
#define GH       9              /* grid rows */
#define GW       5

/* Lowercase, 9 rows of 5 ('#' set): x-height rows 2..6, ascenders 0..1, descenders 7..8. */
static const char *const k_lower[26] = {
    "..... ..... .###. ....# .#### #...# .#### ..... .....",   /* a */
    "#.... #.... ####. #...# #...# #...# ####. ..... .....",   /* b */
    "..... ..... .###. #.... #.... #.... .###. ..... .....",   /* c */
    "....# ....# .#### #...# #...# #...# .#### ..... .....",   /* d */
    "..... ..... .###. #...# ##### #.... .###. ..... .....",   /* e */
    "..##. .#... ####. .#... .#... .#... .#... ..... .....",   /* f */
    "..... ..... .#### #...# #...# #...# .#### ....# .###.",   /* g */
    "#.... #.... ####. #...# #...# #...# #...# ..... .....",   /* h */
    "..#.. ..... .##.. ..#.. ..#.. ..#.. .###. ..... .....",   /* i */
    "...#. ..... ..##. ...#. ...#. ...#. ...#. #..#. .##..",   /* j */
    "#.... #.... #..#. #.#.. ##... #.#.. #..#. ..... .....",   /* k */
    ".##.. ..#.. ..#.. ..#.. ..#.. ..#.. .###. ..... .....",   /* l */
    "..... ..... ##.#. #.#.# #.#.# #.#.# #.#.# ..... .....",   /* m */
    "..... ..... ####. #...# #...# #...# #...# ..... .....",   /* n */
    "..... ..... .###. #...# #...# #...# .###. ..... .....",   /* o */
    "..... ..... ####. #...# #...# #...# ####. #.... #....",   /* p */
    "..... ..... .#### #...# #...# #...# .#### ....# ....#",   /* q */
    "..... ..... #.##. ##..# #.... #.... #.... ..... .....",   /* r */
    "..... ..... .#### #.... .###. ....# ####. ..... .....",   /* s */
    ".#... .#... ####. .#... .#... .#..# ..##. ..... .....",   /* t */
    "..... ..... #...# #...# #...# #..## .##.# ..... .....",   /* u */
    "..... ..... #...# #...# #...# .#.#. ..#.. ..... .....",   /* v */
    "..... ..... #...# #...# #.#.# #.#.# .#.#. ..... .....",   /* w */
    "..... ..... #...# .#.#. ..#.. .#.#. #...# ..... .....",   /* x */
    "..... ..... #...# #...# #...# #...# .#### ....# .###.",   /* y */
    "..... ..... ##### ...#. ..#.. .#... ##### ..... .....",   /* z */
};

/* Grid for character c: rows top to bottom. 0 = no glyph. */
static int glyph_grid(char c, uint8_t g[GH][GW])
{
    memset(g, 0, GH * GW);
    const char *p = NULL;
    int rows = 7;
    if (c >= 'a' && c <= 'z') { p = k_lower[c - 'a']; rows = 9; }
    else p = font_glyph_rows(c);
    if (!p) return 0;
    for (int r = 0; r < rows; ++r)
        for (int k = 0; k < GW; ++k) {
            while (*p == ' ') ++p;
            g[r][k] = *p == '#';
            if (*p) ++p;
        }
    return 1;
}

typedef struct Seg { double ax, ay, bx, by; } Seg;

static double seg_dist(const Seg *s, double px, double py)
{
    const double dx = s->bx - s->ax, dy = s->by - s->ay, l2 = dx * dx + dy * dy;
    double t = l2 > 0.0 ? ((px - s->ax) * dx + (py - s->ay) * dy) / l2 : 0.0;
    t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    const double ex = s->ax + dx * t - px, ey = s->ay + dy * t - py;
    return sqrt(ex * ex + ey * ey);
}

/* Rasterises one glyph into the atlas at (ox, oy); returns w (h is fixed). */
static int raster(const uint8_t g[GH][GW], int c0, int c1, uint8_t *atlas, int ox, int oy, int write)
{
    static Seg seg[GH * GW * 4];
    int ns = 0;
    for (int r = 0; r < GH; ++r)
        for (int k = 0; k < GW; ++k) {
            if (!g[r][k]) continue;
            const double x = PAD + (k - c0) * PITCH, y = PAD + r * PITCH;
            seg[ns++] = (Seg){ x, y, x, y };
            if (k + 1 < GW && g[r][k + 1]) seg[ns++] = (Seg){ x, y, x + PITCH, y };
            if (r + 1 < GH && g[r + 1][k]) seg[ns++] = (Seg){ x, y, x, y + PITCH };
            for (int d = -1; d <= 1; d += 2) {             /* diagonals without an orthogonal path */
                const int kk = k + d;
                if (r + 1 >= GH || kk < 0 || kk >= GW || !g[r + 1][kk]) continue;
                if (g[r][kk] || g[r + 1][k]) continue;
                seg[ns++] = (Seg){ x, y, x + d * PITCH, y + PITCH };
            }
        }
    const int w = (int)((c1 - c0) * PITCH) + 2 * PAD + 1, h = (int)((GH - 1) * PITCH) + 2 * PAD + 1;
    if (!write) return w;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double fill = 0.0, line = 0.0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    const double px = x + (sx + 0.5) / 4.0, py = y + (sy + 0.5) / 4.0;
                    double dmin = 1e9;
                    for (int i = 0; i < ns; ++i) { const double d = seg_dist(&seg[i], px, py); if (d < dmin) dmin = d; }
                    if (dmin <= STROKE_R) fill += 1.0 / 16.0;
                    if (dmin <= STROKE_R + OUTLINE) line += 1.0 / 16.0;
                }
            const double a = fill > line * 0.9 ? fill : line * 0.9;            /* outline 90 % opaque */
            const double l = a > 0.0 ? fill / a : 1.0;
            uint8_t *t = atlas + ((size_t)(oy + y) * UI_ATLAS_W + (size_t)(ox + x)) * 2;
            t[0] = (uint8_t)(l * 255.0 + 0.5);
            t[1] = (uint8_t)(a * 255.0 + 0.5);
        }
    return w;
}

/* Distance (px) from a point to a rectangle, 0 inside. */
static double rect_dist(double px, double py, double x0, double y0, double x1, double y1)
{
    const double dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0.0);
    const double dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0.0);
    return sqrt(dx * dx + dy * dy);
}

/* Side-view silhouette of weapon w, fitted into UI_ICON_W x UI_ICON_H at (ox, oy). */
static void icon_raster(int w, uint8_t *atlas, int ox, int oy)
{
    const WeaponShape *s = &k_weapon_shapes[w];
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (int i = 0; i < s->n; ++i) {
        if (s->b[i].x0 < x0) x0 = s->b[i].x0;
        if (s->b[i].x1 > x1) x1 = s->b[i].x1;
        if (s->b[i].y0 < y0) y0 = s->b[i].y0;
        if (s->b[i].y1 > y1) y1 = s->b[i].y1;
    }
    const double m = 2.5, sx = (UI_ICON_W - 2.0 * m) / (x1 - x0), sy = (UI_ICON_H - 2.0 * m) / (y1 - y0);
    const double sc = sx < sy ? sx : sy;
    const double cx = UI_ICON_W * 0.5 - (x0 + x1) * 0.5 * sc, cy = UI_ICON_H * 0.5 + (y0 + y1) * 0.5 * sc;
    for (int y = 0; y < UI_ICON_H; ++y)
        for (int x = 0; x < UI_ICON_W; ++x) {
            double fill = 0.0, line = 0.0;
            for (int sy2 = 0; sy2 < 4; ++sy2)
                for (int sx2 = 0; sx2 < 4; ++sx2) {
                    const double px = x + (sx2 + 0.5) / 4.0, py = y + (sy2 + 0.5) / 4.0;
                    double d = 1e9;
                    for (int i = 0; i < s->n; ++i) {            /* profile y up -> image y down */
                        const WBox *bx = &s->b[i];
                        const double dd = rect_dist(px, py, cx + bx->x0 * sc, cy - bx->y1 * sc, cx + bx->x1 * sc, cy - bx->y0 * sc);
                        if (dd < d) d = dd;
                    }
                    if (d <= 0.0) fill += 1.0 / 16.0;
                    if (d <= 1.3) line += 1.0 / 16.0;
                }
            const double a = fill > line * 0.9 ? fill : line * 0.9;
            uint8_t *t = atlas + ((size_t)(oy + y) * UI_ATLAS_W + (size_t)(ox + x)) * 2;
            t[0] = (uint8_t)((a > 0.0 ? fill / a : 1.0) * 255.0 + 0.5);
            t[1] = (uint8_t)(a * 255.0 + 0.5);
        }
}

int ui_write(const char *path)
{
    static uint8_t atlas[UI_ATLAS_W * UI_ATLAS_H * 2];
    static uint8_t dev[FONT_TEX_W * FONT_TEX_H * 2];
    memset(atlas, 0, sizeof atlas);
    for (size_t i = 0; i < (size_t)UI_ATLAS_W * UI_ATLAS_H; ++i) atlas[i * 2] = 255;
    font_build_atlas(dev);                                 /* dev font + white cell + shapes */
    for (int y = 0; y < FONT_TEX_H; ++y)
        memcpy(atlas + (size_t)y * UI_ATLAS_W * 2, dev + (size_t)y * FONT_TEX_W * 2, (size_t)FONT_TEX_W * 2);

    /* HUD glyphs: first the right half of the top (x 128..255, y 0..127), then the bottom half. */
    static uint8_t glyphs[UI_GLYPH_COUNT * UI_GLYPH_SIZE];
    memset(glyphs, 0, sizeof glyphs);
    const int gh = (int)((GH - 1) * PITCH) + 2 * PAD + 1;
    static const int reg[2][4] = { { 128, 0, (int)UI_ATLAS_W, 128 }, { 0, 128, (int)UI_ATLAS_W, 256 } };
    int ri = 0, px = reg[0][0], py = reg[0][1], missing = 0;
    for (int i = 0; i < UI_GLYPH_COUNT; ++i) {
        const char c = (char)(UI_GLYPH_FIRST + i);
        uint8_t g[GH][GW];
        uint8_t *m = glyphs + i * UI_GLYPH_SIZE;
        if (c == ' ' || !glyph_grid(c, g)) {
            m[UGL_ADV] = (uint8_t)(3 * PITCH + 1);         /* space (or unknown) */
            if (c != ' ') ++missing;
            continue;
        }
        int c0 = GW, c1 = -1;
        for (int r = 0; r < GH; ++r) for (int k = 0; k < GW; ++k) if (g[r][k]) { if (k < c0) c0 = k; if (k > c1) c1 = k; }
        const int w = raster(g, c0, c1, NULL, 0, 0, 0);
        if (px + w > reg[ri][2]) { px = reg[ri][0]; py += gh + 1; }
        if (py + gh > reg[ri][3]) {
            if (++ri >= 2) { fprintf(stderr, "ui: atlas full at '%c'\n", c); return 1; }
            px = reg[ri][0]; py = reg[ri][1];
        }
        raster(g, c0, c1, atlas, px, py, 1);
        /* The pen sits at the left edge of the ink and the top of a capital. */
        m[UGL_X] = (uint8_t)px; m[UGL_Y] = (uint8_t)py; m[UGL_W] = (uint8_t)w; m[UGL_H] = (uint8_t)gh;
        m[UGL_XOFF] = (uint8_t)(int8_t)-(int)(PAD - STROKE_R + 0.5);
        m[UGL_YOFF] = (uint8_t)(int8_t)-(int)(PAD - STROKE_R + 0.5);
        m[UGL_ADV] = (uint8_t)((c1 - c0) * PITCH + 2.0 * STROKE_R + 2.0 + 0.5);
        px += w + 1;
    }
    _Static_assert(UI_ICON_COUNT == WEAPON_SHAPE_COUNT, "one silhouette per weapon");
    if (py + gh > UI_ICON_Y) { fprintf(stderr, "ui: glyphs overlap the icon strip\n"); return 1; }
    static uint8_t icons[UI_ICON_COUNT * UI_ICON_SIZE];
    for (int i = 0; i < UI_ICON_COUNT; ++i) {
        const int ix = (i % 4) * (UI_ICON_W + 2), iy = UI_ICON_Y + (i / 4) * (UI_ICON_H + 2);
        icon_raster(i, atlas, ix, iy);
        uint8_t *e = icons + i * UI_ICON_SIZE;
        le_wr16(e + 0, (uint16_t)ix); le_wr16(e + 2, (uint16_t)iy);
        le_wr16(e + 4, (uint16_t)UI_ICON_W); le_wr16(e + 6, (uint16_t)UI_ICON_H);
    }
    /* M22 sight quarters (circle centre = bottom-right corner of each square). */
    for (int j = 0; j < UI_QUARTER_S; ++j)
        for (int i = 0; i < UI_QUARTER_S; ++i) {
            const double S = (double)UI_QUARTER_S;
            const double d = sqrt((S - (i + 0.5)) * (S - (i + 0.5)) + (S - (j + 0.5)) * (S - (j + 0.5)));
            double m = (d - (S - 2.0)) / 1.5;                /* outside: opaque */
            m = m < 0.0 ? 0.0 : (m > 1.0 ? 1.0 : m);
            const double r0 = S * 0.90, r1 = S - 2.0;        /* ring */
            double r = (d - r0 + 1.0) < (r1 - d + 1.0) ? (d - r0 + 1.0) : (r1 - d + 1.0);
            r = r < 0.0 ? 0.0 : (r > 1.0 ? 1.0 : r);
            uint8_t *t = atlas + ((size_t)(UI_MASK_Y + j) * UI_ATLAS_W + (size_t)(UI_MASK_X + i)) * 2;
            t[0] = 255; t[1] = (uint8_t)(m * 255.0 + 0.5);
            t = atlas + ((size_t)(UI_RING_Y + j) * UI_ATLAS_W + (size_t)(UI_RING_X + i)) * 2;
            t[0] = 255; t[1] = (uint8_t)(r * 255.0 + 0.5);
        }
    _Static_assert(UI_ICON_Y + 3 * (UI_ICON_H + 2) <= UI_MASK_Y, "icons overlap the sight quarters");
    const OutSection sec[3] = {
        { UISEC_ATLAS, 1, UI_ATLAS_W, sizeof atlas, atlas },
        { UISEC_GLYPHS, UI_GLYPH_COUNT, UI_GLYPH_SIZE, sizeof glyphs, glyphs },
        { UISEC_ICONS, UI_ICON_COUNT, UI_ICON_SIZE, sizeof icons, icons },
    };
    uint32_t crc = 0, size = 0;
    const int r = mapfile_write(UIFILE_MAGIC, UIFILE_VERSION, 0, sec, 3, path, &crc, &size);
    if (r) { fprintf(stderr, "ui write failed (%d): %s\n", r, path); return 1; }
    printf("UI %s size=%u crc32=%08X glyphs=%d missing=%d atlas=%ux%u\n", path, size, crc, UI_GLYPH_COUNT, missing,
           UI_ATLAS_W, UI_ATLAS_H);
    return 0;
}
