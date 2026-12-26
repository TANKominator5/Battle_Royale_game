/* Survive Royale - touch controls (see controls.h). */
#include "ui/controls.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "core/strbuf.h"
#include "ui/font.h"

/* ---- Layout ----------------------------------------------------------------- */

static void set_circle(UiButton *b, const char *label, float cx, float cy, float r)
{
    b->shape = BTN_SHAPE_CIRCLE;
    b->x = cx; b->y = cy; b->w = r; b->h = r;
    strncpy(b->label, label, sizeof b->label - 1);
    b->visible = 1;
}

static void set_rect(UiButton *b, const char *label, float x, float y, float w, float h)
{
    b->shape = BTN_SHAPE_RECT;
    b->x = x; b->y = y; b->w = w; b->h = h;
    strncpy(b->label, label, sizeof b->label - 1);
    b->visible = 1;
}

#define CIRCLE(b, label, args) set_circle(b, label, args)
#define RECT(b, label, args)   set_rect(b, label, args)

void controls_init(Controls *c, int show_dev)
{
    memset(c, 0, sizeof *c);
    c->stick.base_x = c->stick.knob_x = CTRL_JOY_X;
    c->stick.base_y = c->stick.knob_y = CTRL_JOY_Y;
    CIRCLE(&c->btn[BTN_FIRE],   "FIRE",   CTRL_FIRE);
    CIRCLE(&c->btn[BTN_ADS],    "SCOPE",    CTRL_ADS);
    CIRCLE(&c->btn[BTN_RELOAD], "R",      CTRL_RELOAD);
    CIRCLE(&c->btn[BTN_JUMP],   "JUMP",   CTRL_JUMP);
    RECT(&c->btn[BTN_MED],      "",       CTRL_MED);
    RECT(&c->btn[BTN_SLOT1],    "1",      CTRL_SLOT1);
    RECT(&c->btn[BTN_SLOT2],    "2",      CTRL_SLOT2);
    RECT(&c->btn[BTN_PICKUP],   "PICK UP", CTRL_PICKUP);
    RECT(&c->btn[BTN_OPEN],     "OPEN",    CTRL_OPEN);
    CIRCLE(&c->btn[BTN_BAG],    "BAG",    CTRL_BAG);
    RECT(&c->btn[BTN_PAUSE],    "II",     CTRL_PAUSE);
    CIRCLE(&c->btn[BTN_CROUCH], "CROUCH", CTRL_CROUCH);
    RECT(&c->btn[BTN_PLAY],     "PLAY",   CTRL_PLAY);
    RECT(&c->btn[BTN_HELI_JUMP], "JUMP",  CTRL_HELI_JUMP);
    RECT(&c->btn[BTN_CHUTE],    "PARACHUTE", CTRL_CHUTE);
    RECT(&c->btn[BTN_RESUME],   "RESUME",  CTRL_RESUME);
    RECT(&c->btn[BTN_HOME],     "HOME",    CTRL_HOME);
    RECT(&c->btn[BTN_RESTART],  "RESTART", CTRL_RESTART);
    c->btn[BTN_RESUME].visible = c->btn[BTN_HOME].visible = c->btn[BTN_RESTART].visible = 0;
    RECT(&c->btn[BTN_SETTINGS], "SETTINGS", CTRL_SETTINGS);
    RECT(&c->btn[BTN_SET_BACK], "BACK",     CTRL_SET_BACK);
    c->btn[BTN_SETTINGS].visible = c->btn[BTN_SET_BACK].visible = 0;
    /* Icons instead of words on the in-match buttons (user); menus keep their text. */
    c->btn[BTN_FIRE].glyph = UBI_FIRE + 1;
    c->btn[BTN_ADS].glyph = UBI_SCOPE + 1;
    c->btn[BTN_RELOAD].glyph = UBI_RELOAD + 1;
    c->btn[BTN_JUMP].glyph = UBI_JUMP + 1;
    c->btn[BTN_MED].glyph = UBI_MED + 1;
    c->btn[BTN_BAG].glyph = UBI_BAG + 1;
    c->btn[BTN_BAG].big_glyph = 1;
    c->btn[BTN_PAUSE].glyph = UBI_PAUSE + 1;
    c->btn[BTN_CROUCH].glyph = UBI_CROUCH + 1;
    c->btn[BTN_OPEN].glyph = UBI_DOOR_OPEN + 1;
    c->btn[BTN_HELI_JUMP].glyph = UBI_EXIT + 1;
    c->btn[BTN_CHUTE].glyph = UBI_CHUTE + 1;
    for (int i = 0; i < SET_COUNT; ++i) {     /* value buttons of the settings page; labels set by the app */
        set_rect(&c->btn[BTN_SET0 + i], "", SET_COL0_X + (float)(i % SET_COLS) * SET_COL_DX, SET_ROW0_Y + (float)(i / SET_COLS) * SET_ROW_DY,
                 SET_BTN_W, SET_BTN_H);
        c->btn[BTN_SET0 + i].visible = 0;
    }
    c->btn[BTN_CHUTE].visible = 0;
    c->btn[BTN_PLAY].visible = 0;             /* the app shows the buttons of each match phase */
    c->btn[BTN_HELI_JUMP].visible = 0;
    c->btn[BTN_FIRE].look_drag = 1;
    c->btn[BTN_PICKUP].visible = 0;           /* contextual: shown when loot is near (M17) */
    c->btn[BTN_OPEN].visible = 0;             /* contextual: shown next to a door (M13b) */

    static const char *const dev_labels[4] = { "RES", "PACE", "LOAD", "VIZ" };
    for (int i = 0; i < 4; ++i) {
        UiButton *b = &c->btn[BTN_DEV_RES + i];
        set_rect(b, dev_labels[i], CTRL_DEV_X0 + (float)i * (CTRL_DEV_W + CTRL_DEV_GAP),
                 CTRL_DEV_Y, CTRL_DEV_W, CTRL_DEV_H);
        b->dev = 1;
        b->visible = (uint8_t)(show_dev != 0);
    }
}

