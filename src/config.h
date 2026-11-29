/*
 * Survive Royale - every tunable lives here (PLAN.md section 2.6).
 * Later milestones add their groups (quality, memory, world, camera, player,
 * drop, match, AI, controls) to this one file. Never scatter magic numbers.
 */
#ifndef SR_CONFIG_H
#define SR_CONFIG_H

/* ---- Identity ---------------------------------------------------------- */
#define GAME_NAME     "Survive Royale"
#define GAME_VERSION  "0.0.1-m2"
#define LOG_TAG       "SurviveRoyale"
#define PERF_TAG      "SRPerf"          /* periodic frame statistics */

/* ---- Build ------------------------------------------------------------- */
#ifndef SR_RELEASE
#define SR_RELEASE 0                    /* set by jni/Android.mk */
#endif
#if SR_RELEASE
#define BUILD_TYPE_STR "release"
#define SR_DEV_TOOLS   0                /* debug props, tap toggles, CPU load */
#else
#define BUILD_TYPE_STR "dev"
#define SR_DEV_TOOLS   1
#endif
#ifndef FEATURE_PERF_OVERLAY
#define FEATURE_PERF_OVERLAY SR_DEV_TOOLS   /* on-screen perf overlay */
#endif

/* ---- Memory: dynamic GPU buffers ---------------------------------------- */
#define DYN_RING                 3      /* dynamic VBOs rotated per frame */
#define BATCH_MAX_QUADS          1024   /* UI quads per frame (48 KB per ring VBO) */

/* ---- Display / render target ------------------------------------------- */
/* Physical panel 480x854 @ 57.0 Hz, used in landscape = 854x480 (M0). The game
 * renders into a smaller buffer via ANativeWindow_setBuffersGeometry and the
 * display hardware scales it up. Ladder entry 0 (native) is a test option. */
#define DISPLAY_REF_W            854    /* reference units for UI/touch */
#define DISPLAY_REF_H            480
#define RES_LADDER_COUNT         5
#define RES_LADDER_INIT          { {854, 480}, {640, 360}, {569, 320}, {480, 270}, {427, 240} }
#define RES_DEFAULT_INDEX        1      /* 640x360 */
#define EGL_DEPTH_PREF           24     /* OES_depth24 present; 16 would be ~1.9 m at 250 m */
#define RES_MIN_DIM              64
#define RES_MAX_DIM              2048

/* ---- Frame pacing / simulation ----------------------------------------- */
#define SIM_HZ                   60
#define SIM_DT_NS                (1000000000LL / SIM_HZ)
#define SIM_MAX_STEPS            4      /* per rendered frame; backlog dropped beyond */
#define DT_CLAMP_NS              250000000LL
#define VSYNC_PERIOD_NS_DEFAULT  17415000LL   /* measured 57.42 Hz (M1; HWC reports nominal 17.544) */
#define VSYNC_PERIOD_MIN_NS      14000000LL   /* sanity window for the estimate */
#define VSYNC_PERIOD_MAX_NS      20000000LL
#define SWAP_INTERVAL_DEFAULT    1
#define PACE_HALF_DEFAULT        0      /* 0 = full rate (57), 1 = locked half (28.5) */
#define MISS_FACTOR_X100         150    /* interval > 1.5 x target = missed vsync */

/* ---- Perf statistics ---------------------------------------------------- */
#define PERF_LOG_PERIOD_NS       5000000000LL
#define PERF_HIST_BIN_US         250    /* frame-interval histogram resolution */
#define PERF_HIST_BINS           400    /* 0..100 ms; last bin = overflow */
#define OVERLAY_WINDOW_NS        500000000LL  /* overlay numbers refresh */
#define MEMSTAT_PERIOD_NS        5000000000LL /* PSS pass every 5 s */
#define MEMSTAT_CHUNK            4096   /* smaps bytes read per frame */
#define GL_ERROR_CHECK_NS        1000000000LL /* dev: glGetError poll period */

/* ---- Dev tools (SR_DEV_TOOLS only) -------------------------------------- */
#define DEVPROP_POLL_NS          1000000000LL /* adb shell setprop debug.sr.* */
#define DEV_LOAD_STEPS_MS        { 0, 10, 20 } /* CPU busy-load cycled by middle tap */
#define DEV_LOAD_STEP_COUNT      3

/* ---- M1/M2 test scene (fog sky, grass band, moving pacing bar) ---------- */
#define M1_BAR_SPEED             0.5f   /* screen widths per second */
#define M1_BAR_WIDTH_FRAC        0.04f  /* bounce margin (fraction of width) */
#define M1_BAR_WIDTH_PX          6      /* drawn width in render pixels */
#define M1_HORIZON_FRAC          0.45f  /* from the top */

#endif /* SR_CONFIG_H */
