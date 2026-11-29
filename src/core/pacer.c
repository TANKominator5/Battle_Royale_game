/* Survive Royale - frame pacing (see pacer.h). */
#include "core/pacer.h"

#include "config.h"
#include "platform/clock.h"

void pacer_init(Pacer *p, int mode, int64_t period_ns)
{
    p->mode = mode;
    p->use_present_time = 1;
    p->period_ns = period_ns;
    p->next_start_ns = 0;
    p->present_ns = 0;
}

void pacer_resync(Pacer *p)
{
    p->next_start_ns = 0;
    p->present_ns = 0;
}

void pacer_set_mode(Pacer *p, int mode)
{
    p->mode = mode;
    pacer_resync(p);
}

int64_t pacer_target_ns(const Pacer *p)
{
    return p->mode == PACE_HALF ? 2 * p->period_ns : p->period_ns;
}

int64_t pacer_wait(Pacer *p)
{
    if (p->mode == PACE_HALF && p->next_start_ns != 0) {
        const int64_t now = clock_now_ns();
        if (now < p->next_start_ns) clock_sleep_until_ns(p->next_start_ns);
    }
    return clock_now_ns();
}

int64_t pacer_present_time(Pacer *p, int64_t now_ns)
{
    if (p->mode != PACE_HALF || !p->use_present_time) return 0;
    int64_t t = p->present_ns != 0 ? p->present_ns + 2 * p->period_ns : now_ns + p->period_ns;
    if (t < now_ns + p->period_ns / 2) t = now_ns + p->period_ns;   /* late: resync */
    p->present_ns = t;
    return t;
}

void pacer_frame_done(Pacer *p, int64_t frame_start_ns, int64_t now_ns)
{
    if (p->mode != PACE_HALF) return;
    int64_t next = (p->next_start_ns != 0 ? p->next_start_ns : frame_start_ns) + 2 * p->period_ns;
    /* Late by more than half a period: drop the old phase and restart from now. */
    if (now_ns > next + p->period_ns / 2) next = now_ns;
    p->next_start_ns = next;
}

int pacer_update_period(Pacer *p, int64_t measured_ns)
{
    if (measured_ns < VSYNC_PERIOD_MIN_NS || measured_ns > VSYNC_PERIOD_MAX_NS) return 0;
    const int64_t diff = measured_ns > p->period_ns ? measured_ns - p->period_ns
                                                    : p->period_ns - measured_ns;
    p->period_ns = measured_ns;
    return diff > 50000;
}

const char *pacer_mode_str(int mode) { return mode == PACE_HALF ? "half" : "full"; }