/* ---- Hit testing -------------------------------------------------------------- */

static int button_hit(const UiButton *b, float x, float y)
{
    if (!b->visible) return 0;
    if (b->shape == BTN_SHAPE_CIRCLE) {
        const float dx = x - b->x, dy = y - b->y, r = b->w + CTRL_HIT_SLACK;
        return dx * dx + dy * dy <= r * r;
    }
    return x >= b->x - CTRL_HIT_SLACK && x <= b->x + b->w + CTRL_HIT_SLACK &&
           y >= b->y - CTRL_HIT_SLACK && y <= b->y + b->h + CTRL_HIT_SLACK;
}

static int in_joy_grab(float x, float y)
{
    const float dx = x - CTRL_JOY_X, dy = y - CTRL_JOY_Y;
    return dx * dx + dy * dy <= CTRL_JOY_GRAB_R * CTRL_JOY_GRAB_R;
}

static int on_lock_target(float x, float y)
{
    const float dx = x - CTRL_JOY_X, dy = y - (CTRL_JOY_Y - CTRL_SPRINT_LOCK_DY);
    return dx * dx + dy * dy <= CTRL_SPRINT_LOCK_HIT_R * CTRL_SPRINT_LOCK_HIT_R;
}

static void stick_locked(Joystick *s)
{
    s->knob_x = s->base_x;
    s->knob_y = s->base_y - CTRL_JOY_RADIUS;
    s->out_x = 0.0f;
    s->out_y = -1.0f;
}

static void stick_set_knob(Joystick *s, float x, float y)
{
    float dx = x - s->base_x, dy = y - s->base_y;
    const float d = sqrtf(dx * dx + dy * dy);
    if (d > CTRL_JOY_RADIUS) {
        dx *= CTRL_JOY_RADIUS / d;
        dy *= CTRL_JOY_RADIUS / d;
    }
    s->knob_x = s->base_x + dx;
    s->knob_y = s->base_y + dy;
    const float mag = (d > CTRL_JOY_RADIUS ? CTRL_JOY_RADIUS : d) / CTRL_JOY_RADIUS;
    if (mag < CTRL_JOY_DEADZONE || d <= 0.0f) {
        s->out_x = s->out_y = 0.0f;
    } else {
        const float scaled = (mag - CTRL_JOY_DEADZONE) / (1.0f - CTRL_JOY_DEADZONE);
        s->out_x = dx / (mag * CTRL_JOY_RADIUS) * scaled;
        s->out_y = dy / (mag * CTRL_JOY_RADIUS) * scaled;
    }
    /* Sprint-lock target: shown while pushed forward, armed while the finger is on it. */
    s->lock_armed = (uint8_t)on_lock_target(x, y);
    s->lock_shown = (uint8_t)(s->lock_armed || -s->out_y >= CTRL_SPRINT_LOCK_SHOW);
}

