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

/* v4: the island as a map (user after M31): style-bible colours, soft hillshade, water by depth,
 * forest shading from the trees. Roads, buildings and the compound are drawn by the game as crisp
 * vector shapes on top. 2 x 2 samples per pixel. */
static double hm_at(const Map *m, double x, double z)
{
    double fx = x / HM_STEP_M, fz = z / HM_STEP_M;
    if (fx < 0) fx = 0;
    if (fz < 0) fz = 0;
    if (fx > HM_N - 1.001) fx = HM_N - 1.001;
    if (fz > HM_N - 1.001) fz = HM_N - 1.001;
    const int ix = (int)fx, iz = (int)fz;
    const double tx = fx - ix, tz = fz - iz;
    const double a = m->h[iz * HM_N + ix], b = m->h[iz * HM_N + ix + 1];
    const double c = m->h[(iz + 1) * HM_N + ix], d = m->h[(iz + 1) * HM_N + ix + 1];
    return (a * (1 - tx) + b * tx) * (1 - tz) + (c * (1 - tx) + d * tx) * tz;
}

/* v5: button icons, own designs as signed-distance shapes in a 0..1 box (y down). */
typedef struct IcPrim { int type; double a, b, c, d, e, f; int cut; } IcPrim;
enum { IC_SEG = 0, IC_DISC, IC_RING, IC_ARC, IC_BOX, IC_TRI };

static double ic_seg(double px, double py, double ax, double ay, double bx, double by)
{
    const double vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    double t = (wx * vx + wy * vy) / (vx * vx + vy * vy + 1e-12);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return sqrt((wx - vx * t) * (wx - vx * t) + (wy - vy * t) * (wy - vy * t));
}

static double ic_tri(double px, double py, const double *t)
{
    const double d0 = ic_seg(px, py, t[0], t[1], t[2], t[3]), d1 = ic_seg(px, py, t[2], t[3], t[4], t[5]);
    const double d2 = ic_seg(px, py, t[4], t[5], t[0], t[1]);
    double d = d0 < d1 ? d0 : d1;
    d = d < d2 ? d : d2;
    const double c0 = (t[2] - t[0]) * (py - t[1]) - (t[3] - t[1]) * (px - t[0]);
    const double c1 = (t[4] - t[2]) * (py - t[3]) - (t[5] - t[3]) * (px - t[2]);
    const double c2 = (t[0] - t[4]) * (py - t[5]) - (t[1] - t[5]) * (px - t[4]);
    const int in = (c0 >= 0 && c1 >= 0 && c2 >= 0) || (c0 <= 0 && c1 <= 0 && c2 <= 0);
    return in ? -d : d;
}

static double ic_prim(const IcPrim *p, double x, double y)
{
    switch (p->type) {
    case IC_SEG:  return ic_seg(x, y, p->a, p->b, p->c, p->d) - p->e;
    case IC_DISC: return sqrt((x - p->a) * (x - p->a) + (y - p->b) * (y - p->b)) - p->c;
    case IC_RING: return fabs(sqrt((x - p->a) * (x - p->a) + (y - p->b) * (y - p->b)) - p->c) - p->d * 0.5;
    case IC_ARC: {                              /* centre a,b radius c width d, angles e..f degrees (y down: 270 = up) */
        double ang = atan2(y - p->b, x - p->a) * 57.29578;
        if (ang < 0) ang += 360.0;
        if (ang >= p->e && ang <= p->f)
            return fabs(sqrt((x - p->a) * (x - p->a) + (y - p->b) * (y - p->b)) - p->c) - p->d * 0.5;
        const double x0 = p->a + p->c * cos(p->e / 57.29578), y0 = p->b + p->c * sin(p->e / 57.29578);
        const double x1 = p->a + p->c * cos(p->f / 57.29578), y1 = p->b + p->c * sin(p->f / 57.29578);
        const double d0 = sqrt((x - x0) * (x - x0) + (y - y0) * (y - y0)), d1 = sqrt((x - x1) * (x - x1) + (y - y1) * (y - y1));
        return (d0 < d1 ? d0 : d1) - p->d * 0.5;
    }
    case IC_BOX: {                              /* centre a,b half c,d corner e */
        const double qx = fabs(x - p->a) - (p->c - p->e), qy = fabs(y - p->b) - (p->d - p->e);
        const double ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
        return sqrt(ox * ox + oy * oy) + (qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0)) - p->e;
    }
    default: {
        const double t[6] = { p->a, p->b, p->c, p->d, p->e, p->f };
        return ic_tri(x, y, t);
    }
    }
}

