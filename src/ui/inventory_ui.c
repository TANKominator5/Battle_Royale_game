/* Survive Royale - inventory panel (see inventory_ui.h). */
#include "ui/inventory_ui.h"

#include "config.h"
#include "core/strbuf.h"

#define HEADER_H  40.0f
#define CELL_W    156.0f
#define CELL_H    64.0f
#define CELL_GAP  ((INVUI_W - 3.0f * CELL_W) / 4.0f)
#define DROP_W    64.0f

static int entries(const Inventory *v, InvEntry *out)
{
    int n = 0;
    for (int s = 0; s < 2; ++s)
        if (v->weapon[s]) out[n++] = (InvEntry){ INVE_WEAPON, s, v->weapon[s], 1, 1 };
    for (int s = 0; s < 2; ++s)                              /* user: sights come off the guns (DETACH) */
        if (v->weapon[s] && v->scope[s]) out[n++] = (InvEntry){ INVE_SCOPE, s, v->scope[s], 1, 1 };
    const int gear[3] = { v->helmet, v->vest, v->pack }, kinds[3] = { IK_HELMET, IK_VEST, IK_PACK };
    for (int g = 0; g < 3; ++g)
        if (gear[g] && n < INVUI_MAX_ENTRIES) {
            const float w = inv_weight(v) - 1e-3f;
            const int ok = kinds[g] == IK_PACK ? w <= INV_CAP_NONE + inv_vest_room(v->vest)
                         : kinds[g] == IK_VEST ? w <= inv_capacity(v) - inv_vest_room(v->vest) : 1;
            out[n++] = (InvEntry){ INVE_GEAR, kinds[g], gear[g], 1, ok };
        }
    for (int i = 1; i < ITEM_COUNT && n < INVUI_MAX_ENTRIES; ++i)
        if (v->count[i]) out[n++] = (InvEntry){ INVE_STACK, i, i, v->count[i], 1 };
    return n;
}

/* A sight in the bag that fits the weapon in hand shows FIT instead of DROP (M22). */
static int can_fit(const Inventory *v, const InvEntry *e)
{
    return e->kind == INVE_STACK && k_items[e->item].kind == IK_SCOPE && v->active != INV_NO_SLOT &&
           inv_scope_fits(v->weapon[v->active], e->item);
}

static void cell_rect(int k, float *x, float *y)
{
    *x = INVUI_X + CELL_GAP + (float)(k % 3) * (CELL_W + CELL_GAP);
    *y = INVUI_Y + HEADER_H + (float)(k / 3) * CELL_H;
}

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