/* ---- Update --------------------------------------------------------------------- */

static int map_dragged(const MapTouch *touch, float x, float y)
{
    const float dx = x - touch->x, dy = y - touch->y;
    return dx * dx + dy * dy >= MAP_DRAG_SLOP * MAP_DRAG_SLOP;
}

static void map_motion(Controls *c, float x, float y, const TouchPointer *second)
{
    MapTouch *a = &c->map_touch[0], *b = &c->map_touch[1];
    MapGesture g = { a->x, a->y, x, y, 1.0f };
    if (second) {
        const float ux = b->x - a->x, uy = b->y - a->y;
        const float vx = second->x - x, vy = second->y - y;
        const float before = fmaxf(MAP_PINCH_MIN_SPAN, sqrtf(ux * ux + uy * uy));
        const float after = fmaxf(MAP_PINCH_MIN_SPAN, sqrtf(vx * vx + vy * vy));
        g = (MapGesture){ (a->x + b->x) * 0.5f, (a->y + b->y) * 0.5f,
                         (x + second->x) * 0.5f, (y + second->y) * 0.5f, after / before };
        b->x = second->x;
        b->y = second->y;
    }
    a->x = x;
    a->y = y;
    c->map_gesture = g;
}

static void on_down(Controls *c, const TouchEvent *ev)
{
    if (c->map_panel && (c->map_touch[0].serial || !button_hit(&c->btn[BTN_MAP], ev->x, ev->y))) {
        if (!c->map_touch[0].serial) {
            c->map_touch[0] = (MapTouch){ ev->serial, ev->x, ev->y };
            c->map_dragging = 0;
            c->map_rebase = 0;
        } else if (!c->map_touch[1].serial) {
            c->map_touch[1] = (MapTouch){ ev->serial, ev->x, ev->y };
            c->map_dragging = 1;                           /* neither finger can place a pin */
            c->map_rebase = 1;                             /* adding a finger cannot jump the view */
        }
        return;
    }
    if (!c->map_panel && c->panel_open && ev->x >= c->panel_x && ev->x <= c->panel_x + c->panel_w &&
        ev->y >= c->panel_y && ev->y <= c->panel_y + c->panel_h) {
        c->panel_tap = 1;                                  /* the panel decides what it hit */
        c->tap_x = ev->x;
        c->tap_y = ev->y;
        return;
    }
    for (int i = BTN_COUNT - 1; i >= 0; --i) {             /* dev row first, then game buttons */
        UiButton *b = &c->btn[i];
        if (!button_hit(b, ev->x, ev->y)) continue;
        if (b->owner == 0) {
            b->owner = ev->serial;
            b->last_x = ev->x;
            b->last_y = ev->y;
            c->pressed_mask |= 1u << i;
        }
        return;   /* a second finger on a held button is swallowed, never leaks to look */
    }
    if (!c->hide_stick && (in_joy_grab(ev->x, ev->y) || (c->stick.sprint_lock && on_lock_target(ev->x, ev->y)))) {
        if (c->stick.owner == 0) {
            c->stick.owner = ev->serial;
            c->stick.sprint_lock = 0;                   /* touching the stick ends the lock */
            stick_set_knob(&c->stick, ev->x, ev->y);
        }
        return;
    }
    if (c->look.owner == 0) {
        c->look.owner = ev->serial;
        c->look.last_x = ev->x;
        c->look.last_y = ev->y;
    }
}

