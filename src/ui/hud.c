/* Survive Royale - HUD v1 (see hud.h). */
#include "ui/hud.h"

#include <math.h>

#include "config.h"
#include "core/strbuf.h"
#include "game/items.h"
#include "ui/font.h"
#include "ui/sights.h"
#include "uifile.h"

#define COL_TEXT     0xF4F4F0FFu
#define COL_DIM      0xF4F4F0A0u
#define COL_PANEL    0x10141260u
#define COL_HP       0xF2F2EEE6u
#define COL_HP_LOW   0xE04030F0u

typedef struct Px { float kx, ky; } Px;

static void rect(Batch *b, const Px *p, float x, float y, float w, float h, uint32_t c)
{
    batch_rect(b, x * p->kx, y * p->ky, w * p->kx, h * p->ky, c);
}

static float text(Batch *b, const Px *p, float x, float y, float cap, uint32_t c, const char *t)
{
    return batch_hud_text(b, x * p->kx, y * p->ky, cap * p->ky, c, t) / p->kx;
}

static float text_w(const Batch *b, const Px *p, float cap, const char *t)
{
    return batch_hud_text_width(b, cap * p->ky, t) / p->kx;
}

static void text_centre(Batch *b, const Px *p, float cx, float y, float cap, uint32_t c, const char *t)
{
    text(b, p, cx - text_w(b, p, cap, t) * 0.5f, y, cap, c, t);
}

static void text_right(Batch *b, const Px *p, float rx, float y, float cap, uint32_t c, const char *t)
{
    text(b, p, rx - text_w(b, p, cap, t), y, cap, c, t);
}

