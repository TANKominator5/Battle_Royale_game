/* Survive Royale - adaptive quality (see quality.h). */
#include "core/quality.h"

#include <string.h>

#include "config.h"

void quality_setup(Quality *q, int enabled, int res_index, int res_last, int dist_index, int dist_count, int half)
{
    memset(q, 0, sizeof *q);
    q->enabled = enabled;
    QualityLevel l = { (uint8_t)res_index, (uint8_t)dist_index, (uint8_t)half };
    q->lv[q->n++] = l;
    if (!enabled) return;
    while (l.res < res_last && q->n < Q_MAX_LEVELS) { l.res++; q->lv[q->n++] = l; }          /* lower resolution */
    while (l.dist + 1 < dist_count && q->n < Q_MAX_LEVELS) { l.dist++; q->lv[q->n++] = l; }  /* shorter view */
    if (!l.half && q->n < Q_MAX_LEVELS) { l.half = 1; q->lv[q->n++] = l; }                   /* half-rate lock */
}

void quality_restart(Quality *q, int64_t now)
{
    q->win_t0 = now;
    q->ring_head = q->ring_n = 0;
    q->ring_sum = 0;
    q->good_t0 = now;
    q->good_cpu = 0;
    q->good_frames = q->good_misses = 0;
    q->skip = QUALITY_SKIP_FRAMES;
}

static void change(Quality *q, int to, int64_t now)
{
    q->cur = to;
    q->last_change = now;
    q->changes++;
    quality_restart(q, now);
}

int quality_frame(Quality *q, int64_t now, int64_t interval_ns, int64_t cpu_ns, int64_t target_ns, int half_now)
{
    if (!q->enabled || q->n < 2) return 0;
    if (q->win_t0 == 0) { quality_restart(q, now); return 0; }
    if (q->skip > 0) { q->skip--; q->win_t0 = q->good_t0 = now; return 0; }
    if (interval_ns > QUALITY_INTERVAL_CLAMP_NS) interval_ns = QUALITY_INTERVAL_CLAMP_NS;

    /* Down: rolling mean of the last 2 s, checked every frame once 2 s have been seen. */
    if (q->ring_n == Q_RING) {                                   /* full: drop the oldest */
        q->ring_sum -= q->ring[q->ring_head];
        q->ring_head = (q->ring_head + 1) % Q_RING;
        q->ring_n--;
    }
    q->ring[(q->ring_head + q->ring_n) % Q_RING] = interval_ns;
    q->ring_n++;
    q->ring_sum += interval_ns;
    while (q->ring_n > 1 && q->ring_sum - q->ring[q->ring_head] >= QUALITY_WINDOW_NS) {   /* keep just 2 s */
        q->ring_sum -= q->ring[q->ring_head];
        q->ring_head = (q->ring_head + 1) % Q_RING;
        q->ring_n--;
    }
    if (now - q->win_t0 >= QUALITY_WINDOW_NS) {
        const int64_t avg = q->ring_sum / q->ring_n;
        q->last_avg_ms = (float)avg / 1.0e6f;
        const int64_t limit = half_now ? QUALITY_DOWN_HALF_NS : QUALITY_DOWN_FULL_NS;
        if (avg > limit && q->cur + 1 < q->n) {
            if (q->up_at && q->up_to == q->cur && now - q->up_at < QUALITY_FAIL_NS)
                q->block_until[q->cur] = now + QUALITY_BLOCK_NS;    /* that step up did not hold */
            q->up_at = 0;
            change(q, q->cur + 1, now);
            return 1;
        }
    }

    /* Up: 10 s with (almost) no misses and CPU below 60 % of the frame time. */
    if (interval_ns > target_ns * QUALITY_MISS_X100 / 100) q->good_misses++;
    q->good_cpu += cpu_ns;
    q->good_frames++;
    if (q->good_misses * 100 > q->good_frames * QUALITY_UP_MISS_PCT + 100) {   /* too many: start again */
        q->good_t0 = now;
        q->good_cpu = 0;
        q->good_frames = q->good_misses = 0;
        return 0;
    }
    if (q->cur > 0 && now - q->good_t0 >= QUALITY_UP_AFTER_NS && now - q->last_change >= QUALITY_UP_AFTER_NS &&
        now >= q->block_until[q->cur - 1] && q->good_misses * 100 <= q->good_frames * QUALITY_UP_MISS_PCT &&
        q->good_cpu / q->good_frames < target_ns * QUALITY_UP_CPU_PCT / 100) {
        q->up_at = now;
        q->up_to = q->cur - 1;
        change(q, q->cur - 1, now);
        return 1;
    }
    return 0;
}
