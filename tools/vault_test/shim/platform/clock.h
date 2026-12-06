/* Host shim (tools/vault_test only): the game's clock helpers on the C11 clock. */
#ifndef SR_CLOCK_H
#define SR_CLOCK_H
#include <stdint.h>
#include <time.h>
static inline int64_t clock_now_ns(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}
static inline int64_t clock_thread_cpu_ns(void) { return clock_now_ns(); }
static inline float ns_to_ms(int64_t ns) { return (float)((double)ns / 1.0e6); }
#endif
