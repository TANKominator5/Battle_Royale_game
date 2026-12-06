/* Survive Royale - EGL wrapper (see egl.h). */
#include "platform/egl.h"

#include <stdint.h>
#include <string.h>

#include "config.h"
#include "platform/clock.h"
#include "platform/log.h"

const char *egl_error_str(EGLint err)
{
    switch (err) {
    case EGL_SUCCESS:             return "EGL_SUCCESS";
    case EGL_NOT_INITIALIZED:     return "EGL_NOT_INITIALIZED";
    case EGL_BAD_ACCESS:          return "EGL_BAD_ACCESS";
    case EGL_BAD_ALLOC:           return "EGL_BAD_ALLOC";
    case EGL_BAD_ATTRIBUTE:       return "EGL_BAD_ATTRIBUTE";
    case EGL_BAD_CONFIG:          return "EGL_BAD_CONFIG";
    case EGL_BAD_CONTEXT:         return "EGL_BAD_CONTEXT";
    case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
    case EGL_BAD_DISPLAY:         return "EGL_BAD_DISPLAY";
    case EGL_BAD_MATCH:           return "EGL_BAD_MATCH";
    case EGL_BAD_NATIVE_PIXMAP:   return "EGL_BAD_NATIVE_PIXMAP";
    case EGL_BAD_NATIVE_WINDOW:   return "EGL_BAD_NATIVE_WINDOW";
    case EGL_BAD_PARAMETER:       return "EGL_BAD_PARAMETER";
    case EGL_BAD_SURFACE:         return "EGL_BAD_SURFACE";
    case EGL_CONTEXT_LOST:        return "EGL_CONTEXT_LOST";
    default:                      return "EGL_?";
    }
}

/* NATIVE_WINDOW_TIMESTAMP_AUTO from system/window.h (not in the NDK):
 * restores "timestamp = queue time". */
#define SR_TIMESTAMP_AUTO ((EGLnsecsANDROID)INT64_MIN)

static void egl_reset_timestamp(EglState *e)
{
    if (e->presentation_time && e->surface != EGL_NO_SURFACE)
        e->presentation_time(e->display, e->surface, SR_TIMESTAMP_AUTO);
    e->timestamp_set = 0;
}

static EGLint cfg_attr(EGLDisplay d, EGLConfig c, EGLint attr)
{
    EGLint v = 0;
    eglGetConfigAttrib(d, c, attr, &v);
    return v;
}

/* Prefer exact RGB565 with no alpha, then 24-bit depth, then no stencil,
 * no multisampling, no caveat. eglChooseConfig sorts deeper colour first,
 * so the ranking is done here. */
static int score_config(EGLDisplay d, EGLConfig c)
{
    const EGLint r = cfg_attr(d, c, EGL_RED_SIZE), g = cfg_attr(d, c, EGL_GREEN_SIZE);
    const EGLint b = cfg_attr(d, c, EGL_BLUE_SIZE), a = cfg_attr(d, c, EGL_ALPHA_SIZE);
    const EGLint depth = cfg_attr(d, c, EGL_DEPTH_SIZE), stencil = cfg_attr(d, c, EGL_STENCIL_SIZE);
    const EGLint samples = cfg_attr(d, c, EGL_SAMPLES), caveat = cfg_attr(d, c, EGL_CONFIG_CAVEAT);

    int s = 0;
    if (r == 5 && g == 6 && b == 5 && a == 0) s += 1000;
    else if (r == 8 && g == 8 && b == 8) s += 500;
    if (depth == EGL_DEPTH_PREF) s += 200;
    else if (depth >= 16) s += 100;
    if (stencil == 0) s += 20;
    if (samples == 0) s += 40;
    if (caveat == EGL_NONE) s += 10;
    return s;
}