#define SEG(x0, y0, x1, y1, r)   { IC_SEG, x0, y0, x1, y1, r, 0, 0 }
#define DISC(x, y, r)            { IC_DISC, x, y, r, 0, 0, 0, 0 }
#define RING(x, y, r, w)         { IC_RING, x, y, r, w, 0, 0, 0 }
#define ARC(x, y, r, w, a0, a1)  { IC_ARC, x, y, r, w, a0, a1, 0 }
#define BOX(x, y, hw, hh, rr)    { IC_BOX, x, y, hw, hh, rr, 0, 0 }
#define TRI(a, b, c, d, e, f)    { IC_TRI, a, b, c, d, e, f, 0 }
#define CUT_DISC(x, y, r)        { IC_DISC, x, y, r, 0, 0, 0, 1 }
#define CUT_SEG(x0, y0, x1, y1, r) { IC_SEG, x0, y0, x1, y1, r, 0, 1 }

typedef struct IcShape { int n; IcPrim p[12]; } IcShape;
static const IcShape k_btn_icons[UBI_COUNT] = {
    [UBI_FIRE]   = { 4, { SEG(0.5, 0.27, 0.5, 0.44, 0.13), BOX(0.5, 0.66, 0.13, 0.19, 0.02), BOX(0.5, 0.48, 0.15, 0.025, 0.01),
                          BOX(0.5, 0.86, 0.15, 0.025, 0.01) } },                                    /* a round, tip up */
    [UBI_SCOPE]  = { 6, { RING(0.5, 0.5, 0.30, 0.07), SEG(0.5, 0.10, 0.5, 0.36, 0.03), SEG(0.5, 0.64, 0.5, 0.90, 0.03),
                          SEG(0.10, 0.5, 0.36, 0.5, 0.03), SEG(0.64, 0.5, 0.90, 0.5, 0.03), DISC(0.5, 0.5, 0.045) } },
    [UBI_RELOAD] = { 2, { ARC(0.5, 0.52, 0.29, 0.10, 40.0, 320.0), TRI(0.60, 0.16, 0.88, 0.31, 0.60, 0.46) } },   /* circling arrow */
    [UBI_JUMP]   = { 3, { SEG(0.5, 0.80, 0.5, 0.36, 0.065), TRI(0.24, 0.44, 0.76, 0.44, 0.5, 0.12), SEG(0.24, 0.90, 0.76, 0.90, 0.04) } },
    [UBI_VAULT]  = { 3, { BOX(0.5, 0.78, 0.22, 0.10, 0.02), ARC(0.5, 0.66, 0.30, 0.07, 190.0, 330.0),
                          TRI(0.66, 0.50, 0.90, 0.44, 0.82, 0.70) } },                              /* over the sill */
    [UBI_CROUCH] = { 5, { DISC(0.56, 0.19, 0.115), SEG(0.54, 0.36, 0.38, 0.58, 0.10), SEG(0.38, 0.58, 0.68, 0.62, 0.09),
                          SEG(0.68, 0.62, 0.62, 0.86, 0.085), SEG(0.30, 0.92, 0.80, 0.92, 0.035) } },     /* bold, knees bent, on the ground */
    [UBI_MED]    = { 2, { BOX(0.5, 0.5, 0.30, 0.10, 0.02), BOX(0.5, 0.5, 0.10, 0.30, 0.02) } },     /* the medical cross */
    /* backpack (user, second redo): tall rounded pack, grab loop on top, top flap seam, a front pocket with its
     * flap, and the side pockets, so it reads as a backpack, not a padlock */
    [UBI_BAG]    = { 9, { ARC(0.5, 0.17, 0.085, 0.045, 180.0, 360.0),
                          BOX(0.5, 0.55, 0.235, 0.35, 0.17),
                          BOX(0.235, 0.70, 0.035, 0.13, 0.03), BOX(0.765, 0.70, 0.035, 0.13, 0.03),
                          CUT_SEG(0.30, 0.38, 0.70, 0.38, 0.025),
                          CUT_SEG(0.36, 0.56, 0.64, 0.56, 0.022), CUT_SEG(0.36, 0.56, 0.36, 0.80, 0.022),
                          CUT_SEG(0.64, 0.56, 0.64, 0.80, 0.022), CUT_SEG(0.36, 0.64, 0.64, 0.64, 0.02) } },
    [UBI_PAUSE]  = { 2, { BOX(0.37, 0.5, 0.075, 0.25, 0.02), BOX(0.63, 0.5, 0.075, 0.25, 0.02) } },
    [UBI_DOOR_OPEN]  = { 5, { SEG(0.26, 0.10, 0.74, 0.10, 0.03), SEG(0.74, 0.10, 0.74, 0.90, 0.03), SEG(0.26, 0.10, 0.26, 0.90, 0.03),
                              TRI(0.29, 0.13, 0.56, 0.25, 0.56, 0.80), TRI(0.29, 0.13, 0.56, 0.80, 0.29, 0.90) } },
    [UBI_DOOR_CLOSE] = { 2, { BOX(0.5, 0.51, 0.23, 0.38, 0.02), CUT_DISC(0.63, 0.53, 0.04) } },
    [UBI_CHUTE]  = { 6, { ARC(0.5, 0.64, 0.36, 0.09, 195.0, 345.0), SEG(0.16, 0.54, 0.47, 0.80, 0.022), SEG(0.84, 0.54, 0.53, 0.80, 0.022),
                          SEG(0.38, 0.30, 0.49, 0.78, 0.02), SEG(0.62, 0.30, 0.51, 0.78, 0.02), DISC(0.5, 0.85, 0.07) } },
    [UBI_EXIT]   = { 3, { SEG(0.5, 0.20, 0.5, 0.64, 0.065), TRI(0.24, 0.56, 0.76, 0.56, 0.5, 0.88), SEG(0.22, 0.12, 0.78, 0.12, 0.04) } },
    [UBI_CLOSE]  = { 2, { SEG(0.26, 0.26, 0.74, 0.74, 0.075), SEG(0.74, 0.26, 0.26, 0.74, 0.075) } },
};

