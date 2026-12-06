/*
 * Survive Royale - EGL wrapper.
 * The context outlives window loss (TERM_WINDOW only destroys the surface);
 * the surface is recreated for a new window or a new buffer geometry.
 */
#ifndef SR_EGL_H
#define SR_EGL_H

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <android/native_window.h>
#include <stdint.h>

typedef struct EglState {
    EGLDisplay display;
    EGLConfig  config;
    EGLContext context;
    EGLSurface surface;
    EGLint     visual_id;        /* ANativeWindow format matching the config */
    EGLint     red, green, blue, alpha, depth, stencil;
    int32_t    width, height;    /* actual surface size (eglQuerySurface) */
    int32_t    window_w, window_h; /* window size before geometry override */
    int        swap_interval;    /* requested; applied after every makeCurrent */
    EGLint     last_error;       /* M29: error of the last failed surface create (EGL_CONTEXT_LOST -> rebuild) */
    int        initialized;      /* display + config chosen */
    /* EGL_ANDROID_presentation_time (NULL if absent): desired present time
     * (CLOCK_MONOTONIC ns) for the next swap; used for locked half rate.
     * STICKY on Android 5.1: the window keeps the last timestamp for every
     * later frame until it is reset to AUTO, so egl_swap() resets it as soon
     * as a frame is swapped without one (measured in M1). */
    PFNEGLPRESENTATIONTIMEANDROIDPROC presentation_time;
    int        timestamp_set;    /* a non-AUTO timestamp is active on the window */
    /* EGL_KHR_fence_sync (NULL if absent): dev GPU timing (M4). */
    PFNEGLCREATESYNCKHRPROC     create_sync;
    PFNEGLCLIENTWAITSYNCKHRPROC client_wait_sync;
    PFNEGLDESTROYSYNCKHRPROC    destroy_sync;
} EglState;

/* Display + config + context. Returns 1 on success. Safe to call again. */
int  egl_init(EglState *e);

/* (Re)creates the context only (after EGL_CONTEXT_LOST). Returns 1 on success. */
int  egl_context_create(EglState *e);
void egl_context_destroy(EglState *e);

/* Sets buffer geometry (w,h = 0,0 -> native window size), creates the surface
 * and makes it current. Returns 1 on success. */
int  egl_surface_create(EglState *e, ANativeWindow *window, int32_t w, int32_t h);
void egl_surface_destroy(EglState *e);

/* present_at_ns > 0 and presentation_time available: ask SurfaceFlinger not
 * to show this frame before that time. Returns EGL_SUCCESS or the error. */
EGLint egl_swap(EglState *e, int64_t present_at_ns);

/* Dev GPU timer: fences the commands issued so far, flushes, and blocks until
 * the GPU signals. Returns the wait in ns, or -1 if fences are unavailable.
 * Serialises CPU and GPU: measurement mode only. */
int64_t egl_gpu_finish_ns(EglState *e);

/* Applies to the current surface (and is re-applied on every surface create). */
void egl_set_swap_interval(EglState *e, int interval);

/* Everything (surface, context, display). */
void egl_shutdown(EglState *e);

const char *egl_error_str(EGLint err);

#endif /* SR_EGL_H */
