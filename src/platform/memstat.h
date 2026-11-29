/*
 * Survive Royale - in-app memory sampling for the perf overlay (dev builds).
 *
 * PSS comes from /proc/self/smaps, which is large (hundreds of mappings) and
 * expensive for the kernel to generate. Reading it in one go would cause a
 * frame hitch, so memstat_step() reads at most MEMSTAT_CHUNK bytes per call
 * (one call per frame) and publishes the totals when a pass completes.
 * Raw open()/read() into a fixed buffer: no FILE*, no malloc.
 *
 * Note: GPU/driver memory is NOT attributed to PSS on this phone (M1), so
 * PSS is necessary but not sufficient; see PLAN.md section 3.1.
 */
#ifndef SR_MEMSTAT_H
#define SR_MEMSTAT_H

#include <stdint.h>
#include "config.h"

typedef struct MemStat {
    int      fd;                 /* smaps fd while a pass runs, else -1 */
    int64_t  next_pass_ns;       /* when to start the next pass */
    uint32_t pss_acc_kb, swap_acc_kb;
    /* published values (0 until the first pass completes) */
    uint32_t pss_kb, swap_kb, rss_kb;
    uint32_t passes;
    int      skip_line;          /* current line overflowed the carry buffer */
    int      carry_len;
    char     carry[96];
    char     chunk[MEMSTAT_CHUNK];
} MemStat;

void memstat_init(MemStat *m);
void memstat_step(MemStat *m, int64_t now_ns);   /* call once per frame */
void memstat_close(MemStat *m);

#endif /* SR_MEMSTAT_H */
