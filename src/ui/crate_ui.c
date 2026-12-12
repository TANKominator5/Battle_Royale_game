/* Survive Royale - death crate panel (see crate_ui.h). */
#include "ui/crate_ui.h"

#include "config.h"
#include "core/strbuf.h"
#include "ui/inventory_ui.h"

#define HEADER_H  40.0f
#define CELL_W    156.0f
#define CELL_H    64.0f
#define CELL_GAP  ((INVUI_W - 3.0f * CELL_W) / 4.0f)
#define TAKE_W    64.0f
#define ALL_W     110.0f

typedef struct Px { float kx, ky; } Px;

static void rect(Batch *b, const Px *p, float x, float y, float w, float h, uint32_t c)
{
    batch_rect(b, x * p->kx, y * p->ky, w * p->kx, h * p->ky, c);
}

static void text(Batch *b, const Px *p, float x, float y, float cap, uint32_t c, const char *t)
{
    batch_hud_text(b, x * p->kx, y * p->ky, cap * p->ky, c, t);
}

static float text_w(const Batch *b, const Px *p, float cap, const char *t)
{
    return batch_hud_text_width(b, cap * p->ky, t) / p->kx;
}

static void cell_rect(int k, float *x, float *y)
{
    *x = INVUI_X + CELL_GAP + (float)(k % 3) * (CELL_W + CELL_GAP);
    *y = INVUI_Y + HEADER_H + (float)(k / 3) * CELL_H;
}

void crateui_draw(Batch *b, int32_t w, int32_t h, const LootState *l, int crate)
{
    Px p = { (float)w / (float)DISPLAY_REF_W, (float)h / (float)DISPLAY_REF_H };
    rect(b, &p, INVUI_X, INVUI_Y, INVUI_W, INVUI_H, 0x0C100EC8u);
    rect(b, &p, INVUI_X, INVUI_Y, INVUI_W, HEADER_H, 0x2A3022E0u);
    text(b, &p, INVUI_X + 12.0f, INVUI_Y + 13.0f, 14.0f, 0xF4F4F0FFu, "CRATE");
    const float ax = INVUI_X + INVUI_W - 64.0f - ALL_W - 6.0f;
    rect(b, &p, ax, INVUI_Y, ALL_W, HEADER_H, 0x4E6A3AE0u);                                 /* TAKE ALL */
    text(b, &p, ax + (ALL_W - text_w(b, &p, 12.0f, "TAKE ALL")) * 0.5f, INVUI_Y + 14.0f, 12.0f, 0xF4F4F0FFu, "TAKE ALL");
    rect(b, &p, INVUI_X + INVUI_W - 64.0f, INVUI_Y, 64.0f, HEADER_H, 0x5A2A24E0u);          /* close */
    text(b, &p, INVUI_X + INVUI_W - 64.0f + (64.0f - text_w(b, &p, 14.0f, "X")) * 0.5f, INVUI_Y + 13.0f, 14.0f,
         0xF4F4F0FFu, "X");
    int idx[CRATEUI_MAX];
    const int n = loot_crate_items(l, crate, idx, CRATEUI_MAX);
    for (int k = 0; k < n; ++k) {
        const LootItem *it = &l->items[idx[k]];
        float x, y;
        cell_rect(k, &x, &y);
        rect(b, &p, x, y + 2.0f, CELL_W, CELL_H - 4.0f, 0x2A302CD0u);
        const float iw = CELL_W - TAKE_W - 8.0f;
        const int wi = item_weapon_index(it->item);
        if (wi >= 0) {
            batch_icon(b, wi, (x + 4.0f) * p.kx, (y + 6.0f) * p.ky, iw * p.kx, 30.0f * p.ky, 0xFFFFFFF0u);
            text(b, &p, x + 6.0f, y + 42.0f, 11.0f, 0xF4F4F0FFu, item_label(it->item));
        } else {
            float cap = 11.0f;
            const float tw = text_w(b, &p, cap, item_label(it->item));
            if (tw > iw - 6.0f) cap *= (iw - 6.0f) / tw;
            text(b, &p, x + 6.0f, y + 12.0f, cap, 0xF4F4F0FFu, item_label(it->item));
            if (it->count > 1) {
                char c[12];
                StrBuf cs;
                sb_init(&cs, c, (int)sizeof c);
                sb_char(&cs, 'x');
                sb_u32(&cs, (uint32_t)it->count);
                text(b, &p, x + 6.0f, y + 34.0f, 15.0f, 0xF2C14EFFu, c);
            }
        }
        rect(b, &p, x + CELL_W - TAKE_W, y + 2.0f, TAKE_W, CELL_H - 4.0f, 0x4E6A3AE0u);
        text(b, &p, x + CELL_W - TAKE_W + (TAKE_W - text_w(b, &p, 11.0f, "TAKE")) * 0.5f, y + 26.0f, 11.0f, 0xF4F4F0FFu, "TAKE");
    }
}

int crateui_hit(const LootState *l, int crate, float x, float y, int *item)
{
    if (x < INVUI_X || x > INVUI_X + INVUI_W || y < INVUI_Y || y > INVUI_Y + INVUI_H) return CRATEUI_NONE;
    if (y < INVUI_Y + HEADER_H) {
        if (x >= INVUI_X + INVUI_W - 64.0f) return CRATEUI_CLOSE;
        const float ax = INVUI_X + INVUI_W - 64.0f - ALL_W - 6.0f;
        return x >= ax && x <= ax + ALL_W ? CRATEUI_ALL : CRATEUI_INSIDE;
    }
    int idx[CRATEUI_MAX];
    const int n = loot_crate_items(l, crate, idx, CRATEUI_MAX);
    for (int k = 0; k < n; ++k) {
        float cx, cy;
        cell_rect(k, &cx, &cy);
        if (x >= cx && x <= cx + CELL_W && y >= cy && y <= cy + CELL_H) {   /* the whole cell takes it */
            *item = idx[k];
            return CRATEUI_TAKE;
        }
    }
    return CRATEUI_INSIDE;
}
