/*
 * Survive Royale - M0 "hello" NativeActivity.
 *
 * Logs build + device facts and every lifecycle command, logs touch/back
 * input, and paints the window once per INIT_WINDOW with a CPU fill
 * (sky over grass) so a successful launch is visible on the phone.
 * M1 replaces the CPU fill with EGL + GLES2 (a window locked by the CPU
 * cannot also be an EGL surface, so this path goes away entirely).
 *
 * Note: the process can outlive the activity, so android_main() may run
 * again in the same process. Keep all state inside AppState, never in
 * file-scope globals that assume a fresh process.
 */
#include <android_native_app_glue.h>
#include <android/configuration.h>
#include <android/native_window.h>
#include <sys/system_properties.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "platform/log.h"

typedef struct AppState {
    double t_start_ms;      /* android_main entry */
    int    has_window;
    int    has_focus;
    int    resumed;
    int    paints;
} AppState;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

/* ---- Startup facts ------------------------------------------------------ */

static void log_prop(const char *key)
{
    char value[PROP_VALUE_MAX];
    value[0] = '\0';
    __system_property_get(key, value);
    LOGI("prop %-28s = %s", key, value);
}

static void log_build_info(void)
{
    LOGI("hello from %s %s (%s build)", GAME_NAME, GAME_VERSION, BUILD_TYPE_STR);
    LOGI("compiled %s %s with clang %s", __DATE__, __TIME__, __clang_version__);
#if defined(__ARM_ARCH)
#if defined(__ARM_NEON)
    const int neon = 1;
#else
    const int neon = 0;
#endif
#if defined(__thumb__)
    const char *isa = "thumb2";
#else
    const char *isa = "arm";
#endif
    LOGI("target armv%d %s, neon=%d, __ARM_FP=0x%x", __ARM_ARCH, isa, neon, (unsigned)__ARM_FP);
#endif
}

static void log_cpuinfo(void)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) {
        LOGW("cpuinfo: cannot open /proc/cpuinfo");
        return;
    }
    /* One line per key: the kernel repeats Features/CPU part for every core. */
    static const char *const keys[] = { "Features", "CPU part", "Hardware" };
    int logged[3] = { 0, 0, 0 };
    char line[512];
    while (fgets(line, sizeof line, f)) {
        for (int k = 0; k < 3; ++k) {
            if (!logged[k] && strncmp(line, keys[k], strlen(keys[k])) == 0) {
                size_t n = strlen(line);
                if (n > 0 && line[n - 1] == '\n') line[n - 1] = '\0';
                LOGI("cpuinfo %s", line);
                logged[k] = 1;
            }
        }
    }
    fclose(f);
    LOGI("cpus configured=%ld online=%ld",
         sysconf(_SC_NPROCESSORS_CONF), sysconf(_SC_NPROCESSORS_ONLN));
}

static void log_self_memory(const char *when)
{
    /* /proc/self/statm: size resident shared text lib data dt (pages). Cheap. */
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return;
    long size = 0, resident = 0, shared = 0;
    if (fscanf(f, "%ld %ld %ld", &size, &resident, &shared) == 3) {
        long kb = sysconf(_SC_PAGESIZE) / 1024;
        LOGI("mem[%s] vsz=%ld KB rss=%ld KB shared=%ld KB",
             when, size * kb, resident * kb, shared * kb);
    }
    fclose(f);
}

static void log_startup_facts(struct android_app *app)
{
    log_build_info();
    log_prop("ro.product.manufacturer");
    log_prop("ro.product.model");
    log_prop("ro.board.platform");
    log_prop("ro.build.version.release");
    log_prop("ro.build.version.sdk");
    log_prop("ro.product.cpu.abilist");
    log_prop("ro.opengles.version");
    log_prop("ro.sf.lcd_density");
    log_prop("ro.config.low_ram");
    log_cpuinfo();
    LOGI("activity sdkVersion=%d internalDataPath=%s assetManager=%s",
         app->activity->sdkVersion,
         app->activity->internalDataPath ? app->activity->internalDataPath : "(null)",
         app->activity->assetManager ? "ok" : "MISSING");
    log_self_memory("start");
}

/* ---- Window paint (CPU, M0 only) ---------------------------------------- */

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define RGBX8888(r, g, b) ((uint32_t)(0xFF000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r)))

static void paint_window(AppState *s, struct android_app *app)
{
    ANativeWindow *w = app->window;
    if (!w) return;

    const double t0 = now_ms();
    if (ANativeWindow_setBuffersGeometry(w, 0, 0, WINDOW_FORMAT_RGB_565) != 0)
        LOGW("setBuffersGeometry(RGB_565) failed; painting in native format");

    ANativeWindow_Buffer buf;
    if (ANativeWindow_lock(w, &buf, NULL) != 0) {
        LOGW("ANativeWindow_lock failed");
        return;
    }

    /* Palette from the style bible: sky #7FA0BF over grass #6F7B3F. */
    const int32_t horizon = (buf.height * 45) / 100;
    if (buf.format == WINDOW_FORMAT_RGB_565) {
        const uint16_t sky = RGB565(0x7F, 0xA0, 0xBF), grass = RGB565(0x6F, 0x7B, 0x3F);
        for (int32_t y = 0; y < buf.height; ++y) {
            uint16_t *row = (uint16_t *)buf.bits + (size_t)y * (size_t)buf.stride;
            const uint16_t c = (y < horizon) ? sky : grass;
            for (int32_t x = 0; x < buf.width; ++x) row[x] = c;
        }
    } else {
        const uint32_t sky = RGBX8888(0x7F, 0xA0, 0xBF), grass = RGBX8888(0x6F, 0x7B, 0x3F);
        for (int32_t y = 0; y < buf.height; ++y) {
            uint32_t *row = (uint32_t *)buf.bits + (size_t)y * (size_t)buf.stride;
            const uint32_t c = (y < horizon) ? sky : grass;
            for (int32_t x = 0; x < buf.width; ++x) row[x] = c;
        }
    }
    ANativeWindow_unlockAndPost(w);

    s->paints++;
    LOGI("paint #%d: window %dx%d, buffer %dx%d stride %d format %d, %.2f ms",
         s->paints, ANativeWindow_getWidth(w), ANativeWindow_getHeight(w),
         buf.width, buf.height, buf.stride, buf.format, now_ms() - t0);
    if (s->paints == 1)
        LOGI("first paint at %.1f ms after android_main", now_ms() - s->t_start_ms);
}

