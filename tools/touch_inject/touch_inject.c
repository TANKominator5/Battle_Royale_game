/*
 * Survive Royale - multitouch injector for input tests (M3). Host test tool:
 * pushed to /data/local/tmp and run as the adb shell user (member of the
 * "input" group). Never part of the APK.
 *
 * Writes Linux multitouch protocol A reports (ABS_MT_* ... SYN_MT_REPORT,
 * SYN_REPORT) straight into the touchscreen's evdev node, so injected touches
 * go through the real kernel -> InputReader -> app path, like fingers do.
 *
 * Coordinates are generated in landscape screen space (854x480) and mapped to
 * the portrait panel (480x854): raw_x = 480 - y, raw_y = x (verified in M2).
 *
 * Usage:
 *   touch_inject <dev> cycles <n> [seed]   random 1..5 finger gestures
 *   touch_inject <dev> max <k>             hold k fingers ~1 s, then lift all
 *   touch_inject <dev> two ax0 ay0 ax1 ay1 bx0 by0 bx1 by1 total_ms b_on_ms b_off_ms
 *                                          finger A on a path for the whole gesture,
 *                                          finger B down between b_on and b_off (M19)
 */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SCREEN_W   854
#define SCREEN_H   480
#define PANEL_W    480          /* raw x range 0..480 */
#define MAX_FINGERS 10
#define FRAME_US   12000        /* ~83 Hz report rate */
#define SAFE_Y_MIN 90           /* keep clear of the dev-button row */

typedef struct Finger { int on, id; int x, y; } Finger;

static int g_fd = -1;
static unsigned g_rng = 12345u;
static int g_next_id = 1;
static unsigned long g_frames = 0, g_contacts = 0;

static unsigned rnd(void)
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return g_rng;
}
static int rnd_range(int lo, int hi) { return lo + (int)(rnd() % (unsigned)(hi - lo + 1)); }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void emit(int type, int code, int value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = (unsigned short)type;
    ev.code = (unsigned short)code;
    ev.value = value;
    if (write(g_fd, &ev, sizeof ev) != (ssize_t)sizeof ev) {
        perror("write");
        exit(2);
    }
}

static void frame(const Finger *f)
{
    int any = 0;
    for (int i = 0; i < MAX_FINGERS; ++i) {
        if (!f[i].on) continue;
        emit(EV_ABS, ABS_MT_TRACKING_ID, f[i].id);
        emit(EV_ABS, ABS_MT_POSITION_X, clampi(PANEL_W - f[i].y, 0, PANEL_W));
        emit(EV_ABS, ABS_MT_POSITION_Y, clampi(f[i].x, 0, SCREEN_W));
        emit(EV_ABS, ABS_MT_PRESSURE, 15);
        emit(EV_ABS, ABS_MT_TOUCH_MAJOR, 2);
        emit(EV_SYN, SYN_MT_REPORT, 0);
        any = 1;
    }
    if (!any) emit(EV_SYN, SYN_MT_REPORT, 0);   /* empty report = all lifted */
    emit(EV_KEY, BTN_TOUCH, any);
    emit(EV_SYN, SYN_REPORT, 0);
    g_frames++;
    usleep(FRAME_US);
}

static void place(Finger *f)
{
    f->on = 1;
    f->id = g_next_id;
    g_next_id = g_next_id % 200 + 1;
    f->x = rnd_range(20, SCREEN_W - 20);
    f->y = rnd_range(SAFE_Y_MIN, SCREEN_H - 10);
    const int edge = rnd_range(0, 99);           /* 15%: start on a screen edge */
    if (edge < 5) f->x = 0;
    else if (edge < 10) f->x = SCREEN_W - 1;
    else if (edge < 15) f->y = SCREEN_H - 1;
    g_contacts++;
}

