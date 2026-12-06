/* Survive Royale - HUD v1 (see hud.h). */
#include "ui/hud.h"

#include <math.h>

#include "config.h"
#include "core/strbuf.h"
#include "ui/font.h"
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
static void compass(Batch *b, const Px *p, float yaw)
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
static void sight_view(Batch *b, const Px *p, int sight)
{
    const float cx = 427.0f, cy = 240.0f;
    const uint32_t metal = 0x1C1E20FFu, reticle = 0x101010F0u;
    if (sight == 1) {                                     /* iron sights: rear notch + front post (tip = aim point) */
        rect(b, p, cx - 74.0f, cy + 14.0f, 64.0f, 54.0f, metal);
        rect(b, p, cx + 10.0f, cy + 14.0f, 64.0f, 54.0f, metal);
        rect(b, p, cx - 74.0f, cy + 68.0f, 148.0f, 40.0f, metal);
        rect(b, p, cx - 3.0f, cy, 6.0f, 108.0f, 0x2A2C2EFFu);
        rect(b, p, cx - 1.0f, cy, 2.0f, 3.0f, 0xF2C14EFFu); /* a dot of paint on the post */
    } else if (sight == 2) {                              /* red dot: housing ring, mount, the dot */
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

void hud_draw(Batch *b, int32_t w, int32_t h, const HudState *st)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;

    if (st->mode == HUD_GROUND && st->sight) sight_view(b, &p, st->sight);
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

    compass(b, &p, st->yaw_deg);

    /* Alive / timer, top right. */
    {
        char line[24];
        StrBuf s;
        sb_init(&s, line, (int)sizeof line);
        sb_u32(&s, (uint32_t)(st->alive < 0 ? 0 : st->alive));
        sb_str(&s, " ALIVE");
        text_right(b, &p, 838.0f, 10.0f, 15.0f, COL_TEXT, line);
        char clk[12];
        clock_text(clk, (int)sizeof clk, st->time_s);
        text_right(b, &p, 838.0f, 32.0f, 13.0f, COL_DIM, clk);
    }

    /* Helicopter: one hint. Descent: altitude meter at the right side (user references, M21). */
    if (st->mode == HUD_FLIGHT) {
        text_centre(b, &p, 427.0f, 222.0f, 16.0f, COL_TEXT, "TAP JUMP TO DROP");
        return;
    }
    if (st->mode == HUD_DROP) {
        const float x = 772.0f, y0 = 110.0f, hgt = 240.0f, bw = 7.0f;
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
        for (int k = 1; k < 10; ++k) rect(b, &p, x0 + bw * (float)k / 10.0f - 0.75f, y0, 1.5f, bh, 0x10141280u);
    }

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

    /* Gear, bottom left. */
    gear_icon(b, &p, 16.0f, 450.0f, "H", st->helmet);
    gear_icon(b, &p, 50.0f, 450.0f, "V", st->vest);
    gear_icon(b, &p, 84.0f, 450.0f, "B", st->pack);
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