/* Compass strip (247, 8, 360 x 24): +-60 degrees around the heading. */
static void compass(Batch *b, const Px *p, float yaw, int marker, float mb)
{
    static const char *const k_dir[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    const float x0 = 247.0f, y0 = 8.0f, w = 360.0f, cx = x0 + w * 0.5f, ppd = w / 120.0f;
    rect(b, p, x0, y0, w, 24.0f, COL_PANEL);
    while (yaw < 0.0f) yaw += 360.0f;
    while (yaw >= 360.0f) yaw -= 360.0f;
    const int first = (int)floorf((yaw - 60.0f) / 15.0f) + 1;
    for (int k = first; (float)k * 15.0f <= yaw + 60.0f; ++k) {
        const float x = cx + ((float)k * 15.0f - yaw) * ppd;
        int deg = (k * 15) % 360;
        if (deg < 0) deg += 360;
        if (deg % 45 == 0) {
            text_centre(b, p, x, y0 + 5.0f, deg % 90 == 0 ? 14.0f : 11.0f, deg == 0 ? 0xF2C14EFFu : COL_TEXT, k_dir[deg / 45]);
        } else {
            rect(b, p, x - 0.75f, y0 + 15.0f, 1.5f, 7.0f, COL_DIM);
        }
    }
    if (marker) {                                                   /* the map marker */
        float d = mb - yaw;
        while (d > 180.0f) d -= 360.0f;
        while (d < -180.0f) d += 360.0f;
        if (d > 58.0f) d = 58.0f;
        if (d < -58.0f) d = -58.0f;
        batch_shape(b, SHAPE_DISC, (cx + d * ppd) * p->kx, (y0 + 19.0f) * p->ky, 4.0f * p->kx, 0xF07A30FFu);
    }
    rect(b, p, cx - 1.0f, y0 + 24.0f, 2.0f, 6.0f, 0xF2C14EFFu);     /* heading marker */
    char num[8];
    StrBuf s;
    sb_init(&s, num, (int)sizeof num);
    const int hd = ((int)(yaw + 0.5f)) % 360;
    if (hd < 100) sb_char(&s, '0');
    if (hd < 10) sb_char(&s, '0');
    sb_u32(&s, (uint32_t)hd);
    text_centre(b, p, cx, y0 + 32.0f, 11.0f, COL_TEXT, num);
}

static void clock_text(char *out, int cap, float t)
{
    StrBuf s;
    sb_init(&s, out, cap);
    const int sec = t < 0.0f ? 0 : (int)t, m = sec / 60, ss = sec % 60;
    if (m < 10) sb_char(&s, '0');
    sb_u32(&s, (uint32_t)m);
    sb_char(&s, ':');
    if (ss < 10) sb_char(&s, '0');
    sb_u32(&s, (uint32_t)ss);
}

static void gear_icon(Batch *b, const Px *p, float x, float y, const char *letter, int level)
{
    static const uint32_t k_lv[4] = { 0x20242260u, 0xD8D8D0D0u, 0x5AA8E8E0u, 0xB070E0E8u };
    rect(b, p, x, y, 30.0f, 22.0f, level ? 0x101412A0u : 0x10141250u);
    rect(b, p, x, y + 20.0f, 30.0f, 2.0f, k_lv[level & 3]);
    char t[4] = { letter[0], level ? (char)('0' + level) : 0, 0, 0 };
    text_centre(b, p, x + 15.0f, y + 4.0f, 13.0f, level ? COL_TEXT : COL_DIM, t);
}

/* A quarter texture (UI_MASK / UI_RING) mirrored into a full circle of radius r at (cx, cy). */
static void circle4(Batch *b, const Px *p, float cx, float cy, float r, int tx, int ty, uint32_t c)
{
    const float S = (float)UI_QUARTER_S, x0 = (float)tx, y0 = (float)ty;
    for (int q = 0; q < 4; ++q) {
        const int right = q & 1, bottom = q >> 1;
        const float u0 = right ? x0 + S : x0, u1 = right ? x0 : x0 + S;
        const float v0 = bottom ? y0 + S : y0, v1 = bottom ? y0 : y0 + S;
        batch_textured(b, (right ? cx : cx - r) * p->kx, (bottom ? cy : cy - r) * p->ky, r * p->kx, r * p->ky,
                       u0, v0, u1, v1, c);
    }
}

/* Sight overlays (M22, user: iron sights on every gun, red dot, 2x, 4x). */
static void sight_view(Batch *b, const Px *p, int sight, int weapon, float kick, int baked)
{
    const float cx = 427.0f, cy = 240.0f;
    const uint32_t metal = 0x1C1E20FFu, reticle = 0x101010F0u;
    (void)metal;
    if (sight == 1) {                                     /* iron sights: each gun its own (ui/sights.c) */
        sight_iron_draw(b, p->kx, p->ky, weapon < 0 ? 4 : weapon, kick);
    } else if (sight == 2 && baked) {                     /* red dot: the baked sight is drawn already; the dot glows */
        batch_shape(b, SHAPE_DISC, cx * p->kx, cy * p->ky, 6.5f * p->kx, 0xFF302830u);   /* glow */
        batch_shape(b, SHAPE_DISC, cx * p->kx, cy * p->ky, 3.6f * p->kx, 0xFF3A2C80u);
        batch_shape(b, SHAPE_DISC, cx * p->kx, cy * p->ky, 2.0f * p->kx, 0xFF6050FFu);   /* core */
    } else if (sight == 2) {                              /* red dot fallback (no sights.bin): housing ring, mount, the dot */
        circle4(b, p, cx, cy, 118.0f, UI_RING_X, UI_RING_Y, 0x2A2C2EF0u);
        rect(b, p, cx - 70.0f, cy + 112.0f, 140.0f, 22.0f, 0x2A2C2EFFu);
        rect(b, p, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f, 0xFF303050u);
        rect(b, p, cx - 2.5f, cy - 2.5f, 5.0f, 5.0f, 0xFF3030FFu);
    } else if (sight >= 3) {                              /* 2x / 4x: black outside the lens */
        const float r = 222.0f;
        circle4(b, p, cx, cy, r, UI_MASK_X, UI_MASK_Y, 0x000000FFu);
        rect(b, p, 0.0f, 0.0f, cx - r, 480.0f, 0x000000FFu);
        rect(b, p, cx + r, 0.0f, 854.0f - (cx + r), 480.0f, 0x000000FFu);
        rect(b, p, cx - r, 0.0f, 2.0f * r, cy - r, 0x000000FFu);
        rect(b, p, cx - r, cy + r, 2.0f * r, 480.0f - (cy + r), 0x000000FFu);
        if (sight == 3) {                                 /* 2x: fine cross with a gap, thicker lower post */
            rect(b, p, cx - r + 16.0f, cy - 0.75f, r - 26.0f, 1.5f, reticle);
            rect(b, p, cx + 10.0f, cy - 0.75f, r - 26.0f, 1.5f, reticle);
            rect(b, p, cx - 0.75f, cy - r + 16.0f, 1.5f, r - 26.0f, reticle);
            rect(b, p, cx - 2.0f, cy + 10.0f, 4.0f, r - 26.0f, reticle);
            rect(b, p, cx - 1.5f, cy - 1.5f, 3.0f, 3.0f, 0xE03028FFu);
        } else {                                          /* 4x: chevron and bullet-drop marks */
            for (int k = 0; k < 7; ++k) {
                const float d = (float)k * 1.6f;
                rect(b, p, cx - 1.0f - d - 1.6f, cy + 1.0f + d, 1.6f + 1.6f, 1.8f, 0xD03020FFu);
                rect(b, p, cx - 1.0f + d, cy + 1.0f + d, 1.6f + 1.6f, 1.8f, 0xD03020FFu);
            }
            rect(b, p, cx - r + 16.0f, cy - 0.75f, r - 40.0f, 1.5f, reticle);
            rect(b, p, cx + 24.0f, cy - 0.75f, r - 40.0f, 1.5f, reticle);
            rect(b, p, cx - 0.75f, cy + 30.0f, 1.5f, r - 46.0f, reticle);
            for (int k = 1; k <= 4; ++k)                  /* range marks */
                rect(b, p, cx - (14.0f - 2.5f * (float)k), cy + 26.0f + 24.0f * (float)k, 2.0f * (14.0f - 2.5f * (float)k), 1.5f, reticle);
        }
    }
}

/* Quad in reference units (corners TL, TR, BL, BR), one colour. */
static void quad(Batch *b, const Px *p, const float x[4], const float y[4], uint32_t c)
{
    const float xs[4] = { x[0] * p->kx, x[1] * p->kx, x[2] * p->kx, x[3] * p->kx };
    const float ys[4] = { y[0] * p->ky, y[1] * p->ky, y[2] * p->ky, y[3] * p->ky };
    const uint32_t cs[4] = { c, c, c, c };
    batch_quad4(b, xs, ys, cs);
}

/* A bar of half-width hw from (x0, y0) to (x1, y1), reference units. */
static void bar(Batch *b, const Px *p, float x0, float y0, float x1, float y1, float hw, uint32_t c)
{
    const float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l <= 0.0f) return;
    const float nx = -dy / l * hw, ny = dx / l * hw;
    const float x[4] = { x0 + nx, x1 + nx, x0 - nx, x1 - nx };
    const float y[4] = { y0 + ny, y1 + ny, y0 - ny, y1 - ny };
    quad(b, p, x, y, c);
}