static void run_cycles(int n)
{
    Finger f[MAX_FINGERS];
    memset(f, 0, sizeof f);
    for (int c = 0; c < n; ++c) {
        const int fast_tap = (c % 10 == 9);
        const int k = fast_tap ? 1 : rnd_range(1, 5);
        const int all_down = rnd_range(0, 99) < 25;
        for (int i = 0; i < k; ++i) {                 /* fingers land */
            place(&f[i]);
            if (!all_down) frame(f);
        }
        if (all_down) frame(f);
        const int moves = fast_tap ? 0 : rnd_range(0, 12);
        for (int m = 0; m < moves; ++m) {             /* random walk */
            for (int i = 0; i < k; ++i) {
                f[i].x = clampi(f[i].x + rnd_range(-12, 12), 0, SCREEN_W - 1);
                f[i].y = clampi(f[i].y + rnd_range(-12, 12), SAFE_Y_MIN, SCREEN_H - 1);
            }
            frame(f);
        }
        if (rnd_range(0, 99) < 30) {                  /* lift all at once */
            for (int i = 0; i < k; ++i) f[i].on = 0;
            frame(f);
        } else {                                      /* lift one by one, random order */
            int left = k;
            while (left > 0) {
                int i = rnd_range(0, k - 1);
                while (!f[i].on) i = (i + 1) % k;
                f[i].on = 0;
                --left;
                frame(f);
            }
        }
        frame(f);                                     /* gap between gestures */
        frame(f);
    }
}

static void run_max(int k)
{
    Finger f[MAX_FINGERS];
    memset(f, 0, sizeof f);
    if (k > MAX_FINGERS) k = MAX_FINGERS;
    for (int i = 0; i < k; ++i) {                     /* spread on a grid */
        f[i].on = 1;
        f[i].id = g_next_id;
        g_next_id = g_next_id % 200 + 1;
        f[i].x = 120 + (i % 5) * 150;
        f[i].y = 200 + (i / 5) * 140;
        g_contacts++;
        frame(f);
    }
    for (int t = 0; t < 80; ++t) frame(f);            /* hold ~1 s */
    for (int i = 0; i < k; ++i) f[i].on = 0;
    frame(f);
    frame(f);
}

/* M19: two fingers on scripted paths (2-touch rule checks). Finger A moves
 * from (ax0, ay0) to (ax1, ay1) over the whole gesture; finger B is down from
 * b_on to b_off ms, moving from (bx0, by0) to (bx1, by1). */
static void run_two(const int *v, int total_ms, int b_on, int b_off)
{
    Finger f[MAX_FINGERS];
    memset(f, 0, sizeof f);
    const int frames = total_ms * 1000 / FRAME_US;
    f[0].on = 1; f[0].id = g_next_id; g_next_id = g_next_id % 200 + 1; g_contacts++;
    int b_id = 0;
    for (int t = 0; t <= frames; ++t) {
        const int ms = t * FRAME_US / 1000;
        const float a = frames ? (float)t / (float)frames : 1.0f;
        f[0].x = (int)(v[0] + (v[2] - v[0]) * a);
        f[0].y = (int)(v[1] + (v[3] - v[1]) * a);
        const int b_down = ms >= b_on && ms < b_off;
        if (b_down && !f[1].on) { f[1].on = 1; f[1].id = b_id = g_next_id; g_next_id = g_next_id % 200 + 1; g_contacts++; }
        if (!b_down && f[1].on) f[1].on = 0;
        if (f[1].on) {
            const float bb = b_off > b_on ? (float)(ms - b_on) / (float)(b_off - b_on) : 1.0f;
            f[1].x = (int)(v[4] + (v[6] - v[4]) * bb);
            f[1].y = (int)(v[5] + (v[7] - v[5]) * bb);
        }
        frame(f);
    }
    (void)b_id;
    f[0].on = 0; f[1].on = 0;
    frame(f);
    frame(f);
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s <dev> cycles <n> [seed] | %s <dev> max <k>\n", argv[0], argv[0]);
        return 1;
    }
    g_fd = open(argv[1], O_WRONLY);
    if (g_fd < 0) {
        perror(argv[1]);
        return 2;
    }
    const int n = atoi(argv[3]);
    if (strcmp(argv[2], "cycles") == 0) {
        if (argc > 4) g_rng = (unsigned)strtoul(argv[4], NULL, 10) | 1u;
        run_cycles(n);
    } else if (strcmp(argv[2], "two") == 0 && argc >= 14) {
        int v[8];
        for (int i = 0; i < 8; ++i) v[i] = atoi(argv[3 + i]);
        run_two(v, atoi(argv[11]), atoi(argv[12]), atoi(argv[13]));
        printf("INJECT DONE mode=two frames=%lu contacts=%lu\n", g_frames, g_contacts);
        return 0;
    } else if (strcmp(argv[2], "max") == 0) {
        run_max(n);
    } else {
        fprintf(stderr, "unknown mode %s\n", argv[2]);
        return 1;
    }
    close(g_fd);
    printf("INJECT DONE mode=%s n=%d frames=%lu contacts=%lu\n", argv[2], n, g_frames, g_contacts);
    return 0;
}
