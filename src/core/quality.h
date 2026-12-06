/*
 * Survive Royale - adaptive quality (M28, PLAN.md 4.7).
 *
 * A ladder of levels built from the player's settings (the best they allow
 * first): render resolution steps down the RES ladder, then the view
 * distance, then the half-rate lock (if the FPS cap is 57).
 *   Down: the rolling mean frame interval of the last 2 s is above 20 ms
 *         (36 ms at half rate) -> one step down; the next 2 s start afresh.
 *   Up:   10 s with at most 2 % missed frames and CPU below 60 % of the frame time,
 *         at least 10 s after the last change; a step up that has to step
 *         down again within 10 s blocks that level for 60 s.
 * Pure logic: the app applies the level it reports.
 */
#ifndef SR_QUALITY_H
#define SR_QUALITY_H

#include <stdint.h>

#define Q_MAX_LEVELS 12
#define Q_RING       160   /* > 2 s of frames at 57 FPS */

typedef struct QualityLevel {
    uint8_t res;      /* RES ladder index */
    uint8_t dist;     /* view distance index (VIEW_DIST_OPTIONS) */
    uint8_t half;     /* locked half rate */
} QualityLevel;

typedef struct Quality {
    int          enabled;
    QualityLevel lv[Q_MAX_LEVELS];
    int          n, cur;
    /* down: rolling 2 s of frame intervals */
    int64_t      win_t0;             /* measuring since (a full 2 s is needed before a step down) */
    int64_t      ring[Q_RING];
    int          ring_head, ring_n;
    int64_t      ring_sum;
    /* up: the clean stretch since the last change */
    int64_t      good_t0, good_cpu;
    int          good_frames, good_misses;
    int64_t      last_change;
    int64_t      up_at;              /* time of the last step up (0 = none) */
    int          up_to;              /* the level it stepped up to */
    int64_t      block_until[Q_MAX_LEVELS];
    int          skip;               /* frames ignored after a change (surface recreate stall) */
    int          changes;
    float        last_avg_ms;        /* mean interval of the last completed window */
} Quality;

/* Builds the ladder. enabled = 0: one level (the settings as they are). */
void quality_setup(Quality *q, int enabled, int res_index, int res_last, int dist_index, int dist_count, int half);
/* Forget the measurements (pause, settings, resume): the next windows start now. */
void quality_restart(Quality *q, int64_t now);
/* One presented frame. Returns 1 if q->cur changed. */
int  quality_frame(Quality *q, int64_t now, int64_t interval_ns, int64_t cpu_ns, int64_t target_ns, int half_now);
static inline const QualityLevel *quality_level(const Quality *q) { return &q->lv[q->cur]; }

#endif /* SR_QUALITY_H */