static void disc(Batch *b, const Px *p, float cx, float cy, float r, uint32_t c)
{
    batch_shape(b, SHAPE_DISC, cx * p->kx, cy * p->ky, r * p->kx, c);
}

/* ---- Med picker (user after M31) ----------------------------------------------- */

_Static_assert(HUD_MEDS == MED_KINDS, "med picker: one slot kind per med");

/* Top of slot k of the column (0 = the lowest, just above MED). */
static float medcol_slot_y(int k)
{
    return MEDCOL_BOTTOM - MEDCOL_SLOT - (float)k * (MEDCOL_SLOT + MEDCOL_GAP);
}

int hud_medcol_rect(const int count[HUD_MEDS], float r[4])
{
    int n = 0;
    for (int i = 0; i < HUD_MEDS; ++i) n += count[i] > 0;
    if (!n) { r[0] = r[1] = r[2] = r[3] = 0.0f; return 0; }
    const float top = medcol_slot_y(n - 1) - MEDCOL_HEAD_H;
    r[0] = MEDCOL_X;
    r[1] = top;
    r[2] = MEDCOL_SLOT;
    r[3] = MEDCOL_BOTTOM - top;
    return n;
}

int hud_medcol_hit(const int count[HUD_MEDS], float x, float y)
{
    float r[4];
    if (!hud_medcol_rect(count, r) || x < r[0] || x > r[0] + r[2] || y < r[1] || y > r[1] + r[3]) return -1;
    if (y < r[1] + MEDCOL_HEAD_H) return HUD_MEDCOL_CLOSE;
    int k = 0;
    for (int i = 0; i < HUD_MEDS; ++i) {
        if (count[i] <= 0) continue;
        const float sy = medcol_slot_y(k++);               /* half the gap on each side counts too */
        if (y >= sy - MEDCOL_GAP * 0.5f && y <= sy + MEDCOL_SLOT + MEDCOL_GAP * 0.5f) return i;
    }
    return -1;
}

/* Vector med icons centred at (cx, cy), about 40 x 36 units; dim = greyed. */
static void med_icon(Batch *b, const Px *p, int item, float cx, float cy, int dim)
{
    const uint32_t a = dim ? 0x58u : 0xFFu;
    if (item == ITEM_BANDAGE) {                          /* a roll with its loose end */
        bar(b, p, cx - 4.0f, cy + 9.0f, cx + 17.0f, cy + 13.0f, 3.5f, 0xE2D8BC00u | a);
        disc(b, p, cx - 4.0f, cy - 2.0f, 13.0f, 0xEDE4CC00u | a);
        disc(b, p, cx - 4.0f, cy - 2.0f, 6.0f, 0xBFAF8E00u | a);
        disc(b, p, cx - 4.0f, cy - 2.0f, 2.5f, 0x6E604A00u | a);
    } else if (item == ITEM_FIRSTAID) {                  /* white case, handle, red cross */
        rect(b, p, cx - 7.0f, cy - 16.0f, 14.0f, 3.0f, 0xC8C8C000u | a);
        rect(b, p, cx - 7.0f, cy - 16.0f, 3.0f, 7.0f, 0xC8C8C000u | a);
        rect(b, p, cx + 4.0f, cy - 16.0f, 3.0f, 7.0f, 0xC8C8C000u | a);
        rect(b, p, cx - 17.0f, cy - 10.0f, 34.0f, 24.0f, 0xF2F2EE00u | a);
        rect(b, p, cx - 2.5f, cy - 6.0f, 5.0f, 16.0f, 0xD8302800u | a);
        rect(b, p, cx - 8.0f, cy - 0.5f, 16.0f, 5.0f, 0xD8302800u | a);
    } else if (item == ITEM_ELECTROLYTE) {               /* a blue can with a white band and a drop */
        rect(b, p, cx - 9.0f, cy - 16.0f, 18.0f, 32.0f, 0x2E6CC800u | a);
        rect(b, p, cx - 9.0f, cy - 17.5f, 18.0f, 3.0f, 0xC8CCD000u | a);
        rect(b, p, cx - 9.0f, cy + 14.5f, 18.0f, 2.5f, 0xA8ACB000u | a);
        rect(b, p, cx - 9.0f, cy - 4.0f, 18.0f, 9.0f, 0xF2F4F600u | a);
        disc(b, p, cx, cy + 0.5f, 3.2f, 0x3AA0E800u | a);
        rect(b, p, cx - 6.0f, cy - 13.0f, 2.5f, 7.0f, 0x7AB0F000u | a);
    } else {                                             /* syringe, needle up-right */
        const float ux = 0.7071f, uy = -0.7071f, nx = 0.7071f, ny = 0.7071f;
#define AX(t) (cx + (t) * ux)
#define AY(t) (cy + (t) * uy)
        bar(b, p, AX(-19.0f) - nx * 6.0f, AY(-19.0f) - ny * 6.0f, AX(-19.0f) + nx * 6.0f, AY(-19.0f) + ny * 6.0f, 1.6f, 0xB8B8B000u | a);
        bar(b, p, AX(-19.0f), AY(-19.0f), AX(-10.0f), AY(-10.0f), 1.5f, 0xB8B8B000u | a);              /* plunger */
        bar(b, p, AX(-10.0f), AY(-10.0f), AX(10.0f), AY(10.0f), 5.0f, 0xD8E2E200u | a);                /* barrel */
        bar(b, p, AX(-3.0f), AY(-3.0f), AX(9.0f), AY(9.0f), 3.4f, 0xD2DC3C00u | a);                    /* the dose */
        bar(b, p, AX(-10.0f) - nx * 8.0f, AY(-10.0f) - ny * 8.0f, AX(-10.0f) + nx * 8.0f, AY(-10.0f) + ny * 8.0f, 1.5f,
            0xB8B8B000u | a);                                                                           /* finger grip */
        bar(b, p, AX(10.0f), AY(10.0f), AX(13.5f), AY(13.5f), 2.4f, 0x9A9A9400u | a);                  /* hub */
        bar(b, p, AX(13.5f), AY(13.5f), AX(22.0f), AY(22.0f), 0.7f, 0xE8E8E800u | a);                  /* needle */
#undef AX
#undef AY
    }
}

