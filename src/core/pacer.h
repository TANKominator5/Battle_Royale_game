/*
 * Survive Royale - frame pacing (PLAN.md section 2.4).
 *
 * FULL: eglSwapInterval(1); the display (57 Hz) paces us through buffer
 *       back-pressure. Nothing to do here.
 * HALF: locked 28.5 FPS. Android clamps the swap interval to 1, so:
 *   - the pacer sleeps before each frame until (previous start + 2P), which
 *     keeps the queue shallow (low latency), and
 *   - when EGL_ANDROID_presentation_time is available, every frame carries a
 *     desired present time 2P after the previous one, so SurfaceFlinger shows
 *     frames on every other vsync even if the frame start jitters.
 * P = vsync period estimate. Late frames resynchronise instead of catching up.
 */
#ifndef SR_PACER_H
#define SR_PACER_H

#include <stdint.h>

enum { PACE_FULL = 0, PACE_HALF = 1 };

typedef struct Pacer {
    int     mode;
    int     use_present_time; /* HALF: tag frames with a desired present time */
    int64_t period_ns;        /* vsync period estimate */
    int64_t next_start_ns;    /* HALF: earliest start of the next frame (0 = none) */
    int64_t present_ns;       /* HALF: desired present time of the last frame (0 = none) */
} Pacer;

void    pacer_init(Pacer *p, int mode, int64_t period_ns);
void    pacer_set_mode(Pacer *p, int mode);
void    pacer_resync(Pacer *p);                  /* after pauses / mode changes */

/* Called at frame start; sleeps in HALF mode. Returns the frame start time. */
int64_t pacer_wait(Pacer *p);

/* Called just before the swap: desired present time for this frame, or 0. */
int64_t pacer_present_time(Pacer *p, int64_t now_ns);

/* Called after the swap returned. */
void    pacer_frame_done(Pacer *p, int64_t frame_start_ns, int64_t now_ns);

/* Target frame interval for the current mode (P or 2P). */
int64_t pacer_target_ns(const Pacer *p);

/* Feed a measured mean interval from an unloaded FULL-rate window. Returns 1
 * if the estimate changed noticeably (> 0.05 ms). */
int     pacer_update_period(Pacer *p, int64_t measured_ns);

const char *pacer_mode_str(int mode);

#endif /* SR_PACER_H */