static void on_up(Controls *c, const TouchEvent *ev)
{
    MapTouch *first = &c->map_touch[0], *second = &c->map_touch[1];
    if (second->serial == ev->serial) {
        second->serial = 0;
        c->map_rebase = 1;
        return;
    }
    if (first->serial == ev->serial) {
        if (!second->serial && !c->map_rebase && ev->type == TOUCH_UP) {
            if (!c->map_dragging && !map_dragged(first, ev->x, ev->y)) {
                c->panel_tap = 1;
                c->tap_x = ev->x;
                c->tap_y = ev->y;
            } else {
                map_motion(c, ev->x, ev->y, NULL);
            }
        }
        *first = *second;
        second->serial = 0;
        c->map_rebase = 1;
        return;
    }
    for (int i = 0; i < BTN_COUNT; ++i) {
        UiButton *b = &c->btn[i];
        if (b->owner != ev->serial) continue;
        if (b->look_drag) {
            c->look_dx += ev->x - b->last_x;
            c->look_dy += ev->y - b->last_y;
        }
        b->owner = 0;
        c->released_mask |= 1u << i;
        return;
    }
    if (c->stick.owner == ev->serial) {
        c->stick.owner = 0;
        c->stick.sprint_lock = (uint8_t)(c->stick.lock_armed || on_lock_target(ev->x, ev->y));
        c->stick.lock_armed = c->stick.lock_shown = 0;
        if (c->stick.sprint_lock) stick_locked(&c->stick);
        else {
            c->stick.knob_x = c->stick.base_x; c->stick.knob_y = c->stick.base_y;
            c->stick.out_x = c->stick.out_y = 0.0f;
        }
        return;
    }
    if (c->look.owner == ev->serial) {
        c->look_dx += ev->x - c->look.last_x;
        c->look_dy += ev->y - c->look.last_y;
        c->look.owner = 0;
    }
}

void controls_update(Controls *c, InputState *in)
{
    c->pressed_mask = 0;
    c->released_mask = 0;
    c->panel_tap = 0;
    c->look_dx = c->look_dy = 0.0f;
    c->map_gesture.scale = 0.0f;
    if (!c->map_panel) c->map_touch[0].serial = c->map_touch[1].serial = 0;

    TouchEvent ev;
    while (input_pop(in, &ev)) {
        if (ev.type == TOUCH_DOWN) on_down(c, &ev);
        else on_up(c, &ev);                    /* UP and CANCEL both release */
    }

    if (c->map_touch[0].serial) {
        const TouchPointer *first = input_find(in, c->map_touch[0].serial);
        const TouchPointer *second = input_find(in, c->map_touch[1].serial);
        if (first && c->map_rebase) {
            c->map_touch[0].x = first->x;
            c->map_touch[0].y = first->y;
            if (second) {
                c->map_touch[1].x = second->x;
                c->map_touch[1].y = second->y;
            }
            c->map_rebase = 0;
        } else if (first && (c->map_dragging || map_dragged(&c->map_touch[0], first->x, first->y))) {
            c->map_dragging = 1;
            map_motion(c, first->x, first->y, second);
        }
    }

    /* Continuous drags from current positions. A missing pointer here means
     * its release is still to come; ownership is only dropped by events. */
    const TouchPointer *p;
    if (c->stick.owner && (p = input_find(in, c->stick.owner)) != NULL)
        stick_set_knob(&c->stick, p->x, p->y);
    if (c->look.owner && (p = input_find(in, c->look.owner)) != NULL) {
        c->look_dx += p->x - c->look.last_x;
        c->look_dy += p->y - c->look.last_y;
        c->look.last_x = p->x;
        c->look.last_y = p->y;
    }
    c->held_mask = 0;
    for (int i = 0; i < BTN_COUNT; ++i) {
        UiButton *b = &c->btn[i];
        if (!b->owner) continue;
        c->held_mask |= 1u << i;
        if (b->look_drag && (p = input_find(in, b->owner)) != NULL) {
            c->look_dx += p->x - b->last_x;
            c->look_dy += p->y - b->last_y;
            b->last_x = p->x;
            b->last_y = p->y;
        }
    }
}

void controls_reset(Controls *c)
{
    for (int i = 0; i < BTN_COUNT; ++i) c->btn[i].owner = 0;
    c->stick.owner = 0;
    c->stick.out_x = c->stick.out_y = 0.0f;
    c->stick.sprint_lock = c->stick.lock_armed = c->stick.lock_shown = 0;
    c->stick.knob_x = c->stick.base_x; c->stick.knob_y = c->stick.base_y;
    c->look.owner = 0;
    c->held_mask = 0;
    c->map_touch[0].serial = c->map_touch[1].serial = 0;
}