/* The column above MED: a collapse arrow, then one slot per med in the bag (icon + count). */
static void med_column(Batch *b, const Px *p, const HudState *st)
{
    float r[4];
    if (!hud_medcol_rect(st->med_count, r)) return;
    const float ax = r[0] + r[2] * 0.5f, ay = r[1] + MEDCOL_HEAD_H * 0.5f - 1.0f;
    rect(b, p, ax - 16.0f, r[1] + 2.0f, 32.0f, MEDCOL_HEAD_H - 8.0f, MEDCOL_RGBA);
    bar(b, p, ax - 8.0f, ay - 3.5f, ax, ay + 3.5f, 1.4f, COL_TEXT);                          /* "v": close */
    bar(b, p, ax, ay + 3.5f, ax + 8.0f, ay - 3.5f, 1.4f, COL_TEXT);
    const float t = p->kx * 1.5f < 1.0f ? 1.0f : p->kx * 1.5f;
    int k = 0;
    for (int i = 0; i < HUD_MEDS; ++i) {
        if (st->med_count[i] <= 0) continue;
        const float y = medcol_slot_y(k++);
        const int on = st->med_usable[i] != 0;
        rect(b, p, r[0], y, MEDCOL_SLOT, MEDCOL_SLOT, MEDCOL_RGBA);
        batch_outline(b, r[0] * p->kx, y * p->ky, MEDCOL_SLOT * p->kx, MEDCOL_SLOT * p->ky, t, on ? MEDCOL_EDGE_RGBA : MEDCOL_OFF_RGBA);
        med_icon(b, p, k_med_items[i], r[0] + MEDCOL_SLOT * 0.5f, y + MEDCOL_SLOT * 0.42f, !on);
        char num[8];
        StrBuf sb;
        sb_init(&sb, num, (int)sizeof num);
        sb_u32(&sb, (uint32_t)st->med_count[i]);
        text_right(b, p, r[0] + MEDCOL_SLOT - 5.0f, y + MEDCOL_SLOT - 16.0f, 12.0f, on ? COL_TEXT : COL_DIM, num);
    }
}

/* While a med is in use: a progress ring (clockwise from the top) with the
 * seconds left inside and what is happening under it; CANCEL is MED moved below. */
static void med_ring(Batch *b, const Px *p, const HudState *st)
{
    const float cx = MEDRING_X, cy = MEDRING_Y, ro = MEDRING_R, ri = MEDRING_R - MEDRING_W;
    const float step = 6.2831853f / (float)MEDRING_SEGS;
    float k = st->med_k < 0.0f ? 0.0f : (st->med_k > 1.0f ? 1.0f : st->med_k);
    const float done = k * (float)MEDRING_SEGS;
    disc(b, p, cx, cy, ro + 3.0f, 0x10141270u);
    for (int s = 0; s < MEDRING_SEGS; ++s) {
        const float a0 = (float)s * step;
        float split = done - (float)s;                    /* share of this segment already done */
        split = split < 0.0f ? 0.0f : (split > 1.0f ? 1.0f : split);
        const float am = a0 + step * split, a1 = a0 + step;
        for (int part = 0; part < 2; ++part) {
            const float u0 = part ? am : a0, u1 = part ? a1 : am;
            if (u1 <= u0) continue;
            const float s0 = sinf(u0), c0 = cosf(u0), s1 = sinf(u1), c1 = cosf(u1);
            const float x[4] = { cx + s0 * ro, cx + s1 * ro, cx + s0 * ri, cx + s1 * ri };
            const float y[4] = { cy - c0 * ro, cy - c1 * ro, cy - c0 * ri, cy - c1 * ri };
            quad(b, p, x, y, part ? MEDRING_TRACK_RGBA : MEDRING_RGBA);
        }
    }
    char num[12];
    StrBuf sb;
    sb_init(&sb, num, (int)sizeof num);
    sb_fixed(&sb, st->med_left < 0.0f ? 0.0f : st->med_left, 1);
    text_centre(b, p, cx, cy - 7.0f, 14.0f, COL_TEXT, num);
    const char *what = st->med == ITEM_BANDAGE ? "APPLYING BANDAGE"
                     : (st->med == ITEM_FIRSTAID ? "USING FIRST AID KIT"
                     : (st->med == ITEM_ELECTROLYTE ? "DRINKING ELECTROLYTE" : "INJECTING HEALTH SHOT"));
    const float tw = text_w(b, p, 12.0f, what);
    rect(b, p, cx - tw * 0.5f - 6.0f, MEDRING_TEXT_Y - 4.0f, tw + 12.0f, 20.0f, 0x10141270u);
    text_centre(b, p, cx, MEDRING_TEXT_Y, 12.0f, COL_TEXT, what);
}