static void button_icons(uint8_t *tex)
{
    const int S = (int)UI_BTNICON_S;
    const double out_px = 2.2;                   /* dark outline width */
    for (int i = 0; i < UBI_COUNT; ++i) {
        const IcShape *sh = &k_btn_icons[i];
        const int ox = (int)(UI_BTNICON_X + (unsigned)(i % (int)UI_BTNICON_PER_ROW) * UI_BTNICON_PITCH);
        const int oy = (int)(UI_BTNICON_Y + (unsigned)(i / (int)UI_BTNICON_PER_ROW) * UI_BTNICON_PITCH);
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) {
                double fill = 0, edge = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) {
                        const double u = (x + (sx + 0.5) / 4.0) / S, v = (y + (sy + 0.5) / 4.0) / S;
                        double d = 1e9, cut = 1e9;
                        for (int k = 0; k < sh->n; ++k) {
                            const double e = ic_prim(&sh->p[k], u, v);
                            if (sh->p[k].cut) cut = cut < e ? cut : e;
                            else d = d < e ? d : e;
                        }
                        if (-cut > d) d = -cut;          /* cut-outs */
                        const double dpx = d * S;
                        fill += dpx < 0.0 ? 1.0 : 0.0;
                        edge += dpx < out_px ? 1.0 : 0.0;
                    }
                fill /= 16.0; edge /= 16.0;
                uint8_t *t = tex + ((size_t)(oy + y) * UI_TEX_W + (size_t)(ox + x)) * 4;
                const double a = edge, w = a > 0 ? fill / a : 0;   /* white inside the dark rim */
                const double c = 0x16 + (255 - 0x16) * w;
                t[0] = t[1] = t[2] = (uint8_t)(c + 0.5);
                t[3] = (uint8_t)(a * 255.0 + 0.5);
            }
    }
}