/* ---- Drawing ------------------------------------------------------------------- */

#define COL_FILL       0xFFFFFF26u
#define COL_FILL_HELD  0xFFFFFF80u
#define COL_EDGE       0xFFFFFFB0u
#define COL_TEXT       0xFFFFFFE6u
#define COL_DEV_FILL   0xE0A03040u
#define COL_DEV_HELD   0xE0A030C0u
#define COL_DEV_EDGE   0xF2C14EE0u

typedef struct Px { float kx, ky, ts; } Px;    /* reference -> pixel scale, text scale */

/* Button labels in the HUD font (M18): capitals CTRL_LABEL_CAP reference units tall. */
static void draw_label(Batch *b, const Px *px, float cx, float cy, const char *l1, const char *l2, uint32_t col)
{
    const float cap = CTRL_LABEL_CAP * px->ky, gap = cap * 0.55f;
    const int two = l2 && l2[0];
    float y = cy * px->ky - (two ? cap + gap * 0.5f : cap * 0.5f);
    batch_hud_text(b, cx * px->kx - batch_hud_text_width(b, cap, l1) * 0.5f, y, cap, col, l1);
    if (two) {
        y += cap + gap;
        batch_hud_text(b, cx * px->kx - batch_hud_text_width(b, cap, l2) * 0.5f, y, cap, col, l2);
    }
}

/* A button icon (ui.bin v5) of size s centred at (cx, cy), reference units. */
static void draw_glyph(Batch *b, const Px *px, int g, float cx, float cy, float s, uint32_t col)
{
    const float tx = (float)(UI_BTNICON_X + (unsigned)(g % (int)UI_BTNICON_PER_ROW) * UI_BTNICON_PITCH);
    const float ty = (float)(UI_BTNICON_Y + (unsigned)(g / (int)UI_BTNICON_PER_ROW) * UI_BTNICON_PITCH);
    batch_textured(b, (cx - s * 0.5f) * px->kx, (cy - s * 0.5f) * px->ky, s * px->kx, s * px->ky, tx, ty,
                   tx + (float)UI_BTNICON_S, ty + (float)UI_BTNICON_S, col);
}

/* The icon, and the value line (meds carried, bag load) under it if there is one. */
static void draw_glyph_value(Batch *b, const Px *px, const UiButton *u, float cx, float cy, float size)
{
    const int two = u->value[0] != 0;
    const float cap = CTRL_LABEL_CAP * 0.8f;
    const float s = two ? size * 0.78f : size;
    const float iy = two ? cy - cap * 0.75f : cy;
    draw_glyph(b, px, u->glyph - 1, cx, iy, s, 0xFFFFFFF0u);
    if (two)
        batch_hud_text(b, cx * px->kx - batch_hud_text_width(b, cap * px->ky, u->value) * 0.5f, (iy + s * 0.5f + 1.0f) * px->ky,
                       cap * px->ky, COL_TEXT, u->value);
}

