/* Survive Royale - frame statistics (see frame_stats.h). */
#include "core/frame_stats.h"

#include <string.h>

void frame_stats_new_window(FrameStats *s, int64_t now_ns)
{
    const int64_t last = s->last_swap_ns, period = s->period_ns;
    memset(s, 0, sizeof *s);
    s->period_ns = period;
    s->window_start_ns = now_ns;
    s->last_swap_ns = last;
}

void frame_stats_init(FrameStats *s, int64_t period_ns, int64_t now_ns)
{
    s->period_ns = period_ns;
    frame_stats_reset(s, now_ns);
}

void frame_stats_reset(FrameStats *s, int64_t now_ns)
{
    frame_stats_new_window(s, now_ns);
    s->last_swap_ns = 0;
}

void frame_stats_add(FrameStats *s, int64_t swap_done_ns, int64_t cpu_ns,
                     int64_t prep_ns, int64_t swap_ns, int64_t miss_threshold_ns)
{
    s->samples++;
    s->cpu_sum_ns += cpu_ns;
    if (cpu_ns > s->cpu_max_ns) s->cpu_max_ns = cpu_ns;
    s->prep_sum_ns += prep_ns;
    if (prep_ns > s->prep_max_ns) s->prep_max_ns = prep_ns;
    s->swap_sum_ns += swap_ns;
    if (swap_ns > s->swap_max_ns) s->swap_max_ns = swap_ns;

    if (s->last_swap_ns != 0) {
        const int64_t interval = swap_done_ns - s->last_swap_ns;
        s->frames++;
        s->interval_sum_ns += interval;
        if (interval > s->interval_max_ns) s->interval_max_ns = interval;
        if (interval > miss_threshold_ns) s->missed++;
        int64_t bin = interval / (PERF_HIST_BIN_US * 1000LL);
        if (bin < 0) bin = 0;
        if (bin >= PERF_HIST_BINS) bin = PERF_HIST_BINS - 1;
        s->hist[bin]++;
    }
    s->last_swap_ns = swap_done_ns;
}

int frame_stats_window_done(const FrameStats *s, int64_t now_ns)
{
    return (now_ns - s->window_start_ns) >= s->period_ns;
}

static float hist_percentile_ms(const FrameStats *s, uint32_t pct)
{
    if (s->frames == 0) return 0.0f;
    /* rank = ceil(frames * pct / 100), at least 1 */
    uint32_t rank = (uint32_t)(((uint64_t)s->frames * pct + 99u) / 100u);
    if (rank == 0) rank = 1;
    uint32_t cum = 0;
    for (int i = 0; i < PERF_HIST_BINS; ++i) {
        cum += s->hist[i];
        if (cum >= rank) return ((float)i + 0.5f) * (float)PERF_HIST_BIN_US / 1000.0f;
    }
    return (float)PERF_HIST_BINS * (float)PERF_HIST_BIN_US / 1000.0f;
}

void frame_stats_summarize(const FrameStats *s, int64_t now_ns, FrameSummary *o)
{
    memset(o, 0, sizeof *o);
    o->frames  = s->frames;
    o->missed  = s->missed;
    o->seconds = (float)((double)(now_ns - s->window_start_ns) / 1.0e9);
    if (s->frames > 0) {
        o->mean_ms = (float)((double)s->interval_sum_ns / s->frames / 1.0e6);
        o->fps     = o->mean_ms > 0.0f ? 1000.0f / o->mean_ms : 0.0f;
        o->p50_ms  = hist_percentile_ms(s, 50);
        o->p99_ms  = hist_percentile_ms(s, 99);
        o->max_ms  = (float)((double)s->interval_max_ns / 1.0e6);
    }
    if (s->samples > 0) {
        o->cpu_avg_ms  = (float)((double)s->cpu_sum_ns / s->samples / 1.0e6);
        o->prep_avg_ms = (float)((double)s->prep_sum_ns / s->samples / 1.0e6);
        o->swap_avg_ms = (float)((double)s->swap_sum_ns / s->samples / 1.0e6);
    }
    o->cpu_max_ms  = (float)((double)s->cpu_max_ns / 1.0e6);
    o->prep_max_ms = (float)((double)s->prep_max_ns / 1.0e6);
    o->swap_max_ms = (float)((double)s->swap_max_ns / 1.0e6);
}