static void map_picture(const Map *m, uint8_t *tex)
{
    const int S = (int)UI_MAP_S;
    const double mpp = 1000.0 / S;                   /* metres per pixel */
    static float forest[UI_MAP_S * UI_MAP_S];
    memset(forest, 0, sizeof forest);
    for (int i = 0; m && i < m->ntrees; ++i) {        /* tree cover, blurred over 3 x 3 pixels */
        const int px = (int)(m->trees[i].x / mpp), pz = (int)(m->trees[i].z / mpp);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = px + dx, z = pz + dz;
                if (x < 0 || z < 0 || x >= S || z >= S) continue;
                forest[z * S + x] += (dx || dz) ? 0.16f : 0.45f;
            }
    }
    for (int pz = 0; pz < S; ++pz)
        for (int px = 0; px < S; ++px) {
            double c[3] = { 0, 0, 0 };
            for (int sz = 0; sz < 2; ++sz)
                for (int sx = 0; sx < 2; ++sx) {
                    const double x = (px + 0.25 + 0.5 * sx) * mpp, z = (pz + 0.25 + 0.5 * sz) * mpp;
                    double k[3];
                    if (!m) { k[0] = 0x6A; k[1] = 0x70; k[2] = 0x5A; }
                    else {
                        const double ht = hm_at(m, x, z);
                        if (ht < MAP_SEA_LEVEL_M) {
                            double t = (MAP_SEA_LEVEL_M - ht) / 5.0;
                            t = t > 1.0 ? 1.0 : t;
                            k[0] = 0x6A + (0x3A - 0x6A) * t; k[1] = 0x98 + (0x63 - 0x98) * t; k[2] = 0xA8 + (0x7C - 0xA8) * t;
                        } else if (ht < MAP_SEA_LEVEL_M + 1.0) {
                            k[0] = 0xC9; k[1] = 0xBE; k[2] = 0x98;
                        } else {
                            double t = (ht - 11.0) / 25.0;
                            t = t < 0 ? 0 : (t > 1 ? 1 : t);
                            k[0] = 0x86 + (0xAE - 0x86) * t; k[1] = 0x92 + (0xA4 - 0x92) * t; k[2] = 0x58 + (0x70 - 0x58) * t;
                            if (ht > 36.0) {
                                double r = (ht - 36.0) / 8.0;
                                r = r > 1 ? 1 : r;
                                k[0] += (0x93 - k[0]) * r; k[1] += (0x90 - k[1]) * r; k[2] += (0x88 - k[2]) * r;
                            }
                            /* hillshade, light from the north-west */
                            const double gx = hm_at(m, x + 2.0, z) - hm_at(m, x - 2.0, z);
                            const double gz = hm_at(m, x, z + 2.0) - hm_at(m, x, z - 2.0);
                            double sh = 1.0 + (gx + gz) * 0.18;
                            sh = sh < 0.78 ? 0.78 : (sh > 1.16 ? 1.16 : sh);
                            for (int q = 0; q < 3; ++q) k[q] *= sh;
                            double f = forest[pz * S + px];
                            f = f > 1.0 ? 1.0 : f;
                            k[0] += (0x46 - k[0]) * 0.85 * f; k[1] += (0x60 - k[1]) * 0.85 * f; k[2] += (0x36 - k[2]) * 0.85 * f;
                        }
                    }
                    for (int q = 0; q < 3; ++q) c[q] += k[q] * 0.25;
                }
            uint8_t *t = tex + ((size_t)(UI_MAP_Y + pz) * UI_TEX_W + UI_MAP_X + px) * 4;
            for (int q = 0; q < 3; ++q) t[q] = (uint8_t)(c[q] > 255 ? 255 : (c[q] < 0 ? 0 : c[q] + 0.5));
            t[3] = 255;
        }
}

int ui_write(const char *path, const Map *mp)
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
    /* v4: RGBA texture: the UI part as (L, L, L, A), the map picture beside it. */
    static uint8_t tex[UI_TEX_W * UI_TEX_H * 4];
    memset(tex, 0, sizeof tex);
    for (size_t y = 0; y < UI_ATLAS_H; ++y)
        for (size_t x = 0; x < UI_ATLAS_W; ++x) {
            const uint8_t *s2 = atlas + (y * UI_ATLAS_W + x) * 2;
            uint8_t *t = tex + (y * UI_TEX_W + x) * 4;
            t[0] = t[1] = t[2] = s2[0];
            t[3] = s2[1];
        }
    map_picture(mp, tex);
    button_icons(tex);
    /* v6: place names (hand-made map), underscores shown as spaces. */
    static uint8_t names[UI_MAX_NAMES * UI_NAME_SIZE];
    memset(names, 0, sizeof names);
    uint32_t nnames = 0;
    for (int i = 0; mp && i < mp->nsites && nnames < UI_MAX_NAMES; ++i) {
        if (!mp->sites[i].name[0]) continue;
        uint8_t *e = names + nnames * UI_NAME_SIZE;
        le_wr16(e + 0, (uint16_t)(mp->sites[i].x * 16.0 + 0.5));
        le_wr16(e + 2, (uint16_t)(mp->sites[i].z * 16.0 + 0.5));
        for (int k = 0; k < UI_NAME_LEN - 1 && mp->sites[i].name[k]; ++k)
            e[4 + k] = (uint8_t)(mp->sites[i].name[k] == '_' ? ' ' : mp->sites[i].name[k]);
        ++nnames;
    }
    const OutSection sec[4] = {
        { UISEC_ATLAS, 1, UI_TEX_W * 4u, sizeof tex, tex },
        { UISEC_GLYPHS, UI_GLYPH_COUNT, UI_GLYPH_SIZE, sizeof glyphs, glyphs },
        { UISEC_ICONS, UI_ICON_COUNT, UI_ICON_SIZE, sizeof icons, icons },
        { UISEC_NAMES, nnames, UI_NAME_SIZE, nnames * UI_NAME_SIZE, names },
    };
    uint32_t crc = 0, size = 0;
    const int r = mapfile_write(UIFILE_MAGIC, UIFILE_VERSION, 0, sec, 4, path, &crc, &size);
    if (r) { fprintf(stderr, "ui write failed (%d): %s\n", r, path); return 1; }
    printf("UI %s size=%u crc32=%08X glyphs=%d missing=%d texture=%ux%u RGBA, map picture %s\n", path, size, crc,
           UI_GLYPH_COUNT, missing, UI_TEX_W, UI_TEX_H, mp ? "baked" : "blank (no seed)");
    return 0;
}
