/*
 * Survive Royale - perf overlay (dev builds): FPS, frame ms, p99, CPU,
 * draws, tris, resolution, pacing, PSS/ZRAM/RSS, overlay's own cost.
 * Drawn in render-pixel space at an integer font scale (crisp).
 */
#ifndef SR_DEBUG_OVERLAY_H
#define SR_DEBUG_OVERLAY_H

#include <stdint.h>

#include "core/frame_stats.h"
#include "ui/batch.h"

typedef struct OverlayInfo {
    FrameSummary frame;            /* short window (OVERLAY_WINDOW_NS) */
    uint32_t     draws, tris;      /* previous frame */
    int32_t      res_w, res_h;     /* render surface */
    int          pace_half;
    int          present_time;     /* half rate uses presentation time */
    int          load_ms;
    float        period_ms;        /* vsync estimate */
    uint32_t     pss_kb, swap_kb, rss_kb;
    float        overlay_ms;       /* thread CPU of overlay + memstat, window avg */
    float        overlay_max_ms;   /* ... window max */
    float        input_ms;         /* input handlers + controls update, window avg */
    float        sim_ms;           /* fixed-step simulation (thread CPU per frame), window avg */
    float        submit_ms;        /* 3D scene draw submission (thread CPU), window avg */
    const char  *scene;            /* optional line (test scene description) */
    const char  *map_line;         /* optional line (loaded map summary) */
    const char  *extra;            /* optional line (dev readouts, e.g. the FIRE ray) */
    int          font_test;        /* dev: also draw every printable character */
} OverlayInfo;

void debug_overlay_draw(Batch *b, const OverlayInfo *info, int32_t w, int32_t h);

#endif /* SR_DEBUG_OVERLAY_H */
