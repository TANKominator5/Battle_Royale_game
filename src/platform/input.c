/* Survive Royale - multitouch input layer (see input.h). */
#include "platform/input.h"

#include <string.h>

#include "platform/clock.h"
#include "platform/log.h"

void input_init(InputState *in)
{
    memset(in, 0, sizeof *in);
    in->next_serial = 1;
    in->sx = 1.0f;
    in->sy = 1.0f;
}

void input_set_screen(InputState *in, int32_t screen_w, int32_t screen_h)
{
    if (screen_w <= 0 || screen_h <= 0) return;
    in->sx = (float)DISPLAY_REF_W / (float)screen_w;
    in->sy = (float)DISPLAY_REF_H / (float)screen_h;
}

static void push_event(InputState *in, uint8_t type, int slot, int64_t t_ns)
{
    if (in->q_count >= INPUT_QUEUE_LEN) {      /* consumer stalled: drop oldest */
        in->q_head = (in->q_head + 1) % INPUT_QUEUE_LEN;
        in->q_count--;
        in->stats.dropped++;
    }
    const TouchPointer *p = &in->ptr[slot];
    TouchEvent *ev = &in->queue[(in->q_head + in->q_count) % INPUT_QUEUE_LEN];
    ev->type = type;
    ev->slot = (uint8_t)slot;
    ev->pad = 0;
    ev->serial = p->serial;
    ev->x = p->x;
    ev->y = p->y;
    ev->t_ns = t_ns;
    in->q_count++;
}

static int find_slot(const InputState *in, int32_t id)
{
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i)
        if (in->ptr[i].active && in->ptr[i].id == id) return i;
    return -1;
}

static int active_count(const InputState *in)
{
    int n = 0;
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i) n += in->ptr[i].active;
    return n;
}

static void release_slot(InputState *in, int slot, uint8_t type, int64_t t_ns)
{
    push_event(in, type, slot, t_ns);
    in->ptr[slot].active = 0;
    if (type == TOUCH_UP) in->stats.ups++;
    else in->stats.cancels++;
}

static void begin_pointer(InputState *in, int32_t id, float x, float y, int64_t t_ns)
{
    if (find_slot(in, id) >= 0) return;         /* already tracked */
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i) {
        TouchPointer *p = &in->ptr[i];
        if (p->active) continue;
        p->active = 1;
        p->id = id;
        p->serial = in->next_serial++;
        if (in->next_serial == 0) in->next_serial = 1;
        p->x = p->x0 = x;
        p->y = p->y0 = y;
        p->t_down_ns = t_ns;
        push_event(in, TOUCH_DOWN, i, t_ns);
        in->stats.downs++;
        const uint32_t n = (uint32_t)active_count(in);
        if (n > in->stats.max_active) in->stats.max_active = n;
        return;
    }
    in->stats.dropped++;                        /* more fingers than slots */
}

/* Releases tracked pointers that the event no longer lists. */
static void reconcile(InputState *in, const AInputEvent *e, int64_t t_ns)
{
    const size_t n = AMotionEvent_getPointerCount(e);
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i) {
        if (!in->ptr[i].active) continue;
        int listed = 0;
        for (size_t k = 0; k < n; ++k)
            if (AMotionEvent_getPointerId(e, k) == in->ptr[i].id) { listed = 1; break; }
        if (!listed) {
            release_slot(in, i, TOUCH_CANCEL, t_ns);
            in->stats.stale++;
        }
    }
}

static void update_positions(InputState *in, const AInputEvent *e)
{
    const size_t n = AMotionEvent_getPointerCount(e);
    for (size_t k = 0; k < n; ++k) {
        const int slot = find_slot(in, AMotionEvent_getPointerId(e, k));
        if (slot < 0) continue;
        in->ptr[slot].x = AMotionEvent_getX(e, k) * in->sx;
        in->ptr[slot].y = AMotionEvent_getY(e, k) * in->sy;
    }
}

int32_t input_on_motion(InputState *in, const AInputEvent *e)
{
    const int64_t c0 = clock_thread_cpu_ns();
    const int64_t t = clock_now_ns();
    const int32_t action = AMotionEvent_getAction(e);
    const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    const size_t index = (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                                  >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    in->stats.motion_events++;

    switch (masked) {
    case AMOTION_EVENT_ACTION_DOWN:
        /* First finger of a new gesture: anything still tracked is stale. */
        for (int i = 0; i < INPUT_MAX_POINTERS; ++i)
            if (in->ptr[i].active) { release_slot(in, i, TOUCH_CANCEL, t); in->stats.stale++; }
        begin_pointer(in, AMotionEvent_getPointerId(e, 0),
                      AMotionEvent_getX(e, 0) * in->sx, AMotionEvent_getY(e, 0) * in->sy, t);
        break;
    case AMOTION_EVENT_ACTION_POINTER_DOWN:
        reconcile(in, e, t);
        update_positions(in, e);
        begin_pointer(in, AMotionEvent_getPointerId(e, index),
                      AMotionEvent_getX(e, index) * in->sx, AMotionEvent_getY(e, index) * in->sy, t);
        break;
    case AMOTION_EVENT_ACTION_MOVE:
        reconcile(in, e, t);
        update_positions(in, e);
        break;
    case AMOTION_EVENT_ACTION_POINTER_UP:
    case AMOTION_EVENT_ACTION_UP: {
        reconcile(in, e, t);
        update_positions(in, e);                /* final position of the lifting finger */
        const int slot = find_slot(in, AMotionEvent_getPointerId(e, masked == AMOTION_EVENT_ACTION_UP ? 0 : index));
        if (slot >= 0) release_slot(in, slot, TOUCH_UP, t);
        if (masked == AMOTION_EVENT_ACTION_UP) {   /* last finger: nothing may remain */
            for (int i = 0; i < INPUT_MAX_POINTERS; ++i)
                if (in->ptr[i].active) { release_slot(in, i, TOUCH_CANCEL, t); in->stats.stale++; }
        }
        break;
    }
    case AMOTION_EVENT_ACTION_CANCEL:
        input_cancel_all(in, t);
        break;
    default:                                    /* OUTSIDE, HOVER, SCROLL: ignore */
        break;
    }
    in->cpu_ns += clock_thread_cpu_ns() - c0;
    return 1;
}

void input_cancel_all(InputState *in, int64_t now_ns)
{
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i)
        if (in->ptr[i].active) release_slot(in, i, TOUCH_CANCEL, now_ns);
}

int input_pop(InputState *in, TouchEvent *out)
{
    if (in->q_count == 0) return 0;
    *out = in->queue[in->q_head];
    in->q_head = (in->q_head + 1) % INPUT_QUEUE_LEN;
    in->q_count--;
    return 1;
}

const TouchPointer *input_find(const InputState *in, uint32_t serial)
{
    if (serial == 0) return NULL;
    for (int i = 0; i < INPUT_MAX_POINTERS; ++i)
        if (in->ptr[i].active && in->ptr[i].serial == serial) return &in->ptr[i];
    return NULL;
}

int input_active_count(const InputState *in) { return active_count(in); }

int64_t input_take_cpu_ns(InputState *in)
{
    const int64_t v = in->cpu_ns;
    in->cpu_ns = 0;
    return v;
}