/* M23: hit marker (an X round the aim point), damage arcs on a radius-90 ring. */
static void combat_marks(Batch *b, const Px *p, const HudState *st)
{
    const float cx = 427.0f, cy = 240.0f;
    if (st->hitmark) {
        const uint32_t c = st->hitmark == 3 ? 0xE8402EFFu : (st->hitmark == 2 ? 0xF2C14EFFu : 0xF4F4F0F0u);
        for (int k = 0; k < 4; ++k) {
            const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f, r0 = 7.0f, r1 = 15.0f, t = 1.3f;
            const float x[4] = { cx + sx * r0 - t, cx + sx * r0 + t, cx + sx * r1 - t, cx + sx * r1 + t };
            const float y[4] = { cy + sy * r0 + t, cy + sy * r0 - t, cy + sy * r1 + t, cy + sy * r1 - t };
            quad(b, p, x, y, c);
        }
    }
    for (int i = 0; i < 4; ++i) {
        if (st->hurt_a[i] <= 0.0f) continue;
        const uint32_t c = 0xC0392B00u | (uint32_t)(200.0f * st->hurt_a[i]);
        const float a0 = st->hurt_rel[i] * 0.017453293f;
        for (int s = -2; s < 2; ++s) {                     /* four segments, about 40 degrees */
            const float u0 = a0 + (float)s * 0.17f, u1 = u0 + 0.17f;
            const float x[4] = { cx + sinf(u0) * 98.0f, cx + sinf(u1) * 98.0f, cx + sinf(u0) * 86.0f, cx + sinf(u1) * 86.0f };
            const float y[4] = { cy - cosf(u0) * 98.0f, cy - cosf(u1) * 98.0f, cy - cosf(u0) * 86.0f, cy - cosf(u1) * 86.0f };
            quad(b, p, x, y, c);
        }
    }
}

/* "#7 OF 21" style rank, "2 KILLS", the clock: one line. */
static void stats_line(char *out, int cap, const HudState *st, int with_place)
{
    char num[12], clk[12];
    StrBuf sb, sn;
    sb_init(&sb, out, cap);
    if (with_place) {
        sb_str(&sb, "#");
        sb_init(&sn, num, (int)sizeof num);
        sb_u32(&sn, (uint32_t)(st->place < 1 ? 1 : st->place));
        sb_str(&sb, num);
        sb_str(&sb, " OF ");
        sb_init(&sn, num, (int)sizeof num);
        sb_u32(&sn, (uint32_t)st->players);
        sb_str(&sb, num);
        sb_str(&sb, "   ");
    }
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)(st->kills < 0 ? 0 : st->kills));
    sb_str(&sb, num);
    sb_str(&sb, st->kills == 1 ? " KILL   " : " KILLS   ");
    clock_text(clk, (int)sizeof clk, st->time_s);
    sb_str(&sb, clk);
}

static void end_screen(Batch *b, const Px *p, const HudState *st)
{
    char line[64], sub[48];
    rect(b, p, 0.0f, 132.0f, 854.0f, 150.0f, 0x0C100EC0u);
    const char *title = st->result == 1 ? "WINNER" : (st->result == 2 ? "YOU SURVIVED" : "ELIMINATED");
    const uint32_t col = st->result ? 0xF2C14EFFu : 0xE8402EFFu;
    text_centre(b, p, 427.0f, 150.0f, 36.0f, col, title);
    stats_line(line, (int)sizeof line, st, st->result != 2);
    text_centre(b, p, 427.0f, 206.0f, 15.0f, COL_TEXT, line);
    sub[0] = '\0';
    StrBuf sb;
    sb_init(&sb, sub, (int)sizeof sub);
    if (st->result == 1) {
        sb_str(&sb, "LAST ONE STANDING");
    } else if (st->result == 2) {
        char num[12];
        StrBuf sn;
        sb_init(&sn, num, (int)sizeof num);
        sb_u32(&sn, (uint32_t)st->bots_left);
        sb_str(&sb, "TIME UP - ");
        sb_str(&sb, num);
        sb_str(&sb, st->bots_left == 1 ? " BOT LEFT" : " BOTS LEFT");
    } else if (st->fell) {
        sb_str(&sb, "KILLED BY THE FALL");
    } else if (st->killer) {
        sb_str(&sb, "KILLED BY A BOT WITH ");
        sb_str(&sb, st->killer);
    }
    if (sub[0]) text_centre(b, p, 427.0f, 240.0f, 12.0f, COL_DIM, sub);
}

