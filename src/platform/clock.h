/* Survive Royale - monotonic clock helpers (header-only). */
#ifndef SR_CLOCK_H
#define SR_CLOCK_H

#include <errno.h>
#include <stdint.h>
#include <time.h>

static inline int64_t clock_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

/* CPU time consumed by the calling thread. Unlike wall time it excludes time
 * blocked in the driver (e.g. waiting for a free window buffer). */
static inline int64_t clock_thread_cpu_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

/* Sleep until an absolute CLOCK_MONOTONIC time; returns at once if it passed. */
static inline void clock_sleep_until_ns(int64_t t_ns)
{
    struct timespec ts;
    ts.tv_sec  = (time_t)(t_ns / 1000000000LL);
    ts.tv_nsec = (long)(t_ns % 1000000000LL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}

static inline float ns_to_ms(int64_t ns) { return (float)((double)ns / 1.0e6); }

#endif /* SR_CLOCK_H */