static void draw_button(Batch *b, const Px *px, const UiButton *u)
{
    const int held = u->owner != 0;
    const uint32_t fill = u->dev ? (held ? COL_DEV_HELD : COL_DEV_FILL)
                        : u->tint ? (held ? (u->tint | 0xFFu) : u->tint)
                                 : (held ? COL_FILL_HELD : (u->active ? 0xF2C14E70u : COL_FILL));
    const uint32_t edge = u->dev ? COL_DEV_EDGE : COL_EDGE;
    if (u->shape == BTN_SHAPE_CIRCLE) {
        const float r = u->w * px->kx;
        batch_shape(b, SHAPE_DISC, u->x * px->kx, u->y * px->ky, r, fill);
        batch_shape(b, SHAPE_RING, u->x * px->kx, u->y * px->ky, r, edge);
        if (u->glyph && b->hud_ready) draw_glyph_value(b, px, u, u->x, u->y, u->w * (u->big_glyph ? 1.42f : 1.2f));
        else draw_label(b, px, u->x, u->y, u->label, u->value, COL_TEXT);
    } else {
        const float x = u->x * px->kx, y = u->y * px->ky, w = u->w * px->kx, h = u->h * px->ky;
        if (u->icon || (u->label[0] >= '1' && u->label[0] <= '2' && !u->label[1])) {
            /* Weapon slot (user): dark glass, the gun in hand gets a gold frame and a white silhouette, the other
             * one stays grey; its rounds sit inside, bottom left: loaded (big) / in the bag (small). */
            const int on = u->active != 0;
            batch_rect(b, x, y, w, h, held ? 0x2A2E2AB0u : (on ? 0x1A1C1AA0u : 0x10121080u));
            if (on) {
                const float t = px->kx * 1.5f < 1.5f ? 1.5f : px->kx * 1.5f;
                batch_outline(b, x, y, w, h, t, 0xF2C14EFFu);
            } else {
                batch_outline(b, x, y, w, h, 1.0f, 0xF4F4F040u);
            }
            if (!u->icon) {                                        /* empty slot: just its number, faint */
                const float cap = CTRL_LABEL_CAP * px->ky;
                batch_hud_text(b, x + (w - batch_hud_text_width(b, cap, u->label)) * 0.5f, y + (h - cap) * 0.5f, cap,
                               0xFFFFFF50u, u->label);
                return;
            }
            batch_icon(b, u->icon - 1, x + w * 0.40f, y + h * 0.12f, w * 0.57f, h * 0.76f, on ? 0xFFFFFFFFu : 0xFFFFFF78u);
            const char *sl = u->value;
            while (*sl && *sl != '/') ++sl;
            if (u->value[0]) {
                char mag[8];
                int n = (int)(sl - u->value);
                if (n > 7) n = 7;
                memcpy(mag, u->value, (size_t)n);
                mag[n] = '\0';
                const float big = 14.0f * px->ky, small = 10.0f * px->ky;
                const float tx = x + 5.0f * px->kx, by = y + h - 6.0f * px->ky;
                const uint32_t mc = mag[0] == '0' && !mag[1] ? 0xE8503CFFu : (on ? COL_TEXT : 0xFFFFFFA0u);
                batch_hud_text(b, tx, by - big, big, mc, mag);
                if (*sl) batch_hud_text(b, tx + batch_hud_text_width(b, big, mag) + 1.0f * px->kx, by - small, small,
                                        on ? 0xF4F4F0C0u : 0xFFFFFF80u, sl);
            }
        } else {
            batch_rect(b, x, y, w, h, fill);
            batch_outline(b, x, y, w, h, 1.0f, edge);              /* thin borders (user) */
        }
        if (u->icon) {
        } else if (u->glyph && b->hud_ready) {
            draw_glyph_value(b, px, u, u->x + u->w * 0.5f, u->y + u->h * 0.5f, (u->w < u->h ? u->w : u->h) * 0.72f);
        } else {
            draw_label(b, px, u->x + u->w * 0.5f, u->y + u->h * 0.5f, u->label, u->value, COL_TEXT);
        }
    }
}

static void sb_signed(StrBuf *s, float v, int decimals)
{
    if (v >= 0.0f) sb_char(s, '+');
    sb_fixed(s, v, decimals);
}

