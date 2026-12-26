/*
 * Survive Royale - touch controls on top of the input layer.
 *
 * Ownership: a finger is claimed at touch-down by the first thing it hits,
 * in priority order: visible buttons (with CTRL_HIT_SLACK), then the
 * fixed joystick (within CTRL_JOY_GRAB_R of its centre), then the look pad.
 * It stays with that owner until it lifts, even if it slides out of the zone.
 * Sprint lock: push the stick forward, slide onto the lock target above it
 * and release there; the stick then stays at full forward until touched again.
 *
 * Buttons react on PRESS (edge flags + masks), report held state, and can
 * also act as a look pad while held (FIRE: aim while shooting).
 * All layout is in reference units (854x480); drawing converts to render pixels.
 */
#ifndef SR_CONTROLS_H
#define SR_CONTROLS_H

#include <stdint.h>

#include "platform/input.h"
#include "ui/batch.h"

typedef enum ButtonId {
    BTN_FIRE, BTN_ADS, BTN_RELOAD, BTN_JUMP, BTN_MED,
    BTN_SLOT1, BTN_SLOT2, BTN_PICKUP, BTN_BAG, BTN_PAUSE, BTN_OPEN, BTN_CROUCH, BTN_PLAY, BTN_HELI_JUMP, BTN_CHUTE,
    BTN_RESUME, BTN_HOME, BTN_RESTART,       /* M27 pause menu and end screens */
    BTN_SETTINGS, BTN_SET_BACK, BTN_SET0, BTN_SET1, BTN_SET2, BTN_SET3, BTN_SET4, BTN_SET5, BTN_SET6,   /* M28 settings (+ SOUND M30) */
    BTN_MAP,                                 /* the minimap (opens the map) / the map's X */
    BTN_DEV_RES, BTN_DEV_PACE, BTN_DEV_LOAD, BTN_DEV_VIZ,
    BTN_COUNT
} ButtonId;

_Static_assert(BTN_COUNT <= 32, "button masks are 32-bit");

enum { BTN_SHAPE_CIRCLE = 0, BTN_SHAPE_RECT = 1 };

typedef struct UiButton {
    uint8_t  shape;
    uint8_t  look_drag;            /* finger on this button also drives look */
    uint8_t  visible;
    uint8_t  dev;                  /* dev tool (different tint) */
    uint8_t  ghost;                /* touch area only: drawn by someone else (the minimap) */
    uint8_t  glyph;                /* button icon UBI_* + 1 (0 = the text label); the value line stays under it */
    uint8_t  big_glyph;            /* the icon fills more of a round button (BAG) */
    float    x, y, w, h;           /* rect: x,y,w,h. circle: centre x,y and radius w */
    char     label[16];
    char     value[16];            /* optional second line */
    uint8_t  active;               /* highlighted (e.g. the weapon in hand) */
    uint8_t  icon;                 /* weapon silhouette index + 1 (0 = none): drawn above the value */
    uint32_t tint;                 /* fill colour (0xRRGGBBAA) instead of the default, 0 = none (CANCEL) */
    uint32_t owner;                /* touch serial, 0 = free */
    float    last_x, last_y;       /* look-drag tracking */
} UiButton;

typedef struct Joystick {
    uint32_t owner;
    float    base_x, base_y;       /* fixed (CTRL_JOY_X/Y) */
    float    knob_x, knob_y;
    float    out_x, out_y;         /* -1..1 after deadzone */
    uint8_t  sprint_lock;          /* locked: full forward, sprint speed */
    uint8_t  lock_armed;           /* finger is on the lock target (release locks) */
    uint8_t  lock_shown;           /* target visible (stick pushed forward) */
} Joystick;

typedef struct LookPad {
    uint32_t owner;
    float    last_x, last_y;
} LookPad;

typedef struct MapTouch {
    uint32_t serial;
    float x, y;
} MapTouch;

typedef struct MapGesture {
    float from_x, from_y, to_x, to_y, scale;
} MapGesture;

typedef struct Controls {
    UiButton btn[BTN_COUNT];
    Joystick stick;
    LookPad  look;
    float    look_dx, look_dy;     /* reference units moved this frame */
    uint32_t pressed_mask;         /* buttons pressed this frame */
    uint32_t released_mask;        /* buttons released this frame */
    uint32_t held_mask;            /* buttons currently held */
    uint8_t  hide_stick;           /* M20: no joystick (start screen, helicopter): touches go to look */
    /* M19: an open panel (inventory) takes the touches that land on it as taps. */
    uint8_t  panel_open;
    float    panel_x, panel_y, panel_w, panel_h;
    uint8_t  panel_tap;            /* a tap landed on the panel this frame */
    float    tap_x, tap_y;         /* reference units */
    uint8_t  map_panel;            /* fullscreen map owns taps, drags and two-finger pinches */
    uint8_t  map_dragging, map_rebase;
    MapTouch map_touch[2];
    MapGesture map_gesture;        /* scale about from_x/y and move that point to to_x/y; scale 0 = no gesture */
} Controls;

void controls_init(Controls *c, int show_dev);

/* Consumes queued touch events and updates drags. Call once per frame. */
void controls_update(Controls *c, InputState *in);

/* Drops all ownership (e.g. after input_cancel_all was processed). */
void controls_reset(Controls *c);

/* Draws into the batch in render-pixel space (w x h). viz = debug view. */
void controls_draw(const Controls *c, Batch *b, int32_t w, int32_t h, int viz, const InputState *in);

static inline int controls_pressed(const Controls *c, ButtonId id) { return (int)((c->pressed_mask >> id) & 1u); }
static inline int controls_held(const Controls *c, ButtonId id)    { return (int)((c->held_mask >> id) & 1u); }

#endif /* SR_CONTROLS_H */
