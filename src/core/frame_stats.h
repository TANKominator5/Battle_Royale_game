/*
 * Survive Royale - frame-interval statistics over a rolling log window.
 * Fixed-size histogram: no allocation, no sorting; percentiles at
 * PERF_HIST_BIN_US resolution.
 *
 * Per frame three costs are tracked:
 *   cpu  - game-thread CPU time for the whole frame (CLOCK_THREAD_CPUTIME_ID);
 *          this is the number budgets are checked against.
 *   prep - wall time from frame start to eglSwapBuffers. On Mali the wait for
 *          a free window buffer happens inside the first GL call, so prep
 *          includes vsync back-pressure and is NOT a CPU cost.
 *   swap - wall time inside eglSwapBuffers.
 */
#ifndef SR_FRAME_STATS_H
#define SR_FRAME_STATS_H

#include <stdint.h>
#include "config.h"

typedef struct FrameStats {
    int64_t  period_ns;             /* window length (set by frame_stats_init) */
    int64_t  window_start_ns;
    int64_t  last_swap_ns;          /* 0 = no previous frame since reset */
    uint32_t frames;                /* intervals recorded this window */
    uint32_t samples;               /* frames recorded (costs), >= frames */
    uint32_t missed;
    int64_t  interval_sum_ns, interval_max_ns;
    int64_t  cpu_sum_ns, cpu_max_ns;
    int64_t  prep_sum_ns, prep_max_ns;
    int64_t  swap_sum_ns, swap_max_ns;
    uint32_t hist[PERF_HIST_BINS];
} FrameStats;

typedef struct FrameSummary {
    uint32_t frames, missed;
    float    seconds, fps;
    float    mean_ms, p50_ms, p99_ms, max_ms;
    float    cpu_avg_ms, cpu_max_ms;
    float    prep_avg_ms, prep_max_ms;
    float    swap_avg_ms, swap_max_ms;
} FrameSummary;

/* Sets the window length and resets. */
void frame_stats_init(FrameStats *s, int64_t period_ns, int64_t now_ns);

/* Forget everything, including the previous swap time (use after pauses). */
void frame_stats_reset(FrameStats *s, int64_t now_ns);

/* Start a new log window but keep the previous swap time (continuous run). */
void frame_stats_new_window(FrameStats *s, int64_t now_ns);

/* swap_done_ns: time eglSwapBuffers returned. Intervals above
 * miss_threshold_ns count as missed vsyncs. */
void frame_stats_add(FrameStats *s, int64_t swap_done_ns, int64_t cpu_ns,
                     int64_t prep_ns, int64_t swap_ns, int64_t miss_threshold_ns);

int  frame_stats_window_done(const FrameStats *s, int64_t now_ns);
void frame_stats_summarize(const FrameStats *s, int64_t now_ns, FrameSummary *out);

#endif /* SR_FRAME_STATS_H */