void controls_draw(const Controls *c, Batch *b, int32_t w, int32_t h, int viz, const InputState *in)
{
    Px px;
    px.kx = (float)w / (float)DISPLAY_REF_W;
    px.ky = (float)h / (float)DISPLAY_REF_H;
    int ts = (h + 90) / 180;
    if (ts < 2) ts = 2;
    px.ts = (float)ts;

    if (viz) {
        /* Joystick grab circle. */
        batch_shape(b, SHAPE_RING, CTRL_JOY_X * px.kx, CTRL_JOY_Y * px.ky, CTRL_JOY_GRAB_R * px.kx, 0x7CDB7C90u);
    }

    for (int i = 0; i < BTN_COUNT; ++i)
        if (c->btn[i].visible && !c->btn[i].ghost) draw_button(b, &px, &c->btn[i]);

    if (c->hide_stick) goto touches;
    /* Fixed joystick: base + knob (brighter while held or sprint-locked), and the
     * sprint-lock target above it while pushed forward or locked. */
    const float jr = CTRL_JOY_RADIUS * px.kx;
    const int active = c->stick.owner != 0 || c->stick.sprint_lock;
    batch_shape(b, SHAPE_DISC, c->stick.base_x * px.kx, c->stick.base_y * px.ky, jr, active ? COL_FILL : 0xFFFFFF14u);
    batch_shape(b, SHAPE_RING, c->stick.base_x * px.kx, c->stick.base_y * px.ky, jr, active ? COL_EDGE : 0xFFFFFF50u);
    batch_shape(b, SHAPE_DISC, c->stick.knob_x * px.kx, c->stick.knob_y * px.ky, jr * 0.45f,
                active ? COL_FILL_HELD : 0xFFFFFF40u);
    if (c->stick.lock_shown || c->stick.sprint_lock) {
        const float lx = CTRL_JOY_X * px.kx, ly = (CTRL_JOY_Y - CTRL_SPRINT_LOCK_DY) * px.ky;
        const float lr = CTRL_SPRINT_LOCK_R * px.kx;
        const int lit = c->stick.lock_armed || c->stick.sprint_lock;
        batch_shape(b, SHAPE_DISC, lx, ly, lr, lit ? 0xF2C14EC0u : COL_FILL);
        batch_shape(b, SHAPE_RING, lx, ly, lr, lit ? 0xF2C14EFFu : COL_EDGE);
        draw_label(b, &px, CTRL_JOY_X, CTRL_JOY_Y - CTRL_SPRINT_LOCK_DY, "LOCK", NULL, lit ? 0x000000FFu : COL_TEXT);
    }

touches:
    if (!viz || !in) return;

    /* Every tracked touch: disc + serial number, coloured by owner. */
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i) {
        const TouchPointer *p = &in->ptr[i];
        if (!p->active) continue;
        uint32_t col = 0xF26B5BC0u;                      /* unowned: red */
        if (p->serial == c->stick.owner) col = 0x7CDB7CC0u;
        else if (p->serial == c->look.owner) col = 0x5BB8F2C0u;
        else for (int k = 0; k < BTN_COUNT; ++k) if (c->btn[k].owner == p->serial) col = 0xF2C14EC0u;
        batch_shape(b, SHAPE_DISC, p->x * px.kx, p->y * px.ky, 26.0f * px.kx, col);
        char num[12];
        StrBuf s;
        sb_init(&s, num, (int)sizeof num);
        sb_u32(&s, p->serial % 1000u);
        batch_text(b, p->x * px.kx - batch_text_width(px.ts, num) * 0.5f,
                   p->y * px.ky - 3.5f * px.ts, px.ts, 0x000000FFu, num);
    }

    /* Status lines, bottom-centre. */
    char l1[48], l2[48];
    StrBuf s1, s2;
    sb_init(&s1, l1, (int)sizeof l1);
    sb_init(&s2, l2, (int)sizeof l2);
    sb_str(&s1, "TOUCH ");  sb_u32(&s1, (uint32_t)input_active_count(in));
    sb_str(&s1, " MAX ");   sb_u32(&s1, in->stats.max_active);
    sb_str(&s1, " D ");     sb_u32(&s1, in->stats.downs);
    sb_str(&s1, " U ");     sb_u32(&s1, in->stats.ups);
    sb_str(&s1, " C ");     sb_u32(&s1, in->stats.cancels);
    sb_str(&s1, " ST ");    sb_u32(&s1, in->stats.stale);
    sb_str(&s2, "MOVE ");   sb_signed(&s2, c->stick.out_x, 2); sb_char(&s2, ' '); sb_signed(&s2, c->stick.out_y, 2);
    sb_str(&s2, " LOOK ");  sb_signed(&s2, c->look_dx, 0); sb_char(&s2, ' '); sb_signed(&s2, c->look_dy, 0);

    const float lh = FONT_LINE_H * px.ts;
    const float tw = batch_text_width(px.ts, l1) > batch_text_width(px.ts, l2)
                   ? batch_text_width(px.ts, l1) : batch_text_width(px.ts, l2);
    const float x0 = ((float)w - tw) * 0.5f, y0 = (float)h * 0.62f;
    batch_rect(b, x0 - 2.0f * px.ts, y0 - 2.0f * px.ts, tw + 4.0f * px.ts, 2.0f * lh + 3.0f * px.ts, 0x101214B8u);
    batch_text(b, x0, y0, px.ts, 0xF2F2F2FFu, l1);
    batch_text(b, x0, y0 + lh, px.ts, 0xF2F2F2FFu, l2);
}