void invui_draw(Batch *b, int32_t w, int32_t h, const Inventory *v)
{
    Px p = { (float)w / (float)DISPLAY_REF_W, (float)h / (float)DISPLAY_REF_H };
    rect(b, &p, INVUI_X, INVUI_Y, INVUI_W, INVUI_H, 0x0C100EC8u);
    rect(b, &p, INVUI_X, INVUI_Y, INVUI_W, HEADER_H, 0x1A201CE0u);
    text(b, &p, INVUI_X + 12.0f, INVUI_Y + 13.0f, 14.0f, 0xF4F4F0FFu, "INVENTORY");
    char load[24];
    StrBuf s;
    sb_init(&s, load, (int)sizeof load);
    sb_u32(&s, (uint32_t)(inv_weight(v) + 0.5f));
    sb_char(&s, '/');
    sb_u32(&s, (uint32_t)inv_capacity(v));
    const float lx = INVUI_X + INVUI_W - 64.0f - 12.0f - text_w(b, &p, 13.0f, load);
    text(b, &p, lx, INVUI_Y + 14.0f, 13.0f, 0xF4F4F0C0u, load);
    rect(b, &p, INVUI_X + INVUI_W - 64.0f, INVUI_Y, 64.0f, HEADER_H, 0x5A2A24E0u);      /* close */
    text(b, &p, INVUI_X + INVUI_W - 64.0f + (64.0f - text_w(b, &p, 14.0f, "X")) * 0.5f, INVUI_Y + 13.0f, 14.0f,
         0xF4F4F0FFu, "X");

    InvEntry e[INVUI_MAX_ENTRIES];
    const int n = entries(v, e);
    if (!n) {
        const char *t = "EMPTY - PICK THINGS UP";
        text(b, &p, INVUI_X + (INVUI_W - text_w(b, &p, 13.0f, t)) * 0.5f, INVUI_Y + 150.0f, 13.0f, 0xF4F4F090u, t);
        return;
    }
    for (int k = 0; k < n; ++k) {
        float x, y;
        cell_rect(k, &x, &y);
        const int in_hand = e[k].kind == INVE_WEAPON && v->active == e[k].index;
        rect(b, &p, x, y + 2.0f, CELL_W, CELL_H - 4.0f, in_hand ? 0x6E5A2AD0u : 0x2A302CD0u);
        const float iw = CELL_W - DROP_W - 8.0f;
        const int wi = item_weapon_index(e[k].item);
        if (wi >= 0) {
            batch_icon(b, wi, (x + 4.0f) * p.kx, (y + 6.0f) * p.ky, iw * p.kx, 30.0f * p.ky, 0xFFFFFFF0u);
            text(b, &p, x + 6.0f, y + 42.0f, 11.0f, 0xF4F4F0FFu, item_label(e[k].item));
            const int sc = v->scope[e[k].index];
            const char *st = sc == ITEM_SCOPE_RD ? "RD" : (sc == ITEM_SCOPE_2X ? "2X" : (sc == ITEM_SCOPE_4X ? "4X" : ""));
            if (st[0]) text(b, &p, x + CELL_W - DROP_W - 6.0f - text_w(b, &p, 11.0f, st), y + 42.0f, 11.0f, 0xF2C14EFFu, st);
        } else {
            float cap = 11.0f;                                   /* long names shrink to fit the cell */
            const float tw = text_w(b, &p, cap, item_label(e[k].item));
            if (tw > iw - 6.0f) cap *= (iw - 6.0f) / tw;
            text(b, &p, x + 6.0f, y + 12.0f, cap, 0xF4F4F0FFu, item_label(e[k].item));
            if (e[k].kind == INVE_SCOPE) {
                char on[24];
                StrBuf os;
                sb_init(&os, on, (int)sizeof on);
                sb_str(&os, "ON ");
                sb_str(&os, item_label(v->weapon[e[k].index]));
                text(b, &p, x + 6.0f, y + 36.0f, 10.0f, 0xF2C14EFFu, on);
            } else if (e[k].kind == INVE_STACK) {
                char c[12];
                StrBuf cs;
                sb_init(&cs, c, (int)sizeof c);
                sb_char(&cs, 'x');
                sb_u32(&cs, (uint32_t)e[k].count);
                text(b, &p, x + 6.0f, y + 34.0f, 15.0f, 0xF2C14EFFu, c);
            } else {
                text(b, &p, x + 6.0f, y + 36.0f, 10.0f, 0xF4F4F090u, "WORN");
            }
        }
        /* DROP (or FIT for a sight that fits the gun in hand): 64 x 60 on the right of the cell. */
        const int fit = can_fit(v, &e[k]), det = e[k].kind == INVE_SCOPE;
        const char *bt = det ? "DETACH" : (fit ? "FIT" : "DROP");
        rect(b, &p, x + CELL_W - DROP_W, y + 2.0f, DROP_W, CELL_H - 4.0f,
             (fit || det) ? 0x6E5A2AE0u : (e[k].can_drop ? 0x8A3A2CE0u : 0x3A3A3AA0u));
        const float bc = det ? 9.0f : 11.0f;                 /* DETACH is a long word for the 64-unit button */
        text(b, &p, x + CELL_W - DROP_W + (DROP_W - text_w(b, &p, bc, bt)) * 0.5f, y + 27.0f, bc,
             e[k].can_drop ? 0xF4F4F0FFu : 0xF4F4F060u, bt);
    }
}

int invui_hit(const Inventory *v, float x, float y, InvEntry *e)
{
    if (x < INVUI_X || x > INVUI_X + INVUI_W || y < INVUI_Y || y > INVUI_Y + INVUI_H) return INVUI_NONE;
    if (y < INVUI_Y + HEADER_H) return x >= INVUI_X + INVUI_W - 64.0f ? INVUI_CLOSE : INVUI_INSIDE;
    InvEntry list[INVUI_MAX_ENTRIES];
    const int n = entries(v, list);
    for (int k = 0; k < n; ++k) {
        float cx, cy;
        cell_rect(k, &cx, &cy);
        if (x >= cx + CELL_W - DROP_W && x <= cx + CELL_W && y >= cy && y <= cy + CELL_H) {
            if (!list[k].can_drop) return INVUI_INSIDE;
            *e = list[k];
            if (list[k].kind == INVE_SCOPE) return INVUI_DETACH;
            return can_fit(v, &list[k]) ? INVUI_FIT : INVUI_DROP;
        }
    }
    return INVUI_INSIDE;
}