int egl_context_create(EglState *e)
{
    static const EGLint ctx_attribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    if (e->context != EGL_NO_CONTEXT) return 1;
    e->context = eglCreateContext(e->display, e->config, EGL_NO_CONTEXT, ctx_attribs);
    if (e->context == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext failed: %s", egl_error_str(eglGetError()));
        return 0;
    }
    LOGI("EGL context created (GLES2)");
    return 1;
}

void egl_context_destroy(EglState *e)
{
    if (e->display == EGL_NO_DISPLAY || e->context == EGL_NO_CONTEXT) return;
    eglMakeCurrent(e->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(e->display, e->context);
    e->context = EGL_NO_CONTEXT;
}

int egl_init(EglState *e)
{
    if (e->initialized) return egl_context_create(e);

    e->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (e->display == EGL_NO_DISPLAY) {
        LOGE("eglGetDisplay failed");
        return 0;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(e->display, &major, &minor)) {
        LOGE("eglInitialize failed: %s", egl_error_str(eglGetError()));
        return 0;
    }
    LOGI("EGL %d.%d vendor='%s' version='%s' apis='%s'", major, minor,
         eglQueryString(e->display, EGL_VENDOR), eglQueryString(e->display, EGL_VERSION),
         eglQueryString(e->display, EGL_CLIENT_APIS));
    const char *ext = eglQueryString(e->display, EGL_EXTENSIONS);
    log_long("EGL_EXTENSIONS:", ext);
    e->presentation_time = NULL;
    if (ext && strstr(ext, "EGL_ANDROID_presentation_time"))
        e->presentation_time = (PFNEGLPRESENTATIONTIMEANDROIDPROC)
            eglGetProcAddress("eglPresentationTimeANDROID");
    LOGI("EGL_ANDROID_presentation_time: %s", e->presentation_time ? "available" : "absent");
    e->create_sync = NULL;
    e->client_wait_sync = NULL;
    e->destroy_sync = NULL;
    if (ext && strstr(ext, "EGL_KHR_fence_sync")) {
        e->create_sync = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
        e->client_wait_sync = (PFNEGLCLIENTWAITSYNCKHRPROC)eglGetProcAddress("eglClientWaitSyncKHR");
        e->destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
    }

    static const EGLint want[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };
    EGLConfig configs[64];
    EGLint count = 0;
    if (!eglChooseConfig(e->display, want, configs, 64, &count) || count <= 0) {
        LOGE("eglChooseConfig found nothing: %s", egl_error_str(eglGetError()));
        return 0;
    }
    int best = -1, best_score = -1;
    for (EGLint i = 0; i < count; ++i) {
        const int s = score_config(e->display, configs[i]);
        if (s > best_score) { best_score = s; best = (int)i; }
    }
    e->config    = configs[best];
    e->red       = cfg_attr(e->display, e->config, EGL_RED_SIZE);
    e->green     = cfg_attr(e->display, e->config, EGL_GREEN_SIZE);
    e->blue      = cfg_attr(e->display, e->config, EGL_BLUE_SIZE);
    e->alpha     = cfg_attr(e->display, e->config, EGL_ALPHA_SIZE);
    e->depth     = cfg_attr(e->display, e->config, EGL_DEPTH_SIZE);
    e->stencil   = cfg_attr(e->display, e->config, EGL_STENCIL_SIZE);
    e->visual_id = cfg_attr(e->display, e->config, EGL_NATIVE_VISUAL_ID);
    LOGI("EGL config %d of %d: R%dG%dB%dA%d depth %d stencil %d samples %d visual %d",
         best, (int)count, e->red, e->green, e->blue, e->alpha, e->depth, e->stencil,
         cfg_attr(e->display, e->config, EGL_SAMPLES), e->visual_id);

    e->initialized = 1;
    return egl_context_create(e);
}

int egl_surface_create(EglState *e, ANativeWindow *window, int32_t w, int32_t h)
{
    if (!e->initialized || e->context == EGL_NO_CONTEXT || !window) return 0;
    if (e->surface != EGL_NO_SURFACE) egl_surface_destroy(e);

    /* Reset to native first so window_w/h report the real window size. */
    ANativeWindow_setBuffersGeometry(window, 0, 0, e->visual_id);
    e->window_w = ANativeWindow_getWidth(window);
    e->window_h = ANativeWindow_getHeight(window);
    if (w > 0 && h > 0) {
        if (ANativeWindow_setBuffersGeometry(window, w, h, e->visual_id) != 0)
            LOGW("setBuffersGeometry(%d x %d) failed; using native size", w, h);
    }

    e->last_error = EGL_SUCCESS;
    e->surface = eglCreateWindowSurface(e->display, e->config, window, NULL);
    if (e->surface == EGL_NO_SURFACE) {
        e->last_error = eglGetError();
        LOGE("eglCreateWindowSurface failed: %s", egl_error_str(e->last_error));
        return 0;
    }
    if (!eglMakeCurrent(e->display, e->surface, e->surface, e->context)) {
        e->last_error = eglGetError();
        LOGE("eglMakeCurrent failed: %s", egl_error_str(e->last_error));
        eglDestroySurface(e->display, e->surface);
        e->surface = EGL_NO_SURFACE;
        return 0;
    }
    EGLint sw = 0, sh = 0;
    eglQuerySurface(e->display, e->surface, EGL_WIDTH, &sw);
    eglQuerySurface(e->display, e->surface, EGL_HEIGHT, &sh);
    e->width = sw;
    e->height = sh;
    /* The ANativeWindow outlives EGL surfaces and keeps its timestamp. */
    egl_reset_timestamp(e);
    if (!eglSwapInterval(e->display, e->swap_interval))
        LOGW("eglSwapInterval(%d) failed: %s", e->swap_interval, egl_error_str(eglGetError()));
    return 1;
}

void egl_surface_destroy(EglState *e)
{
    if (e->display == EGL_NO_DISPLAY || e->surface == EGL_NO_SURFACE) return;
    eglMakeCurrent(e->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(e->display, e->surface);
    e->surface = EGL_NO_SURFACE;
}

EGLint egl_swap(EglState *e, int64_t present_at_ns)
{
    if (e->presentation_time) {
        if (present_at_ns > 0) {
            e->presentation_time(e->display, e->surface, (EGLnsecsANDROID)present_at_ns);
            e->timestamp_set = 1;
        } else if (e->timestamp_set) {
            egl_reset_timestamp(e);   /* the window would reuse the stale time */
        }
    }
    if (eglSwapBuffers(e->display, e->surface)) return EGL_SUCCESS;
    return eglGetError();
}

int64_t egl_gpu_finish_ns(EglState *e)
{
    if (!e->create_sync || !e->client_wait_sync || !e->destroy_sync) return -1;
    const EGLSyncKHR sync = e->create_sync(e->display, EGL_SYNC_FENCE_KHR, NULL);
    if (sync == EGL_NO_SYNC_KHR) return -1;
    const int64_t t0 = clock_now_ns();
    const EGLint r = e->client_wait_sync(e->display, sync, EGL_SYNC_FLUSH_COMMANDS_BIT_KHR,
                                         (EGLTimeKHR)200000000ull);     /* 200 ms cap */
    const int64_t t1 = clock_now_ns();
    e->destroy_sync(e->display, sync);
    return r == EGL_CONDITION_SATISFIED_KHR ? t1 - t0 : -1;
}

void egl_set_swap_interval(EglState *e, int interval)
{
    e->swap_interval = interval;
    if (e->surface == EGL_NO_SURFACE) return;
    if (!eglSwapInterval(e->display, interval))
        LOGW("eglSwapInterval(%d) failed: %s", interval, egl_error_str(eglGetError()));
}

void egl_shutdown(EglState *e)
{
    if (e->display == EGL_NO_DISPLAY) return;
    egl_surface_destroy(e);
    egl_context_destroy(e);
    eglTerminate(e->display);
    e->display = EGL_NO_DISPLAY;
    e->initialized = 0;
}
