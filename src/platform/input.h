/*
 * Survive Royale - multitouch input layer.
 *
 * Android motion events are folded into a fixed pointer table (no heap):
 *   - DOWN / UP / CANCEL are queued in order (so a tap that starts and ends
 *     between two frames is still seen as press + release);
 *   - MOVE only updates positions (consumers read current positions).
 * Every touch gets a unique `serial`, so owners can tell a new touch apart
 * from an old one that reused the same slot or Android pointer id.
 *
 * No stuck pointers:
 *   - every motion event lists ALL pointers currently down; any tracked
 *     pointer missing from it is released as CANCEL ("stale");
 *   - ACTION_CANCEL and focus/window loss cancel everything.
 *
 * Coordinates are converted to reference units (DISPLAY_REF_W x _H, origin
 * top-left). Touch arrives in screen pixels whatever the render-buffer size (M1).
 */
#ifndef SR_INPUT_H
#define SR_INPUT_H

#include <android/input.h>
#include <stdint.h>

#include "config.h"

enum { TOUCH_DOWN = 1, TOUCH_UP = 2, TOUCH_CANCEL = 3 };

typedef struct TouchEvent {
    uint8_t  type;
    uint8_t  slot;
    uint16_t pad;
    uint32_t serial;
    float    x, y;                 /* reference units */
    int64_t  t_ns;
} TouchEvent;

typedef struct TouchPointer {
    uint8_t  active;
    int32_t  id;                   /* Android pointer id */
    uint32_t serial;
    float    x, y;                 /* current, reference units */
    float    x0, y0;               /* at touch-down */
    int64_t  t_down_ns;
} TouchPointer;

typedef struct InputStats {
    uint32_t motion_events;
    uint32_t downs, ups, cancels;
    uint32_t stale;                /* released because Android stopped listing them */
    uint32_t dropped;              /* no free slot / queue full */
    uint32_t max_active;
} InputStats;

typedef struct InputState {
    TouchPointer ptr[INPUT_MAX_POINTERS];
    TouchEvent   queue[INPUT_QUEUE_LEN];
    uint32_t     q_head, q_count;
    uint32_t     next_serial;
    float        sx, sy;           /* screen px -> reference units */
    InputStats   stats;
    int64_t      cpu_ns;           /* handler CPU time since last take */
} InputState;

void input_init(InputState *in);

/* Window size in screen pixels (before any buffer-geometry override). */
void input_set_screen(InputState *in, int32_t screen_w, int32_t screen_h);

/* Feed one AInputEvent of type MOTION. Returns 1 if consumed. */
int32_t input_on_motion(InputState *in, const AInputEvent *e);

/* Release every active pointer as CANCEL (focus loss, pause, window loss). */
void input_cancel_all(InputState *in, int64_t now_ns);

/* Pops the oldest queued event; returns 0 when the queue is empty. */
int  input_pop(InputState *in, TouchEvent *out);

/* Current pointer for a serial, or NULL if that touch has ended. */
const TouchPointer *input_find(const InputState *in, uint32_t serial);

int  input_active_count(const InputState *in);

/* Returns and resets the CPU time spent in input handlers. */
int64_t input_take_cpu_ns(InputState *in);

#endif /* SR_INPUT_H */