static void pause_screen(Batch *b, const Px *p, const HudState *st)
{
    char line[64], num[12], clk[12];
    rect(b, p, 0.0f, 0.0f, 854.0f, 480.0f, 0x0C100EA8u);
    text_centre(b, p, 427.0f, 92.0f, 36.0f, COL_TEXT, "PAUSED");
    StrBuf sb, sn;
    sb_init(&sb, line, (int)sizeof line);
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)st->alive);
    sb_str(&sb, num);
    sb_str(&sb, " ALIVE   ");
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)(st->kills < 0 ? 0 : st->kills));
    sb_str(&sb, num);
    sb_str(&sb, st->kills == 1 ? " KILL   " : " KILLS   ");
    clock_text(clk, (int)sizeof clk, st->time_left < 0.0f ? 0.0f : st->time_left);
    sb_str(&sb, clk);
    sb_str(&sb, " LEFT");
    text_centre(b, p, 427.0f, 146.0f, 13.0f, COL_DIM, line);
}

void hud_draw(Batch *b, int32_t w, int32_t h, const HudState *st)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;

    if (st->paused) {                                     /* M27 pause menu: the buttons are drawn by the controls */
        pause_screen(b, &p, st);
        return;
    }
    if (st->mode == HUD_GROUND && st->sight && !(st->sight == 1 && st->iron_baked))
        sight_view(b, &p, st->sight, st->weapon_icon, st->kick, st->iron_baked);
    if (st->mode == HUD_GROUND && !st->sight) {           /* hip crosshair: the gap shows the spread */
        const float cx = 427.0f, cy = 240.0f, g = st->crosshair;
        if (g < 0.0f) {
            rect(b, &p, cx - 1.5f, cy - 1.5f, 3.0f, 3.0f, 0xFFFFFFC0u);
        } else {
            rect(b, &p, cx - 1.0f, cy - 1.0f, 2.0f, 2.0f, 0xFFFFFFC0u);
            rect(b, &p, cx - g - 8.0f, cy - 1.0f, 8.0f, 2.0f, 0xFFFFFFC0u);
            rect(b, &p, cx + g, cy - 1.0f, 8.0f, 2.0f, 0xFFFFFFC0u);
            rect(b, &p, cx - 1.0f, cy - g - 8.0f, 2.0f, 8.0f, 0xFFFFFFC0u);
            rect(b, &p, cx - 1.0f, cy + g, 2.0f, 8.0f, 0xFFFFFFC0u);
        }
    }

    compass(b, &p, st->yaw_deg, st->marker, st->marker_bearing);
    if (st->result || st->dead) {                         /* M27 end screens: WINNER / YOU SURVIVED / ELIMINATED */
        end_screen(b, &p, st);
        return;
    }
    if (st->mode == HUD_GROUND) combat_marks(b, &p, st);

    /* Alive, kills, time left (top right). */
    {
        char line[24];
        StrBuf sb;
        sb_init(&sb, line, (int)sizeof line);
        sb_u32(&sb, (uint32_t)(st->alive < 0 ? 0 : st->alive));
        sb_str(&sb, " ALIVE");
        text_right(b, &p, 838.0f, 10.0f, 15.0f, COL_TEXT, line);
        char kl[16];
        StrBuf sk;
        sb_init(&sk, kl, (int)sizeof kl);
        sb_u32(&sk, (uint32_t)(st->kills < 0 ? 0 : st->kills));
        sb_str(&sk, " KILLS");
        text_right(b, &p, 838.0f, 30.0f, 12.0f, 0xF2C14EFFu, kl);
        char clk[12];
        const float left = st->time_left < 0.0f ? 0.0f : st->time_left;
        clock_text(clk, (int)sizeof clk, left);
        text_right(b, &p, 838.0f, 47.0f, 12.0f, left < 60.0f ? COL_HP_LOW : COL_DIM, clk);
    }

    /* Helicopter: one hint. Descent: altitude meter at the right side (user references, M21). */
    if (st->mode == HUD_FLIGHT) {
        text_centre(b, &p, 427.0f, 222.0f, 16.0f, COL_TEXT, "TAP JUMP TO DROP");
        return;
    }
    if (st->mode == HUD_DROP) {
        const float x = 772.0f, y0 = 196.0f, hgt = 168.0f, bw = 7.0f;   /* below the minimap */
        float f = st->start_m > 1.0f ? st->height_m / st->start_m : 0.0f;
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        rect(b, &p, x - 1.5f, y0 - 1.5f, bw + 3.0f, hgt + 3.0f, 0x10141270u);
        rect(b, &p, x, y0, bw, hgt, 0xF4F4F030u);
        rect(b, &p, x, y0 + hgt * (1.0f - f), bw, hgt * f, 0xF4F4F0D0u);                 /* height left */
        const float open_f = st->start_m > 1.0f ? CHUTE_AUTO_OPEN_M / st->start_m : 0.0f;  /* where the chute opens */
        if (open_f > 0.0f && open_f < 1.0f) rect(b, &p, x - 5.0f, y0 + hgt * (1.0f - open_f) - 1.0f, bw + 10.0f, 2.0f, 0xF2C14EE0u);
        const float my = y0 + hgt * (1.0f - f);
        rect(b, &p, x - 7.0f, my - 2.0f, bw + 14.0f, 4.0f, 0xFFFFFFFFu);                  /* marker */
        char line[24];
        StrBuf sb;
        sb_init(&sb, line, (int)sizeof line);
        sb_u32(&sb, (uint32_t)(st->fall_kmh > 0.0f ? st->fall_kmh + 0.5f : 0.0f));
        sb_str(&sb, " KM/H");
        text_right(b, &p, x - 12.0f, my - 8.0f, 14.0f, COL_TEXT, line);
        char hm[16];
        StrBuf sh;
        sb_init(&sh, hm, (int)sizeof hm);
        sb_u32(&sh, (uint32_t)(st->height_m > 0.0f ? st->height_m + 0.5f : 0.0f));
        sb_str(&sh, " M");
        text_right(b, &p, x - 12.0f, my + 10.0f, 10.0f, COL_DIM, hm);
        return;
    }

    /* Health bar (277, 456, 300 x 14), 10 segments. */
    {
        const float x0 = 277.0f, y0 = 461.0f, bw = 300.0f, bh = 12.0f;     /* below the weapon slots */
        float hp = st->hp < 0.0f ? 0.0f : (st->hp > 100.0f ? 100.0f : st->hp);
        rect(b, &p, x0 - 2.0f, y0 - 2.0f, bw + 4.0f, bh + 4.0f, 0x10141290u);
        rect(b, &p, x0, y0, bw * hp / 100.0f, bh, hp < 25.0f ? COL_HP_LOW : COL_HP);
        if (st->boost > 0.0f) {                           /* health shot still working: gold, ahead of the bar */
            float bx = bw * st->boost / 100.0f;
            if (bx > bw * (100.0f - hp) / 100.0f) bx = bw * (100.0f - hp) / 100.0f;
            rect(b, &p, x0 + bw * hp / 100.0f, y0 + bh - 4.0f, bx, 4.0f, 0xF2C14EE0u);
        }
        for (int k = 1; k < 10; ++k) rect(b, &p, x0 + bw * (float)k / 10.0f - 0.75f, y0, 1.5f, bh, 0x10141280u);
    }
    if (st->med) med_ring(b, &p, st);                     /* using a med: ring, seconds, name (CANCEL is a button) */

    /* Weapon in hand (silhouette), rounds loaded / in the bag, bottom right between RELOAD and JUMP. */
    if (st->weapon && st->weapon[0]) {
        char n[16] = "";
        if (st->ammo >= 0) {
            StrBuf s2;
            sb_init(&s2, n, (int)sizeof n);
            sb_u32(&s2, (uint32_t)(st->mag < 0 ? 0 : st->mag));
            sb_str(&s2, "/");
            sb_u32(&s2, (uint32_t)st->ammo);
        }
        if (st->reload_k > 0.0f) {                        /* reload progress above the weapon */
            text_centre(b, &p, 700.0f, 424.0f, 11.0f, 0xF2C14EFFu, "RELOADING");
            rect(b, &p, 650.0f, 440.0f, 100.0f, 4.0f, 0x10141290u);
            rect(b, &p, 650.0f, 440.0f, 100.0f * st->reload_k, 4.0f, 0xF2C14EFFu);
        }
        const float iw = 72.0f, wa = n[0] ? text_w(b, &p, 17.0f, n) + 6.0f : 0.0f, x = 700.0f - (iw + wa) * 0.5f;
        rect(b, &p, x - 4.0f, 448.0f, iw + wa + 8.0f, 28.0f, 0x10141260u);
        if (st->weapon_icon >= 0) batch_icon(b, st->weapon_icon, x * p.kx, 449.0f * p.ky, iw * p.kx, 26.0f * p.ky, 0xFFFFFFF0u);
        else text(b, &p, x, 456.0f, 12.0f, COL_DIM, st->weapon);
        if (n[0]) text(b, &p, x + iw + 6.0f, 453.0f, 17.0f, (st->mag > 0 || st->ammo > 0) ? COL_TEXT : COL_HP_LOW, n);
    }

    /* Gear, bottom left above the round BAG (the backpack level is on BAG itself). */
    gear_icon(b, &p, 12.0f, 376.0f, "H", st->helmet);
    gear_icon(b, &p, 46.0f, 376.0f, "V", st->vest);
}