/* ---- Lifecycle ----------------------------------------------------------- */

static const char *cmd_name(int32_t cmd)
{
    switch (cmd) {
    case APP_CMD_INPUT_CHANGED:         return "INPUT_CHANGED";
    case APP_CMD_INIT_WINDOW:           return "INIT_WINDOW";
    case APP_CMD_TERM_WINDOW:           return "TERM_WINDOW";
    case APP_CMD_WINDOW_RESIZED:        return "WINDOW_RESIZED";
    case APP_CMD_WINDOW_REDRAW_NEEDED:  return "WINDOW_REDRAW_NEEDED";
    case APP_CMD_CONTENT_RECT_CHANGED:  return "CONTENT_RECT_CHANGED";
    case APP_CMD_GAINED_FOCUS:          return "GAINED_FOCUS";
    case APP_CMD_LOST_FOCUS:            return "LOST_FOCUS";
    case APP_CMD_CONFIG_CHANGED:        return "CONFIG_CHANGED";
    case APP_CMD_LOW_MEMORY:            return "LOW_MEMORY";
    case APP_CMD_START:                 return "START";
    case APP_CMD_RESUME:                return "RESUME";
    case APP_CMD_SAVE_STATE:            return "SAVE_STATE";
    case APP_CMD_PAUSE:                 return "PAUSE";
    case APP_CMD_STOP:                  return "STOP";
    case APP_CMD_DESTROY:               return "DESTROY";
    default:                            return "UNKNOWN";
    }
}

static void on_app_cmd(struct android_app *app, int32_t cmd)
{
    AppState *s = (AppState *)app->userData;
    LOGI("cmd %s (t=%.1f ms)", cmd_name(cmd), now_ms() - s->t_start_ms);

    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        s->has_window = 1;
        paint_window(s, app);
        break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_WINDOW_REDRAW_NEEDED:
        if (s->has_window) paint_window(s, app);
        break;
    case APP_CMD_TERM_WINDOW:
        s->has_window = 0;
        break;
    case APP_CMD_GAINED_FOCUS:
        s->has_focus = 1;
        break;
    case APP_CMD_LOST_FOCUS:
        s->has_focus = 0;
        break;
    case APP_CMD_RESUME:
        s->resumed = 1;
        log_self_memory("resume");
        break;
    case APP_CMD_PAUSE:
        s->resumed = 0;
        break;
    case APP_CMD_CONFIG_CHANGED:
        LOGI("config: orientation=%d (1=port 2=land)", AConfiguration_getOrientation(app->config));
        break;
    case APP_CMD_LOW_MEMORY:
        LOGW("system reports LOW_MEMORY");
        log_self_memory("low_memory");
        break;
    default:
        break;
    }
}

/* ---- Input --------------------------------------------------------------- */

static int32_t on_input_event(struct android_app *app, AInputEvent *e)
{
    (void)app;
    const int32_t type = AInputEvent_getType(e);

    if (type == AINPUT_EVENT_TYPE_KEY) {
        if (AKeyEvent_getKeyCode(e) == AKEYCODE_BACK &&
            AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP)
            LOGI("back pressed: M0 lets the system finish the activity");
        return 0; /* unhandled: system default (back = finish in M0) */
    }

    if (type == AINPUT_EVENT_TYPE_MOTION) {
        const int32_t action = AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
        if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            const size_t n = AMotionEvent_getPointerCount(e);
            LOGI("touch down: %u pointer(s), first at (%.0f, %.0f)",
                 (unsigned)n, AMotionEvent_getX(e, 0), AMotionEvent_getY(e, 0));
        }
        return 1;
    }
    return 0;
}

/* ---- Entry ----------------------------------------------------------------- */

void android_main(struct android_app *app)
{
    AppState state;
    memset(&state, 0, sizeof state);
    state.t_start_ms = now_ms();

    app->userData     = &state;
    app->onAppCmd     = on_app_cmd;
    app->onInputEvent = on_input_event;

    log_startup_facts(app);

    /* M0 has nothing to animate, so block until an event arrives. */
    while (!app->destroyRequested) {
        struct android_poll_source *source = NULL;
        const int ident = ALooper_pollOnce(-1, NULL, NULL, (void **)&source);
        if (ident == ALOOPER_POLL_ERROR) {
            LOGE("ALooper_pollOnce error; finishing activity");
            ANativeActivity_finish(app->activity);
            break;
        }
        if (source) source->process(app, source);
    }

    log_self_memory("exit");
    LOGI("android_main exit after %.1f ms", now_ms() - state.t_start_ms);
}