/* A ring arc (clockwise from the top) of k of a full turn, radius r, thickness t. */
static void arc(Batch *b, const Px *p, float cx, float cy, float r, float t, float k, uint32_t c)
{
    const int segs = 40;
    const float step = 6.2831853f / (float)segs, ro = r, ri = r - t;
    for (int s = 0; s < segs; ++s) {
        const float a0 = (float)s * step;
        if (a0 >= k * 6.2831853f) break;
        float a1 = a0 + step;
        if (a1 > k * 6.2831853f) a1 = k * 6.2831853f;
        const float s0 = sinf(a0), c0 = cosf(a0), s1 = sinf(a1), c1 = cosf(a1);
        const float x[4] = { cx + s0 * ro, cx + s1 * ro, cx + s0 * ri, cx + s1 * ri };
        const float y[4] = { cy - c0 * ro, cy - c1 * ro, cy - c0 * ri, cy - c1 * ri };
        quad(b, p, x, y, c);
    }
}

void hud_top(Batch *b, int32_t w, int32_t h, const HudState *st)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    if (st->mode != HUD_GROUND || st->dead || st->result || st->paused) return;
    if (st->med_btn) {                                    /* the square MED: arrow strip, the med on it, its count */
        const float r[4] = { CTRL_MED };
        const float ax = r[0] + r[2] * 0.5f, ay = r[1] + CTRL_MED_TAB_H * 0.5f, up = st->med_open ? -1.0f : 1.0f;
        rect(b, &p, r[0], r[1] + CTRL_MED_TAB_H - 1.0f, r[2], 1.0f, 0xF4F4F060u);
        int others = 0;                                   /* the list holds only the meds not on MED */
        for (int i = 0; i < HUD_MEDS; ++i) others += st->med_count[i] > 0;
        const uint32_t ac = others ? COL_TEXT : COL_DIM;
        bar(b, &p, ax - 8.0f, ay + 3.5f * up, ax, ay - 3.5f * up, 1.4f, ac);                 /* "^" opens, "v" closes */
        bar(b, &p, ax, ay - 3.5f * up, ax + 8.0f, ay + 3.5f * up, 1.4f, ac);
        const float sy = r[1] + CTRL_MED_TAB_H, sh = r[3] - CTRL_MED_TAB_H;
        if (st->med_sel) {
            med_icon(b, &p, st->med_sel, ax, sy + sh * 0.44f, !st->med_sel_usable);
            char num[8];
            StrBuf sb;
            sb_init(&sb, num, (int)sizeof num);
            sb_u32(&sb, (uint32_t)st->med_sel_count);
            text_right(b, &p, r[0] + r[2] - 4.0f, sy + sh - 15.0f, 12.0f, st->med_sel_usable ? COL_TEXT : COL_DIM, num);
        } else {
            text_centre(b, &p, ax, sy + sh * 0.5f - 6.0f, 11.0f, COL_DIM, "NO MEDS");
        }
    }
    if (st->med_open) med_column(b, &p, st);              /* the med list above MED */
    if (st->bag_btn) {                                    /* BAG: load on its rim, backpack level bottom right */
        const float c[3] = { CTRL_BAG };
        const float k = st->bag_k < 0.0f ? 0.0f : (st->bag_k > 1.0f ? 1.0f : st->bag_k);
        arc(b, &p, c[0], c[1], c[2] + 3.0f, 3.0f, 1.0f, 0xF4F4F040u);                    /* the empty rim */
        arc(b, &p, c[0], c[1], c[2] + 3.0f, 3.0f, k, k > 0.95f ? 0xE8782CFFu : (k > 0.8f ? 0xF2C14EFFu : 0xF4F4F0F0u));
        if (st->pack) {                                   /* the level, small, in the bottom-right corner of the icon */
            static const uint32_t k_lv[4] = { 0, 0xE8E8E0FFu, 0x6AB8F0FFu, 0xC080F0FFu };
            char t[2] = { (char)('0' + st->pack), 0 };
            const float tx = c[0] + c[2] * 0.42f, ty = c[1] + c[2] * 0.20f;
            text(b, &p, tx + 1.0f, ty + 1.0f, 11.0f, 0x000000C0u, t);                    /* shadow */
            text(b, &p, tx, ty, 11.0f, k_lv[st->pack & 3], t);
        }
    }
}

void hud_menu(Batch *b, int32_t w, int32_t h)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    rect(b, &p, 0.0f, 110.0f, 854.0f, 150.0f, 0x0C100E90u);
    text_centre(b, &p, 427.0f, 135.0f, 44.0f, COL_TEXT, "SURVIVE ROYALE");
    text_centre(b, &p, 427.0f, 200.0f, 15.0f, 0xF2C14EFFu, "Land. Loot. Survive the last bot.");
    text_centre(b, &p, 427.0f, 228.0f, 11.0f, COL_DIM, "Offline - 1 km island - 20 bots");
    text_centre(b, &p, 427.0f, 445.0f, 10.0f, COL_DIM, GAME_VERSION);
}

void hud_settings(Batch *b, int32_t w, int32_t h, int auto_q, const char *now_line)
{
    static const char *const k_names[SET_COUNT] = { "AUTO QUALITY", "FPS CAP", "RESOLUTION", "VIEW DISTANCE",
                                                     "LOOK SENSITIVITY", "SHOW FPS", "SOUND" };
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    rect(b, &p, 0.0f, 0.0f, 854.0f, 480.0f, 0x0C100ED8u);
    text(b, &p, 190.0f, 30.0f, 28.0f, COL_TEXT, "SETTINGS");        /* right of BACK, clear of the dev row */
    for (int i = 0; i < SET_COUNT; ++i) {
        const float x = SET_COL0_X + (float)(i % SET_COLS) * SET_COL_DX, y = SET_ROW0_Y + (float)(i / SET_COLS) * SET_ROW_DY;
        text(b, &p, x, y - 24.0f, 13.0f, COL_TEXT, k_names[i]);
    }
    text_centre(b, &p, 427.0f, 436.0f, 12.0f, 0xF2C14EFFu, now_line);
    text_centre(b, &p, 427.0f, 458.0f, 10.0f, COL_DIM,
                auto_q ? "Auto quality lowers resolution, then view distance, then the FPS cap when the game slows down."
                       : "Auto quality is off: the game keeps exactly these settings.");
}

void hud_fps(Batch *b, int32_t w, int32_t h, int fps, int res_w, int res_h)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    char line[40], num[12];
    StrBuf sb, sn;
    sb_init(&sb, line, (int)sizeof line);
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)(fps < 0 ? 0 : fps));
    sb_str(&sb, num);
    sb_str(&sb, " FPS  ");
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)res_w);
    sb_str(&sb, num);
    sb_str(&sb, "X");
    sb_init(&sn, num, (int)sizeof num);
    sb_u32(&sn, (uint32_t)res_h);
    sb_str(&sb, num);
    rect(b, &p, 88.0f, 18.0f, text_w(b, &p, 14.0f, line) + 12.0f, 26.0f, COL_PANEL);
    text(b, &p, 94.0f, 24.0f, 14.0f, fps >= 50 ? COL_TEXT : 0xF2C14EFFu, line);
}

