/*
 * Survive Royale - NativeActivity entry, lifecycle and main loop.
 *
 * Loop: drain events -> (if active) pacer wait -> fixed 60 Hz sim steps
 * (accumulator, max SIM_MAX_STEPS) -> render interpolated -> overlay (dev) ->
 * discard depth -> swap -> frame stats. Renders only when resumed AND focused
 * AND a surface exists (screen-off pauses without TERM_WINDOW on this phone).
 *
 * EGL: the context lives across window loss; TERM_WINDOW destroys only the
 * surface. Resolution changes recreate the surface with new buffer geometry.
 * EGL_CONTEXT_LOST rebuilds the context, then all GL objects (renderer).
 *
 * The process can outlive the activity, so android_main() may run again in
 * the same process. All state lives in one static App that is fully reset at
 * entry (static, not on the stack: it holds large fixed buffers).
 */
#include <android_native_app_glue.h>
#include <android/configuration.h>
#include <android/window.h>
#include <sys/system_properties.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "core/frame_stats.h"
#include "core/mat4.h"
#include "core/pacer.h"
#include "core/strbuf.h"
#include "game/anim.h"
#include "game/camera.h"
#include "game/flight.h"
#include "game/game.h"
#include "game/inventory.h"
#include "game/weapons.h"
#include "game/damage.h"
#include "game/bots.h"
#include "sightsfile.h"
#include "platform/clock.h"
#include "platform/devprops.h"
#include "platform/egl.h"
#include "platform/gl_info.h"
#include "platform/log.h"
#include "platform/memstat.h"
#include "platform/input.h"
#include "platform/settings.h"
#include "core/quality.h"
#include "render/frame.h"
#include "render/fog.h"
#include "render/renderer.h"
#include "audio/audio.h"
#include "soundsfile.h"
#include "ui/controls.h"
#include "ui/hud.h"
#include "ui/inventory_ui.h"
#include "ui/crate_ui.h"
#include "ui/mapui.h"
#include "ui/debug_overlay.h"
#include "world/collide.h"
#include "world/map.h"
#if SR_DEV_TOOLS
#include "test/m4_bench.h"
#include "test/m4_scene.h"
#endif

/* Runtime setters used by dev tools now and by adaptive quality (M28). */
#define SR_MAYBE_UNUSED __attribute__((unused))

enum { SCENE_PLAYER = 0, SCENE_M4 = 1, SCENE_M3 = 2, SCENE_FLY = 3 };

enum { PANEL_NONE = 0, PANEL_INV, PANEL_MAP, PANEL_MED, PANEL_CRATE };   /* the one panel that takes taps (Controls.panel_*) */

typedef struct App {
    struct android_app *android;
    EglState   egl;
    GlCaps     caps;
    int        caps_valid;          /* queried for the current context */
    Renderer   rend;
    Pacer      pacer;
    FrameStats stats;               /* PERF log window (5 s) */
    GameState  game;
    GameInput  gin;                 /* edges latched until a sim step consumes them */
    World      world;               /* baked map (heightmap, terrain chunks) */
    float      fly[3];              /* debug fly camera position, metres (M6) */
    int        fly_init;
    char       map_line[48];
    char       ray_line[48];         /* dev: last FIRE ray (M12) */
    int        fire_ray_pending;
    int        force_565;           /* independent material channels */
    InputState input;
    Controls   controls;
    AnimState  panim;               /* player soldier animation (M15) */
    int        gear[3];             /* player helmet / vest / backpack level 0..3 */
    int        armed;               /* dev override: rifle shown even with empty hands (debug.sr.armed) */
    int        gear_override;       /* dev: debug.sr.gear set -> gear[] instead of the inventory */
    Inventory  inv;                 /* the player's inventory (M17) */
    float      slot_hold[2];        /* seconds a weapon slot has been held (hold to drop) */
    uint8_t    slot_dropped[2];
    int64_t    inv_cpu_acc_ns;      /* pickup search + inventory UI, per log window */
    float      match_t;             /* seconds since the player spawned (HUD timer) */
    uint8_t    inv_open;            /* inventory panel shown (M19; the game keeps running) */
    int        match;               /* MATCH_*: start screen, helicopter, descent, on the ground (M20) */
    Flight     flight;
    Descent    descent;             /* freefall + parachute (M21) */
    float      land_t;              /* seconds since landing (camera ease-in, canopy collapse); large = done */
    WeaponCtl  wctl;                /* M22: fire, reload, sight, recoil */
    uint8_t    w_fire_pressed, w_reload, w_scope;   /* latched button edges for the next sim step */
    float      cam_last[3];         /* last rendered camera (hitscan origin) */
    int        cam_last_ok;
    float      land_pos[3], land_yaw;
    uint8_t    heli_jump;           /* JUMP pressed in the helicopter (latched until a sim step) */
    float      menu_t;
    uint8_t    crouched;            /* crouch toggle (M19) */
    uint8_t    lock_prev;           /* sprint lock last frame (engaging it stands up) */
    uint32_t   jumps;               /* jump presses (dev: 2-touch tests) */
    float      hp;                  /* mirror of health.hp for the HUD */
    Health     health;              /* M23: HP, meds, damage directions */
    Bots       bots;                /* M24 */
    uint32_t   bot_shots_seen;      /* M25: bot shot events already turned into effects */
    int        god;                 /* dev: debug.sr.god 1 = bots cannot hurt the player */
    int        ovl_off;             /* dev: debug.sr.ovl 0 = hide the perf overlay (clean screenshots) */
#if SR_DEV_TOOLS
    /* M31 profiler: thread CPU per subsystem, per frame -> mean and worst frame per PERF window */
    int64_t    pf_cur[16], pf_sum[16], pf_max[16];
    uint32_t   pf_frames, pf_draws_max, pf_tris_max, pf_rays_max;
    uint64_t   pf_rays_sum;
    int        pf_rays0;
    uint32_t   pf_tri[5], pf_tri_frame[5];   /* terrain, soldiers, loot, fx+sky+doors, HUD: this frame / the window's heaviest */
    int64_t    pf_perc0;
#endif
    /* map + minimap (user after M31) */
    MapUi      mapui;
    uint8_t    map_open, marker;
    float      marker_x, marker_z;
    /* M30 sound */
    Audio     *audio;               /* NULL: no sound (FEATURE_AUDIO 0, no sounds.bin or no OpenSL ES) */
    float      lis[3], lis_yaw;     /* listener: the camera, facing the view */
    uint32_t   sfx_rng;
    float      step_acc, bot_step_acc[BOT_MAX];
    uint8_t    snd_reloading, snd_chute, snd_vault, snd_weapon;
    int        snd_med;
    float      snd_hp;
    int64_t    sfx_cpu_ns;
    uint32_t   sfx_frames;
    /* M29 lifecycle */
    int64_t    ctx_t0;              /* context rebuild started (0 = none pending its first frame) */
    int        ctx_rebuilds;
    float      ctx_rebuild_ms;      /* last rebuild: GL objects re-created */
    int        low_memory;          /* LOW_MEMORY count */
#if SR_DEV_TOOLS
    DevProp    prop_ctxlost;        /* debug.sr.ctxlost <new value>: destroy the GL context as a real loss would (M29) */
    DevProp    prop_soak;           /* debug.sr.soak 1: autopilot plays match after match, god mode (M29 soak) */
    int        soak;
    uint32_t   soak_rng;
    int        soak_match;          /* match state the phase timer belongs to */
    int64_t    soak_phase_t0, soak_next_ns;
    float      soak_mx, soak_my, soak_turn;
    int        soak_fire;
    int        soak_matches;
#endif
    int64_t    bot_cpu_acc_ns;      /* bots_step thread CPU (dev log) */
    int        bot_cpu_steps;
    float      hitmark_t;           /* hit marker on screen */
    uint8_t    hitmark_kill, hitmark_head;
    float      dead_t;              /* seconds since death (MATCH_DEAD) or the end (MATCH_OVER) */
    int        result;              /* MATCH_OVER: 1 WINNER (last bot down), 2 YOU SURVIVED (10:00) */
    uint8_t    paused;              /* M27: pause menu (II, BACK, focus loss); the simulation stops */
    uint8_t    fell;                /* M27: the death was fall damage */
    int        place;               /* M27: rank at the end (1 + bots alive at death) */
    int        killer_item;         /* M27: the killer bot's gun, 0 = none */
    Settings   set;                 /* M28: the player's settings (saved in the data folder) */
    Quality    q;                   /* M28: adaptive quality ladder */
    uint8_t    settings_open;       /* M28: the settings page is shown */
    uint8_t    q_frozen;            /* quality measurements stopped (pause / settings) */
    float      look_sens;           /* look sensitivity factor */
    float      view_dist;           /* metres on the ground (quality level) */
    int64_t    prev_done_ns;        /* last frame's swap return (quality interval) */
    int64_t    fps_t0;
    int        fps_frames, fps_shown;
    uint8_t    w_med;               /* latched CANCEL press (MED while a med is in use) */
    uint8_t    w_med_item;          /* med chosen in the med column, started by the next sim step */
    uint8_t    med_sel;             /* the med on the square MED (user after milestone 3), 0 = none */
    /* user after milestone 3: weapon switch, melee */
    float      swap_t, swap_len;    /* switch animation time left / length */
    uint8_t    swap_old, swap_old_scope, held_seen;   /* the gun shown until the switch's half-way point */
    float      melee_t, melee_len;  /* punch / slash time left / length */
    uint8_t    melee_kind, melee_hit;
    uint8_t    crate_open;          /* death crate panel: crate + 1 (0 = closed) */
    uint8_t    med_open;            /* the med column above MED is shown (user after M31) */
    uint8_t    med_btn_cancel;      /* MED is laid out as CANCEL this frame */
    uint8_t    panel_kind;          /* PANEL_*: what controls.panel_* routed taps to this frame */
    int        medcol_cnt[HUD_MEDS];   /* med counts the column's touch area was laid out with */
    int64_t    hud_cpu_acc_ns;      /* HUD + controls drawing, per log window */
    uint32_t   hud_frames, hud_quads;
    int        viz;                 /* touch debug view */
    int64_t    in_cpu_acc_ns;       /* input handlers + controls_update, per overlay window */
    int64_t    sim_cpu_acc_ns;      /* fixed-step simulation, per overlay window */
    float      sim_ms;
    uint32_t   in_cpu_n;
    float      in_ms;

    int has_window, focused, resumed;
    int res_index;                  /* ladder index, -1 = custom */
    int res_w, res_h;               /* requested buffer geometry, 0x0 = native */
    int swap_interval;
    int swap_forced;                /* dev: debug.sr.swap value that overrides the settings (-1 = none) */
    int load_ms;                    /* dev: CPU busy-work per frame */
    int load_index;

    int64_t  t_start_ns;
    int64_t  sim_prev_ns, sim_acc_ns;
    int64_t  resize_t0_ns;          /* > 0 while a resize stall is being measured */
    int64_t  resize_recreate_ns;
    int      first_frame_logged;
    uint32_t frames_total;

#if FEATURE_PERF_OVERLAY
    FrameStats   ostats;            /* overlay window (0.5 s) */
    FrameSummary osum;              /* last completed overlay window */
    MemStat      mem;
    int64_t      ovl_cpu_acc_ns;
    uint32_t     ovl_cpu_n;
    int64_t      ovl_cpu_max_ns;
    float        ovl_ms, ovl_max_ms;
    int          font_test;
#endif
#if SR_DEV_TOOLS
    int64_t devprop_next_ns;
    int64_t gl_check_next_ns;
    DevProp prop_res, prop_swap, prop_pace, prop_load, prop_ptime, prop_font;
    DevProp prop_scene, prop_m4load, prop_m4fill, prop_m4tex, prop_m4order, prop_bench;
    int      scene;                 /* SCENE_* (release builds always draw the terrain) */
    M4Params m4p;
    char     scene_label[40];
    int64_t  sub_cpu_acc_ns;        /* scene submission thread CPU, per overlay window */
    uint32_t sub_cpu_n;
    float    sub_ms;
    DevProp  prop_gputime, prop_maptest, prop_mapfail, prop_tex, prop_tp, prop_slopetest, prop_raybench;
    DevProp  prop_drop;           /* debug.sr.drop "x z h": start a descent h m above (x, z) (M21) */
    DevProp  prop_botdump;        /* debug.sr.botdump <new value>: log every bot (M24) */
    DevProp  prop_matchtime;      /* debug.sr.matchtime S: set the match clock (end-screen tests) */
    DevProp  prop_botkill;        /* debug.sr.botkill N: the player kills bots until N are left (end / HUNT tests) */
    DevProp  prop_god;            /* debug.sr.god 1: bots cannot hurt the player (M25) */
    DevProp  prop_ovl;            /* debug.sr.ovl 0: hide the perf overlay */
    DevProp  prop_botfight;       /* debug.sr.botfight N: N armed bots land round the player and fight (M25 gate) */
    DevProp  prop_botsnear;       /* debug.sr.botsnear N: N bots land now in a ring round the player (M24 gate) */
    DevProp  prop_hurt;           /* debug.sr.hurt "damage bearing [zone]": a shot from that world bearing (M23) */
    DevProp  prop_give;           /* debug.sr.give "weapon_item [scope_item]": loaded gun in hand + ammo (M22) */
    int      force_map_error;       /* dev: show the map error screen */
    DevProp  prop_dummies, prop_gear, prop_orbit, prop_armed, prop_lootseed, prop_lootstress, prop_where;
    DevProp  prop_posetest;          /* debug.sr.posetest "swap|reload|shells|punch|slash|drink U": freeze an action */
    uint8_t  pt_kind;
    float    pt_u;
    int64_t  loot_cpu_acc_ns;      /* loot marker build + submit, per log window */
    uint32_t loot_frames;
    float    cam_orbit;             /* dev: camera yaw offset around the player (look at the soldier) */
    int      ndummies;              /* dev: animated soldiers around a centre (M15 gate) */
    float    dum_c[3];
    float    dum_pos[DEV_DUMMIES_MAX][3], dum_prev[DEV_DUMMIES_MAX][3];
    float    dum_vy[DEV_DUMMIES_MAX], dum_ang[DEV_DUMMIES_MAX], dum_timer[DEV_DUMMIES_MAX];
    float    dum_hp[DEV_DUMMIES_MAX], dum_dead[DEV_DUMMIES_MAX];   /* M23: shootable targets */
    AnimState dum_anim[DEV_DUMMIES_MAX];
    int64_t  act_cpu_acc_ns;        /* soldier pose + bones + draw submission, per log window */
    uint32_t act_n, act_frames;
    int      act_count, act_tris;
    int      gpu_time;              /* fence-timed GPU work per frame (serialises CPU/GPU) */
    int64_t  gpu_acc_ns, gpu_max_ns;  /* per PERF window */
    uint32_t gpu_n;
#endif
} App;

static App g_app;   /* reset with memset at every android_main entry */

/* ---- M31 profiler ------------------------------------------------------------ */
enum { PF_INPUT, PF_SIM, PF_BOTS, PF_PERC, PF_LOOT, PF_SCENE, PF_ACTORS, PF_LOOTDRAW, PF_HUD, PF_OVERLAY, PF_SFX, PF_SWAP, PF_TOTAL, PF_N };
#if SR_DEV_TOOLS
#define PF_ADD(a, id, ns) ((a)->pf_cur[id] += (ns))
#else
#define PF_ADD(a, id, ns) ((void)(ns))
#endif

static void app_context_rebuild(App *a, const char *why);
static float sfx_rand(App *a);
static void sfx(App *a, int snd, float gain, float rate);
#if SR_DEV_TOOLS
static int app_soak_pilot(App *a);
#endif

static const int32_t k_ladder[RES_LADDER_COUNT][2] = RES_LADDER_INIT;
#if SR_DEV_TOOLS
static const int k_load_steps[DEV_LOAD_STEP_COUNT] = DEV_LOAD_STEPS_MS;
#endif

/* ---- Helpers ------------------------------------------------------------- */

static int app_is_active(const App *a)
{
    return a->resumed && a->focused && a->egl.surface != EGL_NO_SURFACE;
}

static void app_reset_timing(App *a)
{
    const int64_t now = clock_now_ns();
    a->sim_prev_ns = now;
    a->sim_acc_ns = 0;
    a->prev_done_ns = 0;                 /* the next frame is not a quality sample (M28) */
    frame_stats_reset(&a->stats, now);
#if FEATURE_PERF_OVERLAY
    frame_stats_reset(&a->ostats, now);
    a->ovl_cpu_acc_ns = 0;
    a->ovl_cpu_n = 0;
    a->ovl_cpu_max_ns = 0;
#endif
#if SR_DEV_TOOLS
    a->gpu_acc_ns = a->gpu_max_ns = 0;
    a->gpu_n = 0;
#endif
    pacer_resync(&a->pacer);
}

/* Startup/lifecycle logging only (uses stdio; never called per frame). */
static void log_self_memory(const char *when)
{
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f) return;
    long size = 0, resident = 0, shared = 0;
    if (fscanf(f, "%ld %ld %ld", &size, &resident, &shared) == 3) {
        const long kb = sysconf(_SC_PAGESIZE) / 1024;
        LOGI("mem[%s] vsz=%ld KB rss=%ld KB shared=%ld KB",
             when, size * kb, resident * kb, shared * kb);
    }
    fclose(f);
}

static void log_prop(const char *key)
{
    char value[PROP_VALUE_MAX];
    value[0] = '\0';
    __system_property_get(key, value);
    LOGI("prop %-26s = %s", key, value);
}

static void log_startup_facts(const App *a)
{
    LOGI("hello from %s %s (%s build)", GAME_NAME, GAME_VERSION, BUILD_TYPE_STR);
    LOGI("compiled %s %s with clang %s", __DATE__, __TIME__, __clang_version__);
#if defined(__ARM_NEON)
    LOGI("target armv%d neon=1 __ARM_FP=0x%x", __ARM_ARCH, (unsigned)__ARM_FP);
#endif
    log_prop("ro.product.model");
    log_prop("ro.board.platform");
    log_prop("ro.build.version.release");
    log_prop("ro.config.low_ram");
    LOGI("activity sdkVersion=%d cpus=%ld, App state %u bytes (static)",
         a->android->activity->sdkVersion, sysconf(_SC_NPROCESSORS_ONLN), (unsigned)sizeof(App));
    log_self_memory("start");
}

/* ---- Surface management ---------------------------------------------------- */

static int app_create_surface(App *a)
{
    ANativeWindow *win = a->android->window;
    if (!win) return 0;
    if (!egl_init(&a->egl)) {
        LOGE("EGL init failed; finishing");
        ANativeActivity_finish(a->android->activity);
        return 0;
    }
    if (!egl_surface_create(&a->egl, win, a->res_w, a->res_h)) {
        LOGE("surface creation failed (requested %dx%d)", a->res_w, a->res_h);
        if (a->egl.last_error == EGL_CONTEXT_LOST && !a->ctx_t0) {   /* M29: lost while away: rebuild once */
            a->egl.last_error = EGL_SUCCESS;
            a->ctx_t0 = 1;                                           /* no recursion */
            app_context_rebuild(a, "make current");
            return a->egl.surface != EGL_NO_SURFACE;
        }
        return 0;
    }
    /* Touch arrives in window pixels whatever the buffer size (M1). */
    input_set_screen(&a->input, a->egl.window_w, a->egl.window_h);
    if (!a->caps_valid) {
        gl_caps_query(&a->caps);
        gl_caps_log(&a->caps);
        a->caps_valid = 1;
    }
    if (!a->rend.ready && !renderer_gl_init(&a->rend, &a->caps, a->android->activity->assetManager))
        LOGE("renderer GL init failed");
    if (a->rend.ready && a->world.info.ok && !a->rend.terrain.ready &&
        !renderer_terrain_init(&a->rend, &a->world, a->android->activity->assetManager, &a->caps, a->force_565))
        LOGE("terrain GL init failed");
    LOGI("surface %dx%d (requested %dx%d, window %dx%d, format %d, swap interval %d)",
         a->egl.width, a->egl.height, a->res_w, a->res_h,
         a->egl.window_w, a->egl.window_h, a->egl.visual_id, a->egl.swap_interval);
    app_reset_timing(a);
    return 1;
}

SR_MAYBE_UNUSED static void app_set_resolution(App *a, int w, int h, int ladder_index)
{
    if (w == a->res_w && h == a->res_h) return;
    LOGI("resolution change: %dx%d -> %dx%d", a->res_w, a->res_h, w, h);
    a->res_w = w;
    a->res_h = h;
    a->res_index = ladder_index;
    if (a->egl.surface == EGL_NO_SURFACE || !a->android->window) return; /* applied on next INIT_WINDOW */

    const int64_t t0 = clock_now_ns();
    egl_surface_destroy(&a->egl);
    const int ok = app_create_surface(a);
    a->resize_recreate_ns = clock_now_ns() - t0;
    a->resize_t0_ns = ok ? t0 : 0;   /* finished at the first successful swap */
}

SR_MAYBE_UNUSED static void app_set_swap_interval(App *a, int interval)
{
    if (interval < 0 || interval > 4) return;
    a->swap_interval = interval;
    egl_set_swap_interval(&a->egl, interval);
    LOGI("swap interval -> %d", interval);
    app_reset_timing(a);
}

SR_MAYBE_UNUSED static void app_set_pace(App *a, int mode)
{
    pacer_set_mode(&a->pacer, mode);
    LOGI("pacing -> %s (target %.2f ms)", pacer_mode_str(mode), ns_to_ms(pacer_target_ns(&a->pacer)));
    app_reset_timing(a);
}

static const float k_view_dist[VIEW_DIST_COUNT] = VIEW_DIST_OPTIONS;
static const float k_sound_vol[SOUND_VOL_COUNT] = SOUND_VOL_OPTIONS;
static const float k_look_sens[LOOK_SENS_COUNT] = LOOK_SENS_OPTIONS;

/* M28: the quality level in use -> resolution, view distance, frame rate. */
static void app_apply_level(App *a)
{
    const QualityLevel *l = quality_level(&a->q);
    a->view_dist = k_view_dist[l->dist];
    app_set_resolution(a, k_ladder[l->res][0], k_ladder[l->res][1], l->res);
    const int mode = l->half ? PACE_HALF : PACE_FULL;
    if (a->pacer.mode != mode) app_set_pace(a, mode);
    /* Uncapped (user): no vsync wait; the panel still shows at most one frame per refresh. */
    const int interval = a->swap_forced >= 0 ? a->swap_forced : ((a->set.half == 2 && !l->half) ? 0 : SWAP_INTERVAL_DEFAULT);
    if (a->swap_interval != interval) app_set_swap_interval(a, interval);
}

/* M28: settings -> quality ladder (from its best level), look sensitivity. */
static void app_apply_settings(App *a)
{
    const Settings *s = &a->set;
    quality_setup(&a->q, s->auto_q, s->res, RES_LADDER_COUNT - 1, s->dist, VIEW_DIST_COUNT, s->half == 1);
    a->look_sens = k_look_sens[s->sens];
    app_apply_level(a);
    quality_restart(&a->q, clock_now_ns());
    audio_set_master(a->audio, k_sound_vol[s->sound]);
    LOGI("settings: auto quality %s, cap %s, %dx%d, %.0f m, look x%.2f, fps counter %s (%d quality levels)",
         s->auto_q ? "on" : "off", s->half == 2 ? "uncapped" : (s->half ? "28" : "57"), k_ladder[s->res][0], k_ladder[s->res][1],
         k_view_dist[s->dist], a->look_sens, s->show_fps ? "on" : "off", a->q.n);
}

static void app_close_settings(App *a)
{
    a->settings_open = 0;
    const int ok = settings_save(&a->set, a->android->activity->internalDataPath);
    LOGI("settings: closed, %s", ok ? "saved" : "NOT saved");
}

/* M28 settings page: each value button steps its setting (applied at once). */
static void app_settings_input(App *a)
{
    const Controls *c = &a->controls;
    Settings *s = &a->set;
    int changed = 1;
    if (controls_pressed(c, BTN_SET0)) s->auto_q ^= 1u;
    else if (controls_pressed(c, BTN_SET1)) s->half = (uint8_t)((s->half + 1) % 3);   /* 57 -> 28 -> uncapped */
    else if (controls_pressed(c, BTN_SET2)) s->res = (uint8_t)(s->res + 1 >= RES_LADDER_COUNT ? SET_RES_FIRST : s->res + 1);
    else if (controls_pressed(c, BTN_SET3)) s->dist = (uint8_t)((s->dist + 1) % VIEW_DIST_COUNT);
    else if (controls_pressed(c, BTN_SET4)) s->sens = (uint8_t)((s->sens + 1) % LOOK_SENS_COUNT);
    else if (controls_pressed(c, BTN_SET5)) s->show_fps ^= 1u;
    else if (controls_pressed(c, BTN_SET6)) s->sound = (uint8_t)((s->sound + 1) % SOUND_VOL_COUNT);
    else changed = 0;
    if (changed) app_apply_settings(a);
    if (controls_pressed(c, BTN_SET_BACK)) app_close_settings(a);
}

/* Value labels of the settings page. */
static void app_settings_labels(App *a)
{
    const Settings *s = &a->set;
    UiButton *b = a->controls.btn;
    StrBuf sb;
    sb_init(&sb, b[BTN_SET0].label, (int)sizeof b[BTN_SET0].label);
    sb_str(&sb, s->auto_q ? "ON" : "OFF");
    sb_init(&sb, b[BTN_SET1].label, (int)sizeof b[BTN_SET1].label);
    sb_str(&sb, s->half == 2 ? "UNCAPPED" : (s->half ? "28 FPS" : "57 FPS"));
    sb_init(&sb, b[BTN_SET2].label, (int)sizeof b[BTN_SET2].label);
    sb_i32(&sb, k_ladder[s->res][0]);
    sb_str(&sb, " X ");
    sb_i32(&sb, k_ladder[s->res][1]);
    sb_init(&sb, b[BTN_SET3].label, (int)sizeof b[BTN_SET3].label);
    sb_i32(&sb, (int32_t)k_view_dist[s->dist]);
    sb_str(&sb, " M");
    sb_init(&sb, b[BTN_SET4].label, (int)sizeof b[BTN_SET4].label);
    sb_i32(&sb, (int32_t)(k_look_sens[s->sens] * 100.0f + 0.5f));
    sb_str(&sb, " %");
    sb_init(&sb, b[BTN_SET5].label, (int)sizeof b[BTN_SET5].label);
    sb_str(&sb, s->show_fps ? "ON" : "OFF");
    {
        static const char *const k_vol[SOUND_VOL_COUNT] = { "OFF", "LOW", "MEDIUM", "HIGH" };
        sb_init(&sb, b[BTN_SET6].label, (int)sizeof b[BTN_SET6].label);
        sb_str(&sb, k_vol[s->sound]);
        b[BTN_SET6].active = s->sound > 0;
    }
    b[BTN_SET0].active = s->auto_q;
    b[BTN_SET5].active = s->show_fps;
}

/* M29: the GL context is gone (or is being replaced): every GL object is rebuilt from the
 * assets still mapped in memory. The match itself (CPU state) is untouched. */
static void app_context_rebuild(App *a, const char *why)
{
    const int64_t t0 = clock_now_ns();
    egl_surface_destroy(&a->egl);
    egl_context_destroy(&a->egl);
    renderer_gl_lost(&a->rend);          /* handles are invalid; no GL calls */
    a->caps_valid = 0;
    int ok = egl_context_create(&a->egl);
    if (ok && a->has_window) ok = app_create_surface(a);
    a->ctx_rebuild_ms = (float)ns_to_ms(clock_now_ns() - t0);
    a->ctx_rebuilds++;
    a->ctx_t0 = t0;
    LOGW("context rebuild #%d (%s): %.1f ms, surface %s, renderer %s, terrain %s", a->ctx_rebuilds, why, a->ctx_rebuild_ms,
         a->egl.surface != EGL_NO_SURFACE ? "ok" : "pending", a->rend.ready ? "ok" : "pending",
         a->rend.terrain.ready ? "ok" : "pending");
    (void)ok;
}

static void app_handle_swap_error(App *a, EGLint err)
{
    LOGW("eglSwapBuffers failed: %s", egl_error_str(err));
    switch (err) {
    case EGL_CONTEXT_LOST:
        app_context_rebuild(a, "swap");
        break;
    case EGL_BAD_SURFACE:
    case EGL_BAD_NATIVE_WINDOW:
    case EGL_BAD_CURRENT_SURFACE:
        egl_surface_destroy(&a->egl);
        if (a->has_window) app_create_surface(a);
        break;
    default:
        break;
    }
}

/* M16: roll this match's loot onto the baked points. */
static void app_spawn_loot(App *a, uint32_t seed)
{
    const int64_t t0 = clock_thread_cpu_ns();
    loot_spawn(&a->game.loot, &a->world, seed);
    const LootState *l = &a->game.loot;
    LOGI("loot: seed %u, %d items on %d points (weapons %d, ammo %d, helmets %d, vests %d, backpacks %d, meds %d) in %.2f ms",
         seed, l->n, a->world.nloot, l->per_kind[IK_WEAPON], l->per_kind[IK_AMMO], l->per_kind[IK_HELMET],
         l->per_kind[IK_VEST], l->per_kind[IK_PACK], l->per_kind[IK_MED], ns_to_ms(clock_thread_cpu_ns() - t0));
}

/* A new match: fresh loot, empty inventory, timers (M20: PLAY, or a dev teleport from the menu). */
static void app_new_match(App *a, uint32_t seed)
{
    app_spawn_loot(a, seed);
    inv_reset(&a->inv);
    a->inv_open = 0;
    a->crouched = 0;
    a->match_t = 0.0f;
    a->land_t = 1e3f;
    weapon_reset(&a->wctl);
    bots_new_match(&a->bots, &a->world, seed ^ 0x51u);
    a->bot_shots_seen = 0;
    a->hp = 100.0f;
    health_reset(&a->health);
    a->hitmark_t = 0.0f;
    a->dead_t = 0.0f;
    a->result = 0;
    a->heli_jump = 0;
    /* M27: nothing of the last match survives a restart */
    a->paused = 0;
    a->fell = 0;
    a->place = 0;
    a->killer_item = 0;
    memset(a->game.door_angle, 0, sizeof a->game.door_angle);   /* every door closed again */
    memset(a->game.door_open, 0, sizeof a->game.door_open);
    memset(a->game.coll_off, 0, sizeof a->game.coll_off);
    memset(&a->descent, 0, sizeof a->descent);
    memset(a->slot_hold, 0, sizeof a->slot_hold);
    memset(a->slot_dropped, 0, sizeof a->slot_dropped);
    a->w_fire_pressed = a->w_reload = a->w_scope = a->w_med = a->w_med_item = 0;
    a->med_open = 0;
    a->swap_t = a->melee_t = 0.0f;
    a->swap_old = a->held_seen = a->med_sel = 0;
    a->crate_open = 0;
    a->gin.jump_pressed = 0;
    a->gin.healing = 0;
    a->hitmark_kill = a->hitmark_head = 0;
    a->map_open = a->marker = 0;
    a->controls.stick.sprint_lock = 0;
    a->cam_last_ok = 0;
    a->game.player.vaulting = 0;
    fx_clear(&a->rend.fx);
}

/* M27 HOME: back to the start screen with a fresh island behind it. */
static void app_go_home(App *a)
{
    app_new_match(a, (uint32_t)clock_now_ns() ^ 0x40E1u);
    a->match = MATCH_MENU;
    a->game.player_spawned = 0;
    LOGI("match: home");
}

/* M27: the pause menu is offered while a match is being played. */
static int app_can_pause(const App *a)
{
    return a->match == MATCH_FLIGHT || a->match == MATCH_DROP || a->match == MATCH_GROUND;
}

/* PLAY: into the helicopter on this match's flight path. */
static void app_start_flight(App *a)
{
    const int64_t t0 = clock_now_ns();
    audio_stop_all(a->audio);                              /* M30 */
    const uint32_t seed = (uint32_t)clock_now_ns() ^ 0x5EEDF00Du;
    app_new_match(a, seed);
    flight_start(&a->flight, &a->world, seed >> 3);
    a->match = MATCH_FLIGHT;
    a->game.player_spawned = 0;
    a->game.yaw_deg = a->flight.yaw_deg;
    a->game.pitch_deg = -12.0f;
    LOGI("match: flight path %d of %d, auto-eject after %.0f m (%.1f s)", a->flight.path, a->world.nflight,
         a->flight.eject_s, a->flight.eject_s / FLIGHT_SPEED_MPS);
    LOGI("match: new match ready in %.1f ms", ns_to_ms(clock_now_ns() - t0));
}

/* JUMP (or the auto-eject): the player leaves the helicopter. */
static void app_eject(App *a)
{
    float pos[3];
    flight_pos(&a->flight, 1.0f, pos);
    Player *pl = &a->game.player;
    memset(pl, 0, sizeof *pl);
    pl->x = pl->px = pos[0];
    pl->y = pl->py = pos[1] - 2.0f;
    pl->z = pl->pz = pos[2];
    a->game.player_spawned = 1;
    a->match = MATCH_DROP;
    a->heli_jump = 0;
    a->game.pitch_deg = -28.0f;
    descent_start(&a->descent, pl, &a->world);
    anim_init(&a->panim, a->game.yaw_deg);
    LOGI("match: jumped at %.0f %.0f (%.1f s into the flight)", pos[0], pos[2], a->flight.s / FLIGHT_SPEED_MPS);
}

/* Which buttons each phase shows (before the touches are routed). */
static void app_phase_buttons(App *a)
{
    static const ButtonId k_game[] = { BTN_FIRE, BTN_ADS, BTN_RELOAD, BTN_JUMP, BTN_MED, BTN_SLOT1, BTN_SLOT2,
                                       BTN_BAG, BTN_PAUSE, BTN_CROUCH };
    const int ground = a->match == MATCH_GROUND;
    for (size_t i = 0; i < sizeof k_game / sizeof k_game[0]; ++i) a->controls.btn[k_game[i]].visible = (uint8_t)ground;
    const int ended = (a->match == MATCH_DEAD || a->match == MATCH_OVER) && a->dead_t > END_BUTTONS_AFTER_S;
    a->controls.btn[BTN_PLAY].visible = (uint8_t)(a->match == MATCH_MENU && a->world.info.ok);
    a->controls.btn[BTN_PAUSE].visible = (uint8_t)app_can_pause(a);    /* M27: also in the helicopter and the air */
    a->controls.btn[BTN_RESUME].visible = 0;
    a->controls.btn[BTN_HOME].visible = (uint8_t)ended;
    a->controls.btn[BTN_RESTART].visible = (uint8_t)ended;
    a->controls.btn[BTN_RESTART].active = 1;
    a->controls.btn[BTN_SETTINGS].visible = (uint8_t)(a->match == MATCH_MENU && a->world.info.ok);
    a->controls.btn[BTN_SET_BACK].visible = 0;
    for (int i = 0; i < SET_COUNT; ++i) a->controls.btn[BTN_SET0 + i].visible = 0;
    a->controls.btn[BTN_HELI_JUMP].visible = (uint8_t)(a->match == MATCH_FLIGHT);
    a->controls.btn[BTN_PLAY].active = 1;                  /* gold: the one thing to press */
    a->controls.btn[BTN_HELI_JUMP].active = 1;
    a->controls.btn[BTN_CHUTE].visible = (uint8_t)(a->match == MATCH_DROP && !a->descent.chute);
    a->controls.btn[BTN_CHUTE].active = 1;
    a->controls.btn[BTN_ADS].active = a->wctl.scoped;    /* M22: SCOPE is gold while looking through the sight */
    {   /* JUMP becomes VAULT next to a window (user after M21c) */
        const int v = ground && a->game.player_spawned &&
                      player_can_vault(&a->game.player, &a->world, a->game.yaw_deg);
        const char *lab = v ? "VAULT" : "JUMP";
        memcpy(a->controls.btn[BTN_JUMP].label, lab, strlen(lab) + 1);
        a->controls.btn[BTN_JUMP].glyph = (uint8_t)((v ? UBI_VAULT : UBI_JUMP) + 1);
        a->controls.btn[BTN_JUMP].active = (uint8_t)v;
    }
    a->controls.hide_stick = (uint8_t)(a->match == MATCH_MENU || a->match == MATCH_FLIGHT || a->match == MATCH_DEAD ||
                                       a->match == MATCH_OVER);
    {   /* med picker (user after M31): MED opens the column; while a med is in use it is CANCEL under the ring */
        UiButton *mb = &a->controls.btn[BTN_MED];
        a->med_btn_cancel = (uint8_t)(ground && a->health.med != 0);
        if (a->med_btn_cancel) a->med_open = 0;
        if (a->med_btn_cancel && !a->inv_open) {           /* centre, under the ring */
            const float r[4] = { CTRL_MED_CANCEL };
            mb->shape = BTN_SHAPE_RECT;
            mb->x = r[0]; mb->y = r[1]; mb->w = r[2]; mb->h = r[3];
        } else {                                           /* its own place (CANCEL there while the bag is open) */
            const float r[4] = { CTRL_MED };
            mb->shape = BTN_SHAPE_RECT;
            mb->x = r[0]; mb->y = r[1]; mb->w = r[2]; mb->h = r[3];
        }
        const char *lab = a->med_btn_cancel ? "CANCEL" : "";   /* the square shows the med itself (hud_top) */
        memcpy(mb->label, lab, strlen(lab) + 1);
        mb->glyph = 0;
        mb->tint = a->med_btn_cancel ? MED_CANCEL_RGBA : 0u;
        if (a->med_btn_cancel) mb->value[0] = '\0';      /* the count comes back with MED */
        mb->active = (uint8_t)(!a->med_btn_cancel && a->med_open);
        if (!ground || a->paused || a->settings_open) a->med_open = 0;
    }
    {   /* map: the minimap is the button; on the open map the same button is its X */
        const int can = (a->match == MATCH_FLIGHT || a->match == MATCH_DROP || a->match == MATCH_GROUND) && a->mapui.ready;
        if (!can || a->inv_open) a->map_open = 0;
        if (a->map_open) a->med_open = 0;
        UiButton *mb = &a->controls.btn[BTN_MAP];
        mb->visible = (uint8_t)can;
        mb->shape = BTN_SHAPE_RECT;
        if (a->map_open) {
            const float r[4] = { CTRL_MAP_CLOSE };
            mb->x = r[0]; mb->y = r[1]; mb->w = r[2]; mb->h = r[3];
            mb->ghost = 0;
            memcpy(mb->label, "X", 2);
            mb->glyph = UBI_CLOSE + 1;
            static const ButtonId k_hide[] = { BTN_FIRE, BTN_ADS, BTN_RELOAD, BTN_JUMP, BTN_MED, BTN_SLOT1, BTN_SLOT2,
                                               BTN_BAG, BTN_CROUCH, BTN_HELI_JUMP, BTN_CHUTE };
            for (size_t i = 0; i < sizeof k_hide / sizeof k_hide[0]; ++i) a->controls.btn[k_hide[i]].visible = 0;
        } else {
            mb->x = MINIMAP_X; mb->y = MINIMAP_Y; mb->w = MINIMAP_S; mb->h = MINIMAP_S;
            mb->ghost = 1;
            mb->label[0] = '\0';
        }
    }
    if (!ground) {
        a->controls.btn[BTN_PICKUP].visible = 0;
        a->controls.btn[BTN_OPEN].visible = 0;
        a->inv_open = 0;
    }
    if (a->paused) {                                       /* M27: only the pause menu */
        for (int i = 0; i < BTN_DEV_RES; ++i) a->controls.btn[i].visible = 0;
        a->controls.btn[BTN_RESUME].visible = 1;
        a->controls.btn[BTN_RESUME].active = 1;
        a->controls.btn[BTN_HOME].visible = 1;
        a->controls.btn[BTN_RESTART].visible = 1;
        a->controls.btn[BTN_RESTART].active = 0;
        a->controls.btn[BTN_SETTINGS].visible = 1;
        a->controls.hide_stick = 1;
        a->inv_open = 0;
    }
    if (a->settings_open) {                                /* M28: only the settings page */
        for (int i = 0; i < BTN_DEV_RES; ++i) a->controls.btn[i].visible = 0;
        a->controls.btn[BTN_SET_BACK].visible = 1;
        for (int i = 0; i < SET_COUNT; ++i) a->controls.btn[BTN_SET0 + i].visible = 1;
        app_settings_labels(a);
        a->controls.hide_stick = 1;
        a->inv_open = 0;
    }
    /* A panel closed above (pause, settings, phase change) stops taking taps now, not after the next
     * inventory update (which the pause menu skips): its area would swallow the menu buttons. */
    if ((a->panel_kind == PANEL_INV && !a->inv_open) || (a->panel_kind == PANEL_MAP && !a->map_open) ||
        (a->panel_kind == PANEL_MED && !a->med_open) || (a->panel_kind == PANEL_CRATE && !a->crate_open)) {
        a->controls.panel_open = 0;
        a->panel_kind = PANEL_NONE;
    }
}

/* ---- Dev tools (properties + tap zones) ------------------------------------ */

#if SR_DEV_TOOLS
static void app_raybench(App *a);   /* defined with the overlay helpers */

#if SR_DEV_TOOLS
/* Dev dummies (M15 gate: 7 soldiers): 0 idle, 1 walk circle, 2 run circle,
 * 3 crouch-walk circle, 4 aiming in place, 5 jumping in place. */
static void dummy_place(App *a, int i, float dt)
{
    static const float k_r[DEV_DUMMIES_MAX] = { 0.0f, 4.0f, 8.0f, 3.0f, 0.0f, 0.0f };
    static const float k_v[DEV_DUMMIES_MAX] = { 0.0f, 1.4f, 5.5f, 1.0f, 0.0f, 0.0f };
    static const float k_off[DEV_DUMMIES_MAX][2] = { { -3, -6 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 3, -6 }, { 0, -9 } };
    float *p = a->dum_pos[i];
    if (k_r[i] > 0.0f) {
        a->dum_ang[i] += k_v[i] / k_r[i] * dt;
        p[0] = a->dum_c[0] + cosf(a->dum_ang[i]) * k_r[i];
        p[2] = a->dum_c[2] + sinf(a->dum_ang[i]) * k_r[i];
    } else {
        p[0] = a->dum_c[0] + k_off[i][0];
        p[2] = a->dum_c[2] + k_off[i][1];
    }
    const float g = world_height(&a->world, p[0], p[2]);
    if (i == 5) {                                          /* hop every 1.5 s */
        a->dum_timer[i] += dt;
        if (a->dum_timer[i] > 1.5f && p[1] <= g + 0.001f) { a->dum_timer[i] = 0.0f; a->dum_vy[i] = PLAYER_JUMP_V; }
        a->dum_vy[i] -= GRAVITY * dt;
        p[1] += a->dum_vy[i] * dt;
        if (p[1] <= g) { p[1] = g; a->dum_vy[i] = 0.0f; }
    } else {
        p[1] = g;
    }
}

static void dummies_step(App *a, float dt)
{
    for (int i = 0; i < a->ndummies; ++i) {
        if (a->dum_dead[i] > 0.0f && (a->dum_dead[i] -= dt) <= 0.0f) a->dum_hp[i] = 100.0f;   /* respawn */
        memcpy(a->dum_prev[i], a->dum_pos[i], sizeof a->dum_pos[i]);
        dummy_place(a, i, dt);
        AnimInput in;
        memset(&in, 0, sizeof in);
        in.vx = (a->dum_pos[i][0] - a->dum_prev[i][0]) / dt;
        in.vz = (a->dum_pos[i][2] - a->dum_prev[i][2]) / dt;
        in.vy = a->dum_vy[i];
        in.on_ground = a->dum_pos[i][1] <= world_height(&a->world, a->dum_pos[i][0], a->dum_pos[i][2]) + 0.001f;
        in.crouch = i == 3;
        in.aim = i == 4;
        in.view_yaw = 180.0f;                               /* aiming dummy faces the camera at spawn */
        anim_step(&a->dum_anim[i], &in, dt);
    }
}
#endif

static void app_poll_devprops(App *a, int64_t now)
{
    if (now < a->devprop_next_ns) return;
    a->devprop_next_ns = now + DEVPROP_POLL_NS;
    char v[PROP_VALUE_MAX];

    if (devprop_changed(&a->prop_res, v)) {
        int w = 0, h = 0;
        if (v[0] == '\0') {
            app_set_resolution(a, k_ladder[RES_DEFAULT_INDEX][0], k_ladder[RES_DEFAULT_INDEX][1], RES_DEFAULT_INDEX);
        } else if (strcmp(v, "native") == 0) {
            app_set_resolution(a, 0, 0, -1);
        } else if (sscanf(v, "%dx%d", &w, &h) == 2 && w >= RES_MIN_DIM && h >= RES_MIN_DIM &&
                   w <= RES_MAX_DIM && h <= RES_MAX_DIM) {
            app_set_resolution(a, w, h, -1);
        } else {
            LOGW("debug.sr.res: bad value '%s'", v);
        }
    }
    if (devprop_changed(&a->prop_swap, v)) {
        a->swap_forced = v[0] ? atoi(v) : -1;               /* kept: settings and quality changes do not undo it */
        app_set_swap_interval(a, v[0] ? atoi(v) : SWAP_INTERVAL_DEFAULT);
    }
    if (devprop_changed(&a->prop_pace, v))
        app_set_pace(a, (strcmp(v, "half") == 0) ? PACE_HALF
                        : (v[0] == '\0' ? (PACE_HALF_DEFAULT ? PACE_HALF : PACE_FULL) : PACE_FULL));
    if (devprop_changed(&a->prop_load, v)) {
        a->load_ms = v[0] ? atoi(v) : 0;
        if (a->load_ms < 0) a->load_ms = 0;
        if (a->load_ms > 200) a->load_ms = 200;
        LOGI("dev CPU load -> %d ms/frame", a->load_ms);
        app_reset_timing(a);
    }
    if (devprop_changed(&a->prop_ptime, v)) {
        a->pacer.use_present_time = v[0] ? (atoi(v) != 0) : 1;
        LOGI("half-rate presentation time -> %s", a->pacer.use_present_time ? "on" : "off");
        app_reset_timing(a);
    }
#if FEATURE_PERF_OVERLAY
    if (devprop_changed(&a->prop_font, v)) a->font_test = v[0] ? (atoi(v) != 0) : 0;
#endif

    /* M4 calibration knobs. */
    int m4_changed = 0;
    if (devprop_changed(&a->prop_scene, v)) {
        a->scene = !strcmp(v, "m4") ? SCENE_M4 : (!strcmp(v, "m3") ? SCENE_M3 : (!strcmp(v, "fly") ? SCENE_FLY : SCENE_PLAYER));
        m4_changed = 1;
    }
    if (devprop_changed(&a->prop_m4load, v)) {
        const int pct = v[0] ? atoi(v) : 100;
        a->m4p.load_pct = pct < 10 ? 10 : (pct > 200 ? 200 : pct);
        m4_changed = 1;
    }
    if (devprop_changed(&a->prop_m4fill, v)) {
        const int n = v[0] ? atoi(v) : 0;
        a->m4p.fill_layers = n < 0 ? 0 : (n > 16 ? 16 : n);
        m4_changed = 1;
    }
    if (devprop_changed(&a->prop_m4tex, v)) { a->m4p.use_etc1 = strcmp(v, "565") != 0; m4_changed = 1; }
    if (devprop_changed(&a->prop_m4order, v)) { a->m4p.back_to_front = strcmp(v, "back") == 0; m4_changed = 1; }
    if (m4_changed) {
        LOGI("scene -> %s load %d%% fill %d tex %s order %s", a->scene == SCENE_M4 ? "m4" : (a->scene == SCENE_M3 ? "m3" : (a->scene == SCENE_FLY ? "fly" : "player")),
             a->m4p.load_pct, a->m4p.fill_layers, a->m4p.use_etc1 ? "etc1" : "565",
             a->m4p.back_to_front ? "back-to-front" : "front-to-back");
        app_reset_timing(a);
    }
    if (devprop_changed(&a->prop_gputime, v)) {
        a->gpu_time = v[0] ? (atoi(v) != 0) : 0;
        LOGI("GPU fence timing -> %s%s", a->gpu_time ? "on" : "off",
             (a->gpu_time && !a->egl.create_sync) ? " (EGL_KHR_fence_sync missing)" : "");
        app_reset_timing(a);
    }
    if (devprop_changed(&a->prop_maptest, v) && v[0] && atoi(v) != 0)
        map_selftest(a->android->activity->assetManager, "map.bin");
    if (devprop_changed(&a->prop_mapfail, v)) a->force_map_error = v[0] ? (atoi(v) != 0) : 0;
    if (devprop_changed(&a->prop_slopetest, v) && v[0] && atoi(v)) { player_selftest(); inventory_selftest(); weapons_selftest(); damage_selftest(); }
    if (devprop_changed(&a->prop_raybench, v) && v[0] && atoi(v)) app_raybench(a);
    if (devprop_changed(&a->prop_dummies, v)) {           /* debug.sr.dummies N: animated soldiers (M15) */
        int n = v[0] ? atoi(v) : 0;
        if (n < 0) n = 0;
        if (n > DEV_DUMMIES_MAX) n = DEV_DUMMIES_MAX;
        a->ndummies = n;
        a->dum_c[0] = a->game.player.x; a->dum_c[1] = a->game.player.y; a->dum_c[2] = a->game.player.z;
        for (int i = 0; i < n; ++i) {
            a->dum_ang[i] = (float)i * 1.047f;
            a->dum_vy[i] = 0.0f;
            a->dum_timer[i] = 0.3f * (float)i;
            a->dum_hp[i] = 100.0f;
            a->dum_dead[i] = 0.0f;
            anim_init(&a->dum_anim[i], i == 0 ? 180.0f : (float)(i * 60));
            dummy_place(a, i, 0.0f);
            memcpy(a->dum_prev[i], a->dum_pos[i], sizeof a->dum_pos[i]);
        }
        LOGI("dummies -> %d", n);
    }
    if (devprop_changed(&a->prop_orbit, v)) a->cam_orbit = v[0] ? strtof(v, NULL) : 0.0f;   /* degrees */
    if (devprop_changed(&a->prop_where, v) && v[0]) {     /* debug.sr.where <any new value>: log the player state */
        const Player *pl = &a->game.player;
        LOGI("where %s: pos %.2f %.2f %.2f yaw %.1f pitch %.1f ground %d crouch %d sprint %d jumps %u inv %d match %d t %.2f paused %d"
             " hp %.0f alive %d ctx %d", v, pl->x, pl->y, pl->z, a->game.yaw_deg, a->game.pitch_deg, pl->on_ground, a->crouched,
             a->controls.stick.sprint_lock, a->jumps, a->inv_open, (int)a->match, a->match_t, a->paused, a->health.hp,
             bots_alive(&a->bots), a->ctx_rebuilds);
    }
    if (devprop_changed(&a->prop_armed, v)) a->armed = v[0] ? atoi(v) != 0 : 0;   /* debug.sr.armed 1 */
    if (devprop_changed(&a->prop_posetest, v)) {
        char k[16] = "";
        float u = 0.5f;
        a->pt_kind = 0;
        if (v[0] && sscanf(v, "%15s %f", k, &u) >= 1) {
            static const char *const names[6] = { "swap", "reload", "shells", "punch", "slash", "drink" };
            for (int i = 0; i < 6; ++i) if (!strcmp(k, names[i])) a->pt_kind = (uint8_t)(i + 1);
            a->pt_u = u;
        }
    }
    if (devprop_changed(&a->prop_lootseed, v) && v[0] && a->world.info.ok)          /* debug.sr.lootseed N: re-roll */
        app_spawn_loot(a, (uint32_t)strtoul(v, NULL, 10));
    if (devprop_changed(&a->prop_lootstress, v) && v[0] && atoi(v) && a->world.info.ok) {   /* M16 gate: 100 items */
        LootState *l = &a->game.loot;
        const Player *pl = &a->game.player;
        const float yr = a->game.yaw_deg * 0.017453293f, fx = sinf(yr), fz = -cosf(yr);
        l->n = 0;
        const int first = atoi(v), few = first > 1;      /* lootstress N > 1: items N..N+4 in one close row */
        for (int i = 0; i < (few ? 5 : 100); ++i) {
            const float f = few ? 2.6f : 3.0f + (float)(i / 10) * 1.3f, s = few ? ((float)i - 2.0f) * 0.9f : ((float)(i % 10) - 4.5f) * 1.3f;
            LootItem *it = &l->items[l->n++];
            memset(it, 0, sizeof *it);                    /* no stale death-crate link (it hid the items) */
            it->x = pl->x + fx * f - fz * s;
            it->z = pl->z + fz * f + fx * s;
            it->y = world_height(&a->world, it->x, it->z);
            it->yaw_deg = (float)(i * 37 % 360);
            it->item = (uint8_t)(few ? 1 + (first - 1 + i) % (ITEM_COUNT - 1) : 1 + i % (ITEM_COUNT - 1));
            it->count = 1;
            it->flags = 0;
        }
        l->version++;
        LOGI("loot stress: 100 items in front of the player");
    }
    if (devprop_changed(&a->prop_gear, v)) {             /* debug.sr.gear "h v b": levels 0..3; '' = inventory */
        if (!v[0]) {
            a->gear_override = 0;
        } else {
            char *q = NULL;
            a->gear[0] = (int)strtol(v, &q, 10);
            a->gear[1] = (int)strtol(q, &q, 10);
            a->gear[2] = (int)strtol(q, &q, 10);
            a->gear_override = 1;
            LOGI("gear -> helmet %d vest %d backpack %d", a->gear[0], a->gear[1], a->gear[2]);
        }
    }
    if (devprop_changed(&a->prop_tp, v) && v[0] && a->world.info.ok) {   /* debug.sr.tp "x z": teleport the player */
        char *q = NULL;                                   /* "x z [yaw]", decimals allowed */
        const float x = strtof(v, &q);
        const float z = strtof(q, &q);
        const char *yq = q;
        const float yaw = strtof(yq, &q);
        if (q != yq) { a->game.yaw_deg = yaw; a->game.pitch_deg = 0.0f; }
        if (x >= 1.0f && z >= 1.0f && x <= 999.0f && z <= 999.0f) {
            Player *pl = &a->game.player;
            pl->x = pl->px = x;
            pl->z = pl->pz = z;
            pl->y = pl->py = world_height(&a->world, x, z);
            pl->vy = 0.0f;
            pl->on_ground = 1;
            if (a->match != MATCH_GROUND && a->match != MATCH_DROP) app_new_match(a, (uint32_t)clock_now_ns() ^ 0x5EEDF00Du);
            a->match = MATCH_GROUND;
            a->game.player_spawned = 1;
            anim_init(&a->panim, a->game.yaw_deg);
            a->land_t = 1e3f;
            LOGI("tp -> %.0f %.2f %.0f", x, pl->y, z);
        }
    }
    if (devprop_changed(&a->prop_botdump, v) && v[0]) {
        static const char *const k_st[] = { "WAIT", "LOOT", "ROAM", "DEAD", "GONE", "INVEST", "CHASE", "ATTACK", "FLEE" };
        for (int i = 0; i < a->bots.n; ++i) {
            const Bot *b = &a->bots.b[i];
            const float dx = b->goal[0] - b->p.x, dz = b->goal[2] - b->p.z;
            const int wa = b->inv.active != INV_NO_SLOT ? b->inv.weapon[b->inv.active] : 0;
            LOGI("bot %2d %s pos %.0f %.1f %.0f goal %.0fm pickups %d hp %.0f wpn %s %d+%d vest %d pack %d stuck %.0f", i,
                 k_st[b->state], b->p.x, b->p.y, b->p.z, sqrtf(dx * dx + dz * dz), b->pickups, b->health.hp,
                 wa ? item_label(wa) : "-", wa ? b->inv.mag[b->inv.active] : 0, wa ? b->inv.count[k_items[wa].ammo] : 0,
                 inv_level(b->inv.vest), inv_level(b->inv.pack), b->stuck_t);
        }
        LOGI("bots %s: alive %d, stuck events %d, teleports %d, t %.0f s, kills by player %d by bots %d, rays %d, shots %u, hp %.0f",
             v, bots_alive(&a->bots), a->bots.stuck_events, a->bots.teleports, a->match_t, a->bots.kills_by_player,
             a->bots.kills_by_bots, a->bots.rays, a->bots.shot_count, a->health.hp);
        LOGI("bots %s: hints %d, far duels %d, hunt %d (fallback guns %d), player at %.0f %.0f", v, a->bots.hints_sent,
             a->bots.duels_done, a->bots.hunt, a->bots.hunt_guns, a->game.player.x, a->game.player.z);
    }
    if (devprop_changed(&a->prop_god, v)) a->god = v[0] ? atoi(v) != 0 : 0;
    if (devprop_changed(&a->prop_ovl, v)) a->ovl_off = v[0] ? atoi(v) == 0 : 0;
    if (devprop_changed(&a->prop_ctxlost, v) && v[0] && a->egl.surface != EGL_NO_SURFACE)
        app_context_rebuild(a, "dev");     /* a real loss: destroying the context frees every GL object */
    if (devprop_changed(&a->prop_soak, v)) {
        a->soak = v[0] ? atoi(v) != 0 : 0;
        a->god = a->soak;
        a->soak_rng = 0x5EED2029u;
        a->soak_match = -1;
        LOGI("soak autopilot %s", a->soak ? "on (god mode)" : "off");
    }
    if (devprop_changed(&a->prop_matchtime, v) && v[0] && a->match != MATCH_MENU) a->match_t = strtof(v, NULL);
    if (devprop_changed(&a->prop_botkill, v) && v[0] && atoi(v) >= 0 && a->match != MATCH_MENU) {
        int left = bots_alive(&a->bots) - atoi(v);           /* kill until N bots are left */
        const float me[3] = { a->game.player.x, a->game.player.y, a->game.player.z };
        for (int i = 0; i < a->bots.n && left > 0; ++i) {
            Bot *b = &a->bots.b[i];
            if (b->state == BS_WAIT) { b->state = BS_GONE; a->bots.kills_by_player++; --left; continue; }
            if (bots_hit(&a->bots, i, &a->game, 1000.0f, ZONE_HEAD, BOT_PLAYER, me)) --left;
        }
        LOGI("botkill -> %d alive", bots_alive(&a->bots));
    }
    if (devprop_changed(&a->prop_botfight, v) && v[0] && atoi(v) > 0 && a->match == MATCH_GROUND) {
        static const uint8_t k_guns[4] = { ITEM_RIFLE, ITEM_SMG, ITEM_BULLPUP, ITEM_SHOTGUN };
        const int want = atoi(v) < a->bots.n ? atoi(v) : a->bots.n;
        for (int i = 0; i < want; ++i) {
            Bot *b = &a->bots.b[i];
            const float ang = (float)i * 6.2831853f / (float)want, rr = 18.0f + (float)(i % 3) * 6.0f;
            const float x = a->game.player.x + sinf(ang) * rr, z = a->game.player.z - cosf(ang) * rr;
            memset(&b->p, 0, sizeof b->p);
            b->p.x = b->p.px = x; b->p.z = b->p.pz = z;
            b->p.y = b->p.py = world_height(&a->world, x, z);
            b->p.on_ground = 1;
            health_reset(&b->health);
            inv_reset(&b->inv);
            const int gun = k_guns[i % 4];
            b->inv.weapon[0] = (uint8_t)gun;
            b->inv.active = 0;
            b->inv.mag[0] = k_weapons[item_weapon_index(gun)].mag;
            b->inv.count[k_items[gun].ammo] = 90;
            b->inv.vest = ITEM_VEST1; b->inv.vest_dur = (uint16_t)armour_max(ITEM_VEST1);
            b->state = BS_ROAM;
            b->target = -1;
            b->goal[0] = x; b->goal[1] = b->p.y; b->goal[2] = z;
            b->yaw = ang * 57.29578f + 180.0f;
            anim_init(&b->anim, b->yaw);
        }
        a->bots.hold = 0;
        LOGI("botfight -> %d armed bots round the player", want);
    }
    if (devprop_changed(&a->prop_botsnear, v) && !(v[0] && atoi(v) > 0)) a->bots.hold = 0;
    else if (v[0] && atoi(v) > 0 && a->match == MATCH_GROUND && !a->bots.hold) {
        const int want = atoi(v) < a->bots.n ? atoi(v) : a->bots.n;
        for (int i = 0; i < want; ++i) {
            Bot *b = &a->bots.b[i];
            const float ang = (float)i * 6.2831853f / (float)want, rr = 8.0f + (float)(i % 4) * 7.0f;
            const float x = a->game.player.x + sinf(ang) * rr, z = a->game.player.z - cosf(ang) * rr;
            if (b->state == BS_DEAD || b->state == BS_GONE) continue;
            memset(&b->p, 0, sizeof b->p);
            b->p.x = b->p.px = x; b->p.z = b->p.pz = z;
            b->p.y = b->p.py = world_height(&a->world, x, z);
            b->p.on_ground = 1;
            b->state = BS_ROAM;
            b->goal[0] = x; b->goal[1] = b->p.y; b->goal[2] = z;
            b->yaw = ang * 57.29578f + 180.0f;
            anim_init(&b->anim, b->yaw);
        }
        a->bots.hold = 1;
        LOGI("botsnear -> %d bots round the player (holding)", want);
    }
    if (devprop_changed(&a->prop_hurt, v) && v[0] && a->match == MATCH_GROUND) {
        char *q = NULL;
        const float dmg = strtof(v, &q), brg = strtof(q, &q);
        const char *zq = q;
        int zone = (int)strtol(zq, &q, 10);
        if (q == zq) zone = ZONE_TORSO;
        const float lost = damage_take(&a->health, &a->inv, dmg, zone, brg);
        LOGI("hurt -> %.1f lost, hp %.1f, helmet dur %u vest dur %u", lost, a->health.hp, a->inv.helmet_dur, a->inv.vest_dur);
    }
    if (devprop_changed(&a->prop_give, v) && v[0]) {     /* debug.sr.give "weapon [scope]" */
        char *q = NULL;
        const int wpn = (int)strtol(v, &q, 10);
        const int sc = (int)strtol(q, &q, 10);
        if (item_weapon_index(wpn) >= 0) {
            Inventory *iv = &a->inv;
            const int slot = iv->active != INV_NO_SLOT ? iv->active : 0;
            const WeaponDef *wd = &k_weapons[item_weapon_index(wpn)];
            iv->weapon[slot] = (uint8_t)wpn;
            iv->mag[slot] = wd->mag;
            iv->scope[slot] = (uint8_t)(inv_scope_fits(wpn, sc) ? sc : 0);
            iv->active = (uint8_t)slot;
            iv->pack = ITEM_PACK3;
            iv->count[k_items[wpn].ammo] = (uint16_t)(iv->count[k_items[wpn].ammo] + 120);
            LOGI("give -> %s scope %d", item_label(wpn), iv->scope[slot]);
        } else if (wpn > 0 && wpn < ITEM_COUNT && k_items[wpn].kind == IK_MELEE) {   /* the knife */
            a->inv.melee = (uint8_t)wpn;
            LOGI("give -> %s", item_label(wpn));
        } else if (wpn < 0) {                               /* "-1": empty hands */
            a->inv.active = INV_NO_SLOT;
            LOGI("give -> empty hands");
        } else if (wpn > 0 && wpn < ITEM_COUNT) {           /* "item count": meds, ammo, sights into the bag */
            a->inv.count[wpn] = (uint16_t)(a->inv.count[wpn] + (sc > 0 ? sc : 1));
            LOGI("give -> %d x %s", sc > 0 ? sc : 1, item_label(wpn));
        }
    }
    if (devprop_changed(&a->prop_drop, v) && v[0] && a->world.info.ok) {   /* debug.sr.drop "x z h" */
        char *q = NULL;
        const float x = strtof(v, &q);
        const float z = strtof(q, &q);
        const float hh = strtof(q, &q);
        if (x >= 1.0f && z >= 1.0f && x <= 999.0f && z <= 999.0f && hh > 1.0f) {
            if (a->match == MATCH_MENU) app_new_match(a, (uint32_t)clock_now_ns() ^ 0x5EEDF00Du);
            Player *pl = &a->game.player;
            memset(pl, 0, sizeof *pl);
            pl->x = pl->px = x;
            pl->z = pl->pz = z;
            pl->y = pl->py = world_height(&a->world, x, z) + hh;
            a->game.player_spawned = 1;
            a->match = MATCH_DROP;
            a->game.pitch_deg = -28.0f;
            descent_start(&a->descent, pl, &a->world);
            anim_init(&a->panim, a->game.yaw_deg);
            LOGI("drop -> %.1f %.1f %.1f", x, pl->y, z);
        }
    }
    if (devprop_changed(&a->prop_tex, v)) {
        a->force_565 = !strcmp(v, "etc1") ? 0 : !strcmp(v, "565") ? 1 : DETAIL_RGB565;
        if (a->rend.ready) {
            detail_tex_free(&a->rend.detail);
            detail_tex_load(&a->rend.detail, a->android->activity->assetManager, &a->caps, a->force_565);
        }
    }
    if (devprop_changed(&a->prop_bench, v) && v[0] && atoi(v) != 0) {
        LOGI("running CPU micro-benchmarks (the frame will stall)");
        m4_bench_run();
        app_reset_timing(a);
    }
}

/* Dev buttons act on PRESS (M2 lesson: toggle-on-release looked broken). */
static void app_dev_buttons(App *a)
{
    Controls *c = &a->controls;
    if (controls_pressed(c, BTN_DEV_RES)) {
        int i = a->res_index < 0 ? RES_DEFAULT_INDEX : a->res_index;
        i = (i + 1) % RES_LADDER_COUNT;
        app_set_resolution(a, k_ladder[i][0], k_ladder[i][1], i);
    }
    if (controls_pressed(c, BTN_DEV_PACE))
        app_set_pace(a, a->pacer.mode == PACE_HALF ? PACE_FULL : PACE_HALF);
    if (controls_pressed(c, BTN_DEV_LOAD)) {
        a->load_index = (a->load_index + 1) % DEV_LOAD_STEP_COUNT;
        a->load_ms = k_load_steps[a->load_index];
        LOGI("dev CPU load -> %d ms/frame", a->load_ms);
        app_reset_timing(a);
    }
    if (controls_pressed(c, BTN_DEV_VIZ)) {
        a->viz = !a->viz;
        LOGI("touch debug view -> %s", a->viz ? "on" : "off");
    }

    /* State shown on the buttons themselves. */
    StrBuf s;
    sb_init(&s, c->btn[BTN_DEV_RES].value, (int)sizeof c->btn[BTN_DEV_RES].value);
    sb_i32(&s, a->egl.width);
    sb_init(&s, c->btn[BTN_DEV_PACE].value, (int)sizeof c->btn[BTN_DEV_PACE].value);
    sb_str(&s, a->pacer.mode == PACE_HALF ? "HALF" : "FULL");
    sb_init(&s, c->btn[BTN_DEV_LOAD].value, (int)sizeof c->btn[BTN_DEV_LOAD].value);
    sb_i32(&s, a->load_ms);
    sb_init(&s, c->btn[BTN_DEV_VIZ].value, (int)sizeof c->btn[BTN_DEV_VIZ].value);
    sb_str(&s, a->viz ? "ON" : "OFF");
}
#endif

/* Map failed to load or validate: a full-screen message instead of a crash
 * (all builds). The game keeps running so the user can read it and leave. */
static void app_draw_map_error(App *a)
{
    int show = !a->world.info.ok;
#if SR_DEV_TOOLS
    show |= a->force_map_error;
#endif
    if (!show) return;
    Batch *b = &a->rend.batch;
    const float w = (float)a->egl.width, h = (float)a->egl.height;
    int ts = (a->egl.height + 90) / 180;
    if (ts < 2) ts = 2;
    const float sc = (float)ts, big = sc * 2.0f;
    const char *reason = a->world.info.ok ? "forced by debug.sr.mapfail" : a->world.info.error;
    batch_set_canvas(b, w, h);
    batch_rect(b, 0.0f, 0.0f, w, h, 0x101214F0u);
    const char *t1 = "MAP DATA ERROR", *t3 = "PLEASE REINSTALL SURVIVE ROYALE";
    batch_text(b, (w - batch_text_width(big, t1)) * 0.5f, h * 0.40f, big, 0xF26B5BFFu, t1);
    batch_text(b, (w - batch_text_width(sc, reason)) * 0.5f, h * 0.56f, sc, 0xF2F2F2FFu, reason);
    batch_text(b, (w - batch_text_width(sc, t3)) * 0.5f, h * 0.66f, sc, 0xF2C14EFFu, t3);
}

/* Debug fly camera (M6, until the player camera in M9): stick flies along the
 * view, drag looks, FIRE boosts x4, JUMP climbs, R descends. */
static void app_fly(App *a, float dts)
{
    if (!a->fly_init) {
        a->fly[0] = 500.0f; a->fly[2] = 520.0f;
        a->fly[1] = world_height(&a->world, a->fly[0], a->fly[2]) + 25.0f;
        a->fly_init = 1;
    }
    const Controls *c = &a->controls;
    const float y = a->game.yaw_deg * 3.14159265f / 180.0f, p = a->game.pitch_deg * 3.14159265f / 180.0f;
    const float fx = sinf(y) * cosf(p), fy = sinf(p), fz = -cosf(y) * cosf(p);
    const float rx = cosf(y), rz = sinf(y);
    const float sp = FLY_SPEED * (controls_held(c, BTN_FIRE) ? 4.0f : 1.0f) * dts;
    const float f = -c->stick.out_y, s = c->stick.out_x;
    a->fly[0] += (fx * f + rx * s) * sp;
    a->fly[1] += fy * f * sp;
    a->fly[2] += (fz * f + rz * s) * sp;
    if (controls_held(c, BTN_JUMP)) a->fly[1] += FLY_CLIMB * dts;
    if (controls_held(c, BTN_RELOAD)) a->fly[1] -= FLY_CLIMB * dts;
    for (int k = 0; k < 3; k += 2) {
        if (a->fly[k] < 0.0f) a->fly[k] = 0.0f;
        if (a->fly[k] > 1000.0f) a->fly[k] = 1000.0f;
    }
    const float ground = world_height(&a->world, a->fly[0], a->fly[2]) + FLY_MIN_AGL;
    if (a->fly[1] < ground) a->fly[1] = ground;
    if (a->fly[1] > FLY_MAX_Y) a->fly[1] = FLY_MAX_Y;
}

/* Touch -> controls -> game input. Runs once per rendered frame. */
/* M17: PICK UP prompt for the nearest item, weapon slots (tap = take in hand /
 * put away, hold = drop), backpack weight on BAG. No allocation, no printf. */
static void app_update_inventory(App *a, const Controls *c)
{
    const int64_t c0 = clock_thread_cpu_ns();
    Inventory *v = &a->inv;
    const Player *pl = &a->game.player;
    const float pos[3] = { pl->x, pl->y, pl->z };
    const float yr = a->game.yaw_deg * 0.017453293f;
    UiButton *pb = &a->controls.btn[BTN_PICKUP];
    int li = a->game.player_spawned && a->match == MATCH_GROUND ? loot_nearest(&a->game.loot, pl->x, pl->y, pl->z, sinf(yr), -cosf(yr), PICKUP_REACH_M) : -1;
    /* Death crates (user after milestone 3): PICK UP reads OPEN next to one; the panel lists what is inside. */
    if (a->crate_open) {
        const LootCrate *k = &a->game.loot.crates[a->crate_open - 1];
        const float dx = k->x - pl->x, dz = k->z - pl->z;
        if (!k->items || dx * dx + dz * dz > CRATE_CLOSE_M * CRATE_CLOSE_M || a->match != MATCH_GROUND) a->crate_open = 0;
    }
    const int crate = a->game.player_spawned && a->match == MATCH_GROUND && !a->crate_open
                    ? loot_crate_nearest(&a->game.loot, pl->x, pl->y, pl->z, CRATE_REACH_M) : -1;
    if (crate >= 0) {
        if (controls_pressed(c, BTN_PICKUP)) {
            a->crate_open = (uint8_t)(crate + 1);
            a->inv_open = 0; a->med_open = 0; a->map_open = 0;
        }
        li = -1;                                         /* the crate comes first */
    }
    if (c->panel_tap && a->panel_kind == PANEL_CRATE && a->crate_open) {
        int idx = -1;
        const int act = crateui_hit(&a->game.loot, a->crate_open - 1, c->tap_x, c->tap_y, &idx);
        if (act == CRATEUI_CLOSE) a->crate_open = 0;
        else if (act == CRATEUI_TAKE || act == CRATEUI_ALL) {
            int list[CRATEUI_MAX];
            const int n = act == CRATEUI_ALL ? loot_crate_items(&a->game.loot, a->crate_open - 1, list, CRATEUI_MAX) : 1;
            if (act == CRATEUI_TAKE) list[0] = idx;
            int got = 0;
            for (int q = 0; q < n; ++q) {
                const int kind = k_items[a->game.loot.items[list[q]].item].kind;
                if (act == CRATEUI_ALL && kind == IK_WEAPON && v->weapon[0] && v->weapon[1]) continue;   /* no swapping */
                const PickResult r = inv_pickup(v, &a->game.loot, list[q], pos, a->game.yaw_deg);
                got += r == PICK_ALL || r == PICK_PART;
            }
            if (got) sfx(a, SND_PICKUP, 0.6f, 1.0f);
        }
    }
    if (controls_pressed(c, BTN_PICKUP) && li >= 0 && !a->crate_open) {
        const int item = a->game.loot.items[li].item;
        const PickResult r = inv_pickup(v, &a->game.loot, li, pos, a->game.yaw_deg);
        if (r == PICK_ALL || r == PICK_PART) {                                  /* M30 */
            const int kind = k_items[item].kind;
            if (kind == IK_HELMET || kind == IK_VEST || kind == IK_PACK) sfx(a, SND_GEAR, 0.6f, 1.0f);
            else if (kind != IK_WEAPON) sfx(a, SND_PICKUP, 0.6f, 0.95f + 0.1f * sfx_rand(a));
        }
#if SR_DEV_TOOLS
        LOGI("pickup %s -> %s | slots %s / %s (hand %d) | helmet %d vest %d pack %d | load %.1f / %.0f", item_label(item),
             r == PICK_ALL ? "all" : (r == PICK_PART ? "part" : (r == PICK_FULL ? "bag full" : "none")),
             item_label(v->weapon[0]), item_label(v->weapon[1]), v->active == INV_NO_SLOT ? -1 : (int)v->active,
             inv_level(v->helmet), inv_level(v->vest), inv_level(v->pack), inv_weight(v), inv_capacity(v));
#else
        (void)item; (void)r;
#endif
        li = loot_nearest(&a->game.loot, pl->x, pl->y, pl->z, sinf(yr), -cosf(yr), PICKUP_REACH_M);
    }
    pb->visible = (uint8_t)((li >= 0 || crate >= 0) && !a->crate_open);
    if (crate >= 0 && !a->crate_open) {
        strncpy(pb->label, "OPEN", sizeof pb->label - 1);
        strncpy(pb->value, "CRATE", sizeof pb->value - 1);
    } else if (li >= 0) {
        const LootItem *it = &a->game.loot.items[li];
        StrBuf sb;
        sb_init(&sb, pb->value, (int)sizeof pb->value);
        sb_str(&sb, item_label(it->item));
        if (it->count > 1) { sb_char(&sb, ' '); sb_u32(&sb, it->count); }
        const int dup = k_items[it->item].kind == IK_MELEE && v->melee;    /* one knife */
        const int full = !dup && inv_room_for(v, it->item, it->count) == 0;
        strncpy(pb->label, dup ? "HAVE KNIFE" : (full ? "BAG FULL" : "PICK UP"), sizeof pb->label - 1);
    }
    /* Weapon slots: release = take in hand / put away; hold SLOT_DROP_HOLD_S = drop. */
    for (int k = 0; k < 2; ++k) {
        const ButtonId id = k ? BTN_SLOT2 : BTN_SLOT1;
        UiButton *sbn = &a->controls.btn[id];
        if (controls_held(c, id)) {
            a->slot_hold[k] += 1.0f / 57.4f;
            if (a->slot_hold[k] >= SLOT_DROP_HOLD_S && !a->slot_dropped[k] && v->weapon[k]) {
                inv_drop_weapon(v, &a->game.loot, k, pos, a->game.yaw_deg);
                a->slot_dropped[k] = 1;
            }
        }
        if ((c->released_mask >> id) & 1u) {
            if (!a->slot_dropped[k] && v->weapon[k]) v->active = v->active == k ? INV_NO_SLOT : (uint8_t)k;
            a->slot_hold[k] = 0.0f;
            a->slot_dropped[k] = 0;
        }
        {   /* the slot shows the gun's rounds: loaded / in the bag (user: no separate counter) */
            StrBuf vs;
            sb_init(&vs, sbn->value, (int)sizeof sbn->value);
            if (v->weapon[k]) {
                sb_u32(&vs, v->mag[k]);
                sb_char(&vs, '/');
                sb_u32(&vs, v->count[k_items[v->weapon[k]].ammo]);
            }
        }
        sbn->icon = (uint8_t)(v->weapon[k] ? item_weapon_index(v->weapon[k]) + 1 : 0);
        sbn->active = (uint8_t)(v->active == k);
    }
    /* M19 inventory panel: BAG toggles it; taps on it drop things or close it. */
    if (controls_pressed(c, BTN_BAG)) a->inv_open ^= 1u;
    /* Taps go to the panel the touch was routed to (laid out last frame), whatever opened or closed since. */
    if (c->panel_tap && a->panel_kind == PANEL_MAP && a->map_open) {   /* map: a tap sets the marker, a tap on it clears it */
        float wx, wz;
        if (mapui_full_to_world(c->tap_x, c->tap_y, &wx, &wz)) {
            const float k = MAPFULL_S / 1000.0f, dx = (wx - a->marker_x) * k, dz = (wz - a->marker_z) * k;
            if (a->marker && dx * dx + dz * dz < MAP_MARKER_HIT * MAP_MARKER_HIT) a->marker = 0;
            else { a->marker = 1; a->marker_x = wx; a->marker_z = wz; }
        }
    }
    if (c->panel_tap && a->panel_kind == PANEL_INV && a->inv_open) {
        InvEntry e;
        const int act = invui_hit(v, c->tap_x, c->tap_y, &e);
        if (act == INVUI_CLOSE) a->inv_open = 0;
        else if (act == INVUI_DETACH) {
            inv_detach_scope(v, &a->game.loot, e.index, pos, a->game.yaw_deg);   /* user: the sight off the gun */
        } else if (act == INVUI_FIT) {
            inv_fit_scope(v, e.item);                      /* M22: sight from the bag onto the gun in hand */
        } else if (act == INVUI_DROP) {
            if (e.kind == INVE_WEAPON) inv_drop_weapon(v, &a->game.loot, e.index, pos, a->game.yaw_deg);
            else if (e.kind == INVE_GEAR) inv_drop_gear(v, &a->game.loot, e.index, pos, a->game.yaw_deg);
            else inv_drop_stack(v, &a->game.loot, e.item, pos, a->game.yaw_deg);
#if SR_DEV_TOOLS
            LOGI("inventory: dropped %s", item_label(e.item));
#endif
        }
    }
    /* Med picker (user after milestone 3): MED is a square holding one med - a press uses it; its arrow strip
     * on top opens / closes the list of the meds in the bag; a tap in the list uses that med (if it can be used
     * now) and puts it on MED. MED is CANCEL while one is in use. */
    {
        int cnt[HUD_MEDS], total = 0;
        for (int i = 0; i < HUD_MEDS; ++i) { cnt[i] = (int)v->count[k_med_items[i]]; total += cnt[i]; }
        if (!a->med_sel || !v->count[a->med_sel]) {        /* the med on MED ran out: the next one carried */
            a->med_sel = 0;
            for (int i = 0; i < HUD_MEDS && !a->med_sel; ++i) if (cnt[i]) a->med_sel = k_med_items[i];
        }
        int others = 0;                                    /* the list shows only the meds NOT on MED (user) */
        for (int i = 0; i < HUD_MEDS; ++i) {
            if (k_med_items[i] == a->med_sel) cnt[i] = 0;
            others += cnt[i];
        }
        if (c->panel_tap && a->panel_kind == PANEL_MED && a->med_open) {
            const int hit = hud_medcol_hit(a->medcol_cnt, c->tap_x, c->tap_y);
#if SR_DEV_TOOLS
            LOGI("med column: tap %.0f %.0f -> slot %d (usable %d, hp %.0f)", c->tap_x, c->tap_y, hit,
                 hit >= 0 ? health_can_use(&a->health, v, k_med_items[hit]) : 0, a->health.hp);
#endif
            if (hit == HUD_MEDCOL_CLOSE) {
                a->med_open = 0;
            } else if (hit >= 0 && !health_can_use(&a->health, v, k_med_items[hit])) {
                a->med_sel = k_med_items[hit];             /* cannot be used now: it just goes on MED */
                a->med_open = 0;
            } else if (hit >= 0) {
                a->med_sel = k_med_items[hit];
                a->w_med_item = k_med_items[hit];
                a->med_open = 0;
                if (a->controls.stick.sprint_lock) {       /* choosing a med stops the auto-run (it would cancel it) */
                    Joystick *js = &a->controls.stick;
                    js->sprint_lock = 0;
                    js->out_x = js->out_y = 0.0f;
                    js->knob_x = js->base_x;
                    js->knob_y = js->base_y;
                    a->gin.sprint = 0;
                    a->gin.move_x = a->gin.move_y = 0.0f;
                }
            }                                              /* greyed slot or a gap: nothing */
        }
        if (controls_pressed(c, BTN_MED)) {
            const UiButton *mbp = &a->controls.btn[BTN_MED];
            const int on_tab = mbp->last_y < mbp->y + CTRL_MED_TAB_H + 4.0f;     /* the arrow strip */
            if (a->med_btn_cancel) a->w_med = 1;           /* CANCEL */
            else if (on_tab || a->med_open) {
                if (a->med_open) a->med_open = 0;
                else if (others > 0) { a->med_open = 1; a->inv_open = 0; a->map_open = 0; }
            } else if (a->med_sel && health_can_use(&a->health, v, a->med_sel)) {
                a->w_med_item = a->med_sel;                /* the med on MED */
            }
        }
        /* the bag or the map opening (or a med starting) closes the column */
        if (total == 0 || others == 0 || a->health.med || a->w_med_item || a->map_open || a->inv_open || a->match != MATCH_GROUND)
            a->med_open = 0;
        UiButton *mb = &a->controls.btn[BTN_MED];
        if (!a->med_btn_cancel) {                          /* the count is drawn on the square (hud_top) */
            mb->value[0] = '\0';
            mb->active = 0;
        }
        memcpy(a->medcol_cnt, cnt, sizeof cnt);
        if (a->med_open || a->med_btn_cancel) pb->visible = 0;   /* PICK UP sits under the column / CANCEL */
    }
    if (a->inv_open || a->map_open || a->med_open) a->crate_open = 0;
    a->controls.panel_open = a->inv_open || a->map_open || a->med_open || a->crate_open;
    a->panel_kind = a->map_open ? PANEL_MAP : (a->inv_open ? PANEL_INV : (a->med_open ? PANEL_MED : (a->crate_open ? PANEL_CRATE : PANEL_NONE)));
    if (a->map_open) {
        a->controls.panel_x = MAPFULL_X; a->controls.panel_y = MAPFULL_Y;
        a->controls.panel_w = MAPFULL_S; a->controls.panel_h = MAPFULL_S;
        pb->visible = 0;
        a->controls.btn[BTN_OPEN].visible = 0;
    } else if (a->med_open) {
        float r[4];
        hud_medcol_rect(a->medcol_cnt, r);
        a->controls.panel_x = r[0]; a->controls.panel_y = r[1];
        a->controls.panel_w = r[2]; a->controls.panel_h = r[3];
    } else {
        a->controls.panel_x = INVUI_X; a->controls.panel_y = INVUI_Y;
        a->controls.panel_w = INVUI_W; a->controls.panel_h = INVUI_H;
    }
    a->controls.btn[BTN_BAG].active = a->inv_open;
    if (a->inv_open) { pb->visible = 0; a->controls.btn[BTN_OPEN].visible = 0; }
    a->controls.btn[BTN_BAG].value[0] = '\0';           /* the load is BAG's rim (hud_top) */
    a->inv_cpu_acc_ns += clock_thread_cpu_ns() - c0;
    PF_ADD(a, PF_LOOT, clock_thread_cpu_ns() - c0);
}

static void app_update_input(App *a)
{
    const int64_t c0 = clock_thread_cpu_ns();
    app_phase_buttons(a);
    controls_update(&a->controls, &a->input);
#if SR_DEV_TOOLS
    app_dev_buttons(a);
#endif
    const Controls *c = &a->controls;
    {   /* M30: a soft click on menu buttons */
        static const uint8_t k_ui[] = { BTN_PLAY, BTN_SETTINGS, BTN_SET_BACK, BTN_SET0, BTN_SET1, BTN_SET2, BTN_SET3, BTN_SET4,
                                        BTN_SET5, BTN_SET6, BTN_RESUME, BTN_HOME, BTN_RESTART, BTN_PAUSE, BTN_BAG };
        for (unsigned i = 0; i < sizeof k_ui; ++i)
            if (controls_pressed(c, (ButtonId)k_ui[i])) { sfx(a, SND_UI, SFX_UI, 1.0f); break; }
    }
    a->gin.move_x = c->stick.out_x;
    a->gin.move_y = c->stick.out_y;
    a->gin.sprint = c->stick.sprint_lock;
    a->gin.fire_held = (uint8_t)controls_held(c, BTN_FIRE);
#if SR_DEV_TOOLS
    if (a->soak && !a->settings_open && !a->paused && app_soak_pilot(a)) return;
#endif
    if (controls_pressed(c, BTN_FIRE)) a->w_fire_pressed = 1;        /* M22: consumed by the next sim step */
    if (controls_pressed(c, BTN_RELOAD)) a->w_reload = 1;
    if (controls_pressed(c, BTN_ADS)) a->w_scope = 1;                /* the SCOPE button */
    if (a->settings_open) {                                /* M28 settings page */
        app_settings_input(a);
        return;
    }
    if (a->match == MATCH_MENU && controls_pressed(c, BTN_SETTINGS)) { a->settings_open = 1; return; }
    if (a->paused) {                                       /* M27 pause menu */
        if (controls_pressed(c, BTN_SETTINGS)) {
            a->settings_open = 1;
        } else if (controls_pressed(c, BTN_RESUME)) {
            a->paused = 0;
            a->w_fire_pressed = a->w_reload = a->w_scope = a->w_med = a->w_med_item = 0;
            a->gin.jump_pressed = 0;
            LOGI("match: resumed");
        } else if (controls_pressed(c, BTN_RESTART)) {
            a->paused = 0;
            app_start_flight(a);
        } else if (controls_pressed(c, BTN_HOME)) {
            app_go_home(a);
        }
        return;                                            /* nothing else reacts while paused */
    }
    if (a->match == MATCH_DEAD || a->match == MATCH_OVER) {   /* M27 end screens */
        if (controls_pressed(c, BTN_RESTART)) { app_start_flight(a); return; }
        if (controls_pressed(c, BTN_HOME)) { app_go_home(a); return; }
    }
    if (app_can_pause(a) && controls_pressed(c, BTN_PAUSE)) {
        a->paused = 1;
        a->wctl.scoped = 0;
        a->controls.stick.sprint_lock = 0;
        LOGI("match: paused");
        return;
    }
    if (controls_pressed(c, BTN_MAP)) a->map_open ^= 1u;
    if (a->match == MATCH_MENU && controls_pressed(c, BTN_PLAY) && a->world.info.ok) app_start_flight(a);
    if (a->match == MATCH_FLIGHT && controls_pressed(c, BTN_HELI_JUMP)) a->heli_jump = 1;
    if (a->match == MATCH_DROP && controls_pressed(c, BTN_CHUTE) && !a->descent.chute) {
        a->descent.chute = 1;                              /* open early (M21) */
        LOGI("match: parachute opened at %.0f m", a->descent.height);
    }
    /* Doors (M13b): OPEN / CLOSE appears next to the nearest door. */
    {
        const Player *pl = &a->game.player;
        const int door = a->game.player_spawned && a->match == MATCH_GROUND ? door_nearest(&a->game, &a->world, pl->x, pl->y, pl->z) : -1;
        UiButton *ob = &a->controls.btn[BTN_OPEN];
        if (controls_pressed(c, BTN_OPEN) && door >= 0) {
            door_toggle(&a->game, &a->world, door);
            sfx(a, SND_DOOR, 0.6f, 0.9f + 0.2f * sfx_rand(a));                  /* M30 */
        }
        ob->visible = (uint8_t)(door >= 0);
        if (door >= 0) {
            const char *lbl = a->game.door_open[door] ? "CLOSE" : "OPEN";
            ob->glyph = (uint8_t)((a->game.door_open[door] ? UBI_DOOR_CLOSE : UBI_DOOR_OPEN) + 1);
            strncpy(ob->label, lbl, sizeof ob->label - 1);
            ob->label[sizeof ob->label - 1] = '\0';
        }
    }
    app_update_inventory(a, c);
#if SR_DEV_TOOLS
    if (controls_pressed(c, BTN_FIRE)) a->fire_ray_pending = 1;    /* dev ray readout (M12) */
#endif
    /* M19 crouch: tap toggles; engaging the sprint lock or JUMP stands up (JUMP from a crouch only stands).
     * CROUCH while locked keeps moving at crouch speed; standing up sprints on (user). */
    if (c->stick.sprint_lock && !a->lock_prev) a->crouched = 0;
    a->lock_prev = c->stick.sprint_lock;
    if (controls_pressed(c, BTN_CROUCH)) a->crouched ^= 1u;
    if (controls_pressed(c, BTN_JUMP)) {
        /* VAULT works from a crouch too (after M31: it only stood up before) */
        const int vault = a->crouched && player_can_vault(&a->game.player, &a->world, a->game.yaw_deg);
        if (a->crouched && !vault) a->crouched = 0;
        else { a->crouched = 0; a->gin.jump_pressed = 1; a->jumps++; }  /* latched */
    }
    a->gin.crouch = a->crouched;
    if (a->crouched) a->gin.sprint = 0;
    a->controls.btn[BTN_CROUCH].active = a->crouched;
    {   /* per frame: low latency; slower through a magnified sight */
        const Inventory *iv = &a->inv;
        float k = 1.0f;
        if (a->wctl.scope_k > 0.0f && iv->active != INV_NO_SLOT && iv->weapon[iv->active]) {
            const float f = weapon_scope_fov(iv->weapon[iv->active], iv->scope[iv->active]);
            k = 1.0f + (f / VIEW_FOV_DEG - 1.0f) * a->wctl.scope_k;
        }
        k *= a->look_sens;                                 /* M28 setting */
        if (!a->paused && !a->settings_open) game_apply_look(&a->game, c->look_dx * k, c->look_dy * k);
    }

    {
        const int64_t in_ns = (clock_thread_cpu_ns() - c0) + input_take_cpu_ns(&a->input);
        a->in_cpu_acc_ns += in_ns;
        PF_ADD(a, PF_INPUT, in_ns);
    }
    a->in_cpu_n++;
}

/* ---- Frame ------------------------------------------------------------------ */

static void app_log_perf(App *a, int64_t now)
{
    FrameSummary s;
    frame_stats_summarize(&a->stats, now, &s);
    uint32_t pss_kb = 0;
    float sub_ms = 0.0f;
#if FEATURE_PERF_OVERLAY
    pss_kb = a->mem.pss_kb;
#endif
#if SR_DEV_TOOLS
    sub_ms = a->sub_ms;
#endif
    LOGP("fps %.1f frames %u | interval mean %.2f p50 %.2f p99 %.2f max %.2f ms | missed %u | "
         "cpu %.2f/%.2f prep %.2f/%.2f swap %.2f/%.2f sub %.2f ms | draws %u tris %u | pss %u KB | "
         "%dx%d swap %d pace %s%s load %d | P %.3f ms",
         s.fps, s.frames, s.mean_ms, s.p50_ms, s.p99_ms, s.max_ms, s.missed,
         s.cpu_avg_ms, s.cpu_max_ms, s.prep_avg_ms, s.prep_max_ms, s.swap_avg_ms, s.swap_max_ms, sub_ms,
         a->rend.last.draws, a->rend.last.tris, pss_kb,
         a->egl.width, a->egl.height, a->swap_interval, pacer_mode_str(a->pacer.mode),
         (a->pacer.mode == PACE_HALF && a->pacer.use_present_time && a->egl.presentation_time) ? "+pt" : "",
         a->load_ms, ns_to_ms(a->pacer.period_ns));
#if SR_DEV_TOOLS && FEATURE_AUDIO
    if (a->audio) {
        AudioStats as;
        audio_stats(a->audio, &as);
        LOGP("audio: mix %.3f ms per frame (worst buffer %.3f), voices max %d, plays %u, dropped %u, callbacks %u | "
             "game-side %.3f ms/frame",
             as.mix_ms_per_frame, as.mix_ms_max, as.voices_max, as.plays, as.dropped, as.callbacks,
             a->sfx_frames ? ns_to_ms(a->sfx_cpu_ns) / (float)a->sfx_frames : 0.0f);
        a->sfx_cpu_ns = 0;
        a->sfx_frames = 0;
    }
#endif
#if SR_DEV_TOOLS
    if (a->pf_frames) {     /* M31: mean / worst frame per subsystem (thread CPU ms) */
        const float n = (float)a->pf_frames;
#define PF_M(i) (ns_to_ms(a->pf_sum[i]) / n), ns_to_ms(a->pf_max[i])
        LOGP("prof: in %.3f/%.3f sim %.3f/%.3f bots %.3f/%.3f perc %.3f/%.3f loot %.3f/%.3f scene %.3f/%.3f "
             "act %.3f/%.3f ldraw %.3f/%.3f hud %.3f/%.3f ovl %.3f/%.3f sfx %.3f/%.3f swap %.3f/%.3f total %.3f/%.3f | "
             "rays %.1f/%u draws max %u tris max %u (terrain %u soldiers %u loot %u fx %u hud %u) | match %d t %.0f alive %d",
             PF_M(PF_INPUT), PF_M(PF_SIM), PF_M(PF_BOTS), PF_M(PF_PERC), PF_M(PF_LOOT), PF_M(PF_SCENE), PF_M(PF_ACTORS), PF_M(PF_LOOTDRAW),
             PF_M(PF_HUD), PF_M(PF_OVERLAY), PF_M(PF_SFX), PF_M(PF_SWAP), PF_M(PF_TOTAL),
             (float)a->pf_rays_sum / n, a->pf_rays_max, a->pf_draws_max, a->pf_tris_max, a->pf_tri[0], a->pf_tri[1],
             a->pf_tri[2], a->pf_tri[3], a->pf_tri[4], (int)a->match, a->match_t,
             bots_alive(&a->bots));
#undef PF_M
        memset(a->pf_sum, 0, sizeof a->pf_sum);
        memset(a->pf_max, 0, sizeof a->pf_max);
        a->pf_frames = a->pf_draws_max = a->pf_tris_max = a->pf_rays_max = 0;
        a->pf_rays_sum = 0;
    }
    if (a->gpu_n) {
        LOGP("gpu: frame work %.2f/%.2f ms (avg/max over %u frames, fence-timed)",
             ns_to_ms(a->gpu_acc_ns) / (float)a->gpu_n, ns_to_ms(a->gpu_max_ns), a->gpu_n);
        a->gpu_acc_ns = a->gpu_max_ns = 0;
        a->gpu_n = 0;
    }
#endif
    const InputStats *is = &a->input.stats;
    LOGP("input: active %d max %u | motion %u downs %u ups %u cancels %u stale %u dropped %u",
         input_active_count(&a->input), is->max_active, is->motion_events,
         is->downs, is->ups, is->cancels, is->stale, is->dropped);

    /* Refine the vsync estimate from clean full-rate windows. */
    if (a->pacer.mode == PACE_FULL && a->swap_interval == 1 && a->load_ms == 0 &&
        s.missed == 0 && s.frames >= 100) {
        const int64_t mean_ns = (int64_t)((double)s.mean_ms * 1.0e6);
        if (pacer_update_period(&a->pacer, mean_ns))
            LOGI("vsync period estimate -> %.3f ms (%.2f Hz)", s.mean_ms, 1000.0f / s.mean_ms);
    }
    frame_stats_new_window(&a->stats, now);
}

/* M15: pose, bones and one draw per soldier (player + dev dummies). */
static float ground_below(const World *w, float x, float y, float z)
{
    float g = world_height(w, x, z);
    const float f = collide_floor_top(w, x, z, y + COLL_STEP_M);
    return f > g ? f : g;
}

#define RAY_HIT_SOLDIER 9

/* ---- M30 sound effects ------------------------------------------------------ */
static float sfx_rand(App *a)                     /* 0..1 */
{
    a->sfx_rng = a->sfx_rng * 1664525u + 1013904223u;
    return (float)(a->sfx_rng >> 8) * (1.0f / 16777216.0f);
}

static void sfx(App *a, int snd, float gain, float rate)
{
    audio_play(a->audio, snd, gain, gain, rate);
}

/* Positional: full level within ref_m, then 1/distance, fading out towards max_m; panned by the
 * bearing from the camera's view direction. */
static void sfx_at(App *a, int snd, const float p[3], float gain, float ref_m, float max_m, float rate)
{
    if (!a->audio) return;
    const float dx = p[0] - a->lis[0], dy = p[1] - a->lis[1], dz = p[2] - a->lis[2];
    const float d = sqrtf(dx * dx + dy * dy + dz * dz);
    if (d >= max_m) return;
    float g = gain * (d < ref_m ? 1.0f : ref_m / d);
    const float edge = (max_m - d) / (0.25f * max_m);
    if (edge < 1.0f) g *= edge;
    const float yr = a->lis_yaw * 0.017453293f;
    const float hd = sqrtf(dx * dx + dz * dz);
    const float pan = hd > 0.5f ? 0.8f * (dx * cosf(yr) + dz * sinf(yr)) / hd : 0.0f;
    audio_play(a->audio, snd, g * sqrtf(1.0f - pan), g * sqrtf(1.0f + pan), rate);
}

/* A gunshot heard at p: the gun's own report nearby, the distant one beyond SFX_SHOT_NEAR_M. */
static void sfx_shot_at(App *a, int weapon, const float p[3])
{
    const float dx = p[0] - a->lis[0], dz = p[2] - a->lis[2];
    const float d = sqrtf(dx * dx + dz * dz);
    const float rate = 0.96f + 0.08f * sfx_rand(a);
    if (d < SFX_SHOT_NEAR_M) {
        sfx_at(a, SND_SHOT_VIPER + weapon, p, SFX_SHOT_BOT, SFX_SHOT_REF_M, SFX_SHOT_NEAR_M * 1.4f, rate);
    } else {
        static const uint8_t k_far[11] = { SND_FAR_LIGHT, SND_FAR_LIGHT, SND_FAR_LIGHT, SND_FAR_LIGHT, SND_FAR_MEDIUM,
                                           SND_FAR_MEDIUM, SND_FAR_HEAVY, SND_FAR_HEAVY, SND_FAR_HEAVY, SND_FAR_HEAVY,
                                           SND_FAR_HEAVY };
        sfx_at(a, k_far[weapon < 11 ? weapon : 4], p, SFX_SHOT_BOT, SFX_SHOT_REF_M, SFX_SHOT_FAR_MAX_M, rate);
    }
}

static void sfx_step_at(App *a, const float p[3], int indoors, float gain, int self)
{
    int snd;
    if (indoors) snd = sfx_rand(a) < 0.5f ? SND_STEP_FLOOR1 : SND_STEP_FLOOR2;
    else snd = SND_STEP_GRASS1 + (int)(sfx_rand(a) * 2.999f);
    const float rate = 0.92f + 0.16f * sfx_rand(a);
    if (self) sfx(a, snd, gain, rate);
    else sfx_at(a, snd, p, gain, SFX_STEP_REF_M, SFX_STEP_MAX_M, rate);
}

/* Footsteps by distance walked: one step per stride (longer when running). */
static int sfx_stride(float *acc, const Player *p, float sdt)
{
    if (!p->on_ground || p->vaulting) { *acc = 0.0f; return 0; }
    const float dx = p->x - p->px, dz = p->z - p->pz;
    const float dist = sqrtf(dx * dx + dz * dz);
    if (dist > 2.0f) { *acc = 0.0f; return 0; }          /* teleported */
    *acc += dist;
    const float stride = dist / sdt > 4.6f ? SFX_STRIDE_RUN_M : SFX_STRIDE_WALK_M;
    if (*acc < stride) return 0;
    *acc -= stride;
    if (*acc > stride) *acc = 0.0f;
    return 1;
}

static int sfx_indoors(const App *a, const Player *p)
{
    return p->y > world_height(&a->world, p->x, p->z) + 0.25f;   /* on a floor, a roof or stairs */
}

/* Per frame: the listener, the looping channels (helicopter, wind, ambience) and weapon swaps. */
static void app_sound_frame(App *a, const float cam[3])
{
    if (!a->audio) return;
    const int64_t c0 = clock_thread_cpu_ns();
    memcpy(a->lis, cam, sizeof a->lis);
    a->lis_yaw = a->game.yaw_deg;
    const int quiet = a->paused || a->settings_open;
    float heli = 0.0f, hl = 0.0f, hr = 0.0f, wind = 0.0f, wrate = 1.0f, amb = 0.0f;
    if (!quiet && a->match == MATCH_FLIGHT) {
        hl = hr = heli = SFX_HELI_CABIN;
    } else if (!quiet && (a->match == MATCH_DROP || (a->match == MATCH_GROUND && a->match_t < 90.0f))) {
        float hp[3];                                   /* the helicopter flies on after the jump */
        flight_pos(&a->flight, 1.0f, hp);
        const float dx = hp[0] - cam[0], dy = hp[1] - cam[1], dz = hp[2] - cam[2];
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        heli = SFX_HELI_OUT * (d < SFX_HELI_REF_M ? 1.0f : SFX_HELI_REF_M / d);
        if (heli < 0.01f) heli = 0.0f;
        const float yr = a->lis_yaw * 0.017453293f, hd = sqrtf(dx * dx + dz * dz);
        const float pan = hd > 0.5f ? 0.7f * (dx * cosf(yr) + dz * sinf(yr)) / hd : 0.0f;
        hl = heli * sqrtf(1.0f - pan);
        hr = heli * sqrtf(1.0f + pan);
    }
    if (!quiet && a->match == MATCH_DROP) {
        if (a->descent.chute) { wind = SFX_WIND_CHUTE; wrate = 0.85f; }
        else {
            const float v = sqrtf(a->descent.vh * a->descent.vh + a->descent.vy * a->descent.vy);
            const float k = v / 60.0f;
            wind = SFX_WIND_FALL * (0.45f + 0.55f * (k > 1.0f ? 1.0f : k));
            wrate = 1.0f + 0.25f * (k > 1.0f ? 1.0f : k);
        }
    }
    if (!quiet && (a->match == MATCH_GROUND || a->match == MATCH_MENU)) amb = SFX_AMBIENT;
    audio_loop(a->audio, AUDIO_LOOP_HELI, SND_HELI_LOOP, hl, hr, 1.0f);
    audio_loop(a->audio, AUDIO_LOOP_WIND, SND_WIND_LOOP, wind, wind, wrate);
    audio_loop(a->audio, AUDIO_LOOP_AMBIENT, SND_WIND_LOOP, amb, amb, 0.75f);
    /* taking a gun in hand */
    const int held = a->inv.active == INV_NO_SLOT ? ITEM_NONE : a->inv.weapon[a->inv.active];
    if (held != a->snd_weapon && held != ITEM_NONE && a->match == MATCH_GROUND) sfx(a, SND_EQUIP_GUN, 0.5f, 1.0f);
    a->snd_weapon = (uint8_t)held;
    if (a->descent.chute && !a->snd_chute && a->match == MATCH_DROP) sfx(a, SND_CHUTE_OPEN, 0.9f, 1.0f);
    a->snd_chute = (uint8_t)a->descent.chute;
    a->sfx_cpu_ns += clock_thread_cpu_ns() - c0;
    PF_ADD(a, PF_SFX, clock_thread_cpu_ns() - c0);
    a->sfx_frames++;
}

/* M23: a shot against the soldiers in front of the first wall (dev dummies now; bots from M24). */
static void app_shot_soldiers(App *a, const float o[3], const float d[3], float max_t, float to[3], int *kind)
{
    {   /* M24: bots (armour counts) */
        int bb = -1, bz = 0;
        float bbt = max_t;
        for (int i = 0; i < a->bots.n; ++i) {
            const Bot *b = &a->bots.b[i];
            if (!bot_active(b)) continue;
            const float feet[3] = { b->p.x, b->p.y, b->p.z };
            float t;
            int z;
            if (soldier_ray(o, d, feet, 0.0f, bbt, &t, &z)) { bb = i; bbt = t; bz = z; }
        }
        if (bb >= 0) {
            const Inventory *v = &a->inv;
            const int w = item_weapon_index(v->weapon[v->active]);
            const float me[3] = { a->game.player.x, a->game.player.y, a->game.player.z };
            const int killed = bots_hit(&a->bots, bb, &a->game, damage_base(w, bbt, bz), bz, BOT_PLAYER, me);
            for (int i = 0; i < 3; ++i) to[i] = o[i] + d[i] * bbt;
            *kind = RAY_HIT_SOLDIER;
            a->hitmark_t = HITMARK_S;
            a->hitmark_head = (uint8_t)(bz == ZONE_HEAD);
            a->hitmark_kill = (uint8_t)killed;
            if (killed) LOGI("match: bot %d down (%d left)", bb, bots_alive(&a->bots));
            max_t = bbt;
        }
    }
#if SR_DEV_TOOLS
    int best = -1, zone = 0;
    float bt = max_t;
    for (int i = 0; i < a->ndummies; ++i) {
        if (a->dum_hp[i] <= 0.0f) continue;
        float t;
        int z;
        if (soldier_ray(o, d, a->dum_pos[i], i == 3 ? 1.0f : 0.0f, bt, &t, &z)) { best = i; bt = t; zone = z; }
    }
    if (best < 0) return;
    const Inventory *v = &a->inv;
    const int w = item_weapon_index(v->weapon[v->active]);
    a->dum_hp[best] -= damage_base(w, bt, zone);         /* dummies wear no armour */
    for (int i = 0; i < 3; ++i) to[i] = o[i] + d[i] * bt;
    *kind = RAY_HIT_SOLDIER;
    a->hitmark_t = HITMARK_S;
    a->hitmark_head = (uint8_t)(zone == ZONE_HEAD);
    a->hitmark_kill = 0;
    if (a->dum_hp[best] <= 0.0f) { a->dum_hp[best] = 0.0f; a->dum_dead[best] = DUMMY_RESPAWN_S; a->hitmark_kill = 1; }
#else
    (void)a; (void)o; (void)d; (void)max_t; (void)to; (void)kind;
#endif
}

/* M23: meds, fall damage, death (one sim step on the ground). */
static void app_health_step(App *a, float sdt)
{
    Player *pl = &a->game.player;
    Health *h = &a->health;
    if (pl->impact > 4.0f) sfx(a, SND_LAND, pl->impact > 9.0f ? 0.9f : 0.45f, 1.0f);   /* M30 */
    if (pl->impact > FALL_SAFE_MPS) {                    /* fall damage: no armour, no direction */
        h->hp -= (pl->impact - FALL_SAFE_MPS) * FALL_DMG_PER_MPS;
        if (h->hp <= 0.0f) a->fell = 1;
        if (h->hp < 0.0f) h->hp = 0.0f;
        health_cancel(h);
    }
    pl->impact = 0.0f;
    if (a->w_med && h->med) health_cancel(h);            /* CANCEL */
    if (a->w_med_item && !h->med) {                      /* chosen in the med column */
        const int ok = health_use_item(h, &a->inv, a->w_med_item);
#if SR_DEV_TOOLS
        LOGI("med: start %s -> %s (hp %.0f)", item_label(a->w_med_item), ok ? "started" : "refused", h->hp);
#else
        (void)ok;
#endif
    }
    if (h->med && (a->gin.jump_pressed || a->controls.stick.sprint_lock)) health_cancel(h);
    health_step(h, &a->inv, sdt);
    if (h->med && !a->snd_med) sfx(a, h->med == ITEM_HEALTHSHOT ? SND_SYRINGE : SND_BANDAGE, 0.6f, 1.0f);   /* M30 */
    a->snd_med = h->med;
    if (h->hp < a->snd_hp - 0.5f) sfx(a, SND_HURT, 0.85f, 0.95f + 0.1f * sfx_rand(a));
    a->snd_hp = h->hp;
    if (a->hitmark_t > 0.0f) a->hitmark_t -= sdt;
    a->hp = h->hp;
    if (h->hp <= 0.0f && a->match == MATCH_GROUND) {     /* death */
        a->match = MATCH_DEAD;
        sfx(a, SND_DEATH, 0.8f, 1.0f);
        a->dead_t = 0.0f;
        a->place = 1 + bots_alive(&a->bots);
        {
            const int k = a->bots.player_killed_by;
            const Inventory *kv = k >= 0 && k < a->bots.n ? &a->bots.b[k].inv : NULL;
            a->killer_item = kv && kv->active != INV_NO_SLOT ? kv->weapon[kv->active] : 0;
        }
        a->wctl.scoped = 0;
        a->inv_open = 0;
        a->controls.stick.sprint_lock = 0;
        LOGI("match: died after %.1f s", a->match_t);
    } else if (a->match == MATCH_GROUND && (a->match_t >= MATCH_LEN_S ||
                                            (bots_alive(&a->bots) == 0 && a->bots.n > 0))) {
        a->result = a->match_t >= MATCH_LEN_S ? 2 : 1;   /* WINNER: every bot down; SURVIVED: alive at 10:00 */
        sfx(a, SND_WIN, 0.7f, 1.0f);
        a->place = 1;
        a->match = MATCH_OVER;
        a->dead_t = 0.0f;
        a->wctl.scoped = 0;
        a->inv_open = 0;
        a->controls.stick.sprint_lock = 0;
        LOGI("match: %s after %.1f s, %d kills", a->result == 1 ? "WINNER" : "SURVIVED", a->match_t, a->bots.kills_by_player);
    }
}

/* M22: weapon controller + hitscan for one sim step on the ground. */
/* The gun drawn in the hand: the old one until half-way through a switch (user after milestone 3). */
static int app_shown_gun(const App *a, int *scope)
{
    const Inventory *v = &a->inv;
    if (a->swap_t > 0.0f && a->swap_len > 0.0f && a->swap_t > a->swap_len * 0.5f) {
        if (scope) *scope = a->swap_old_scope;
        return a->swap_old;
    }
    if (scope) *scope = v->active != INV_NO_SLOT ? v->scope[v->active] : 0;
    return v->active != INV_NO_SLOT ? v->weapon[v->active] : 0;
}

/* Melee (user after milestone 3): the blow lands MELEE_HIT_U into the swing, on the nearest bot in reach
 * along the view from the chest. */
static void app_melee_hit(App *a)
{
    const Player *pl = &a->game.player;
    const float yr = a->game.yaw_deg * 0.017453293f;
    float pc = a->game.pitch_deg < -30.0f ? -30.0f : (a->game.pitch_deg > 30.0f ? 30.0f : a->game.pitch_deg);
    const float pr = pc * 0.017453293f;
    const float o[3] = { pl->x, pl->y + 1.30f - 0.45f * a->panim.crouch, pl->z };
    const float d[3] = { sinf(yr) * cosf(pr), sinf(pr), -cosf(yr) * cosf(pr) };
    const int knife = a->melee_kind == ANIM_MELEE_KNIFE;
    const float reach = knife ? MELEE_KNIFE_M : MELEE_FIST_M;
    int best = -1, zone = 0;
    float bt = reach;
    for (int i = 0; i < a->bots.n; ++i) {
        const Bot *b = &a->bots.b[i];
        if (!bot_active(b)) continue;
        const float feet[3] = { b->p.x, b->p.y, b->p.z };
        float t;
        int z;
        if (soldier_ray(o, d, feet, 0.0f, bt, &t, &z)) { best = i; bt = t; zone = z; }
    }
#if SR_DEV_TOOLS
    LOGI("melee: %s %s", knife ? "slash" : "punch", best >= 0 ? "hit" : "miss");
#endif
    if (best < 0) return;
    const float base = knife ? MELEE_KNIFE_DMG : MELEE_FIST_DMG;
    const float dmg = base * (zone == ZONE_HEAD ? 1.5f : (zone == ZONE_LEGS ? 0.8f : 1.0f));
    const float me[3] = { pl->x, pl->y, pl->z };
    const int killed = bots_hit(&a->bots, best, &a->game, dmg, zone, BOT_PLAYER, me);
    a->hitmark_t = HITMARK_S;
    a->hitmark_head = (uint8_t)(zone == ZONE_HEAD);
    a->hitmark_kill = (uint8_t)killed;
    sfx(a, killed ? SND_KILL : SND_HITMARK, 0.7f, 1.0f);
    if (killed) LOGI("match: bot %d down by %s (%d left)", best, knife ? "knife" : "fists", bots_alive(&a->bots));
}

static void app_weapon_step(App *a, float sdt)
{
    const Player *pl = &a->game.player;
    {   /* switch animation: the held gun changed (switch, put away, picked up, dropped) */
        const uint8_t cur = a->inv.active != INV_NO_SLOT ? a->inv.weapon[a->inv.active] : 0;
        if (cur != a->held_seen) {
            if (a->match == MATCH_GROUND && a->game.player_spawned) {
                a->swap_old = a->held_seen;
                a->swap_old_scope = a->held_seen ? a->swap_old_scope : 0;
                const int wi2 = item_weapon_index(cur);
                a->swap_len = wi2 >= 0 && k_weapons[wi2].draw_s > SWAP_EMPTY_S ? k_weapons[wi2].draw_s : SWAP_EMPTY_S;
                a->swap_t = a->swap_len;
                a->melee_t = 0.0f;
            }
            a->held_seen = cur;
        }
        if (a->swap_t <= 0.0f || a->swap_t < a->swap_len * 0.5f)   /* past half-way: remember the new gun's sight */
            a->swap_old_scope = a->inv.active != INV_NO_SLOT ? a->inv.scope[a->inv.active] : 0;
        if (a->swap_t > 0.0f) a->swap_t -= sdt;
    }
    WeaponInput wi;
    memset(&wi, 0, sizeof wi);
    wi.fire_held = a->gin.fire_held;
    wi.fire_pressed = a->w_fire_pressed;
    wi.reload_pressed = a->w_reload;
    wi.scope_pressed = a->w_scope;
    wi.can_fire = (uint8_t)(a->match == MATCH_GROUND && a->game.player_spawned && !a->inv_open && !pl->vaulting);
    wi.moving = (uint8_t)(a->gin.move_x * a->gin.move_x + a->gin.move_y * a->gin.move_y > 0.04f);
    wi.in_air = (uint8_t)!pl->on_ground;
    wi.crouched = a->crouched;
    ShotOut so;
    weapon_step(&a->wctl, &a->inv, &wi, sdt, &a->game.pitch_deg, &a->game.yaw_deg, &so);
    const int in_hand = a->inv.active == INV_NO_SLOT ? ITEM_NONE : a->inv.weapon[a->inv.active];
    if (in_hand == ITEM_NONE) {                          /* melee: fists, or the knife if carried */
        if (a->melee_t <= 0.0f && wi.fire_pressed && wi.can_fire && a->swap_t <= 0.0f && !a->health.med) {
            a->melee_kind = a->inv.melee ? ANIM_MELEE_KNIFE : ANIM_MELEE_FIST;
            a->melee_len = a->inv.melee ? MELEE_KNIFE_S : MELEE_FIST_S;
            a->melee_t = a->melee_len;
            a->melee_hit = 0;
            a->controls.stick.sprint_lock = 0;
        }
    }
    if (a->melee_t > 0.0f) {
        a->melee_t -= sdt;
        if (!a->melee_hit && 1.0f - a->melee_t / a->melee_len >= MELEE_HIT_U) { a->melee_hit = 1; app_melee_hit(a); }
        if (in_hand != ITEM_NONE) a->melee_t = 0.0f;
    }
    if (a->wctl.reloading && !a->snd_reloading && item_weapon_index(in_hand) >= 0)            /* each gun its own (user) */
        sfx(a, SND_RELOAD_VIPER + item_weapon_index(in_hand), SFX_RELOAD, 1.0f);
    a->snd_reloading = a->wctl.reloading;
    if (!so.fired) {
        if (wi.fire_pressed && wi.can_fire && in_hand != ITEM_NONE && !a->wctl.reloading && a->inv.mag[a->inv.active] == 0)
            sfx(a, SND_DRY, 0.6f, 1.0f);                 /* empty and nothing to reload */
        return;
    }
    sfx(a, SND_SHOT_VIPER + item_weapon_index(in_hand), SFX_SHOT_SELF, 0.97f + 0.06f * sfx_rand(a));
    a->controls.stick.sprint_lock = 0;                   /* firing ends the sprint */
    const float yr = a->game.yaw_deg * 0.017453293f, pr = a->game.pitch_deg * 0.017453293f;
    const float fw[3] = { sinf(yr) * cosf(pr), sinf(pr), -cosf(yr) * cosf(pr) };
    const float rt[3] = { cosf(yr), 0.0f, sinf(yr) };
    const float up[3] = { rt[1] * fw[2] - rt[2] * fw[1], rt[2] * fw[0] - rt[0] * fw[2], rt[0] * fw[1] - rt[1] * fw[0] };
    float o[3];
    if (a->wctl.scope_k > 0.5f || !a->cam_last_ok) {     /* through the sight: from the eye */
        o[0] = pl->x; o[1] = pl->y + SCOPE_EYE_Y_M - SCOPE_EYE_CROUCH_M * a->panim.crouch; o[2] = pl->z;
    } else {                                             /* third person: from the camera, past the player */
        memcpy(o, a->cam_last, sizeof o);
        const float t0 = (pl->x - o[0]) * fw[0] + (pl->y + 1.4f - o[1]) * fw[1] + (pl->z - o[2]) * fw[2] - 0.3f;
        if (t0 > 0.0f) for (int i = 0; i < 3; ++i) o[i] += fw[i] * t0;
    }
    float muzzle[3];
    const int have_muzzle = fx_muzzle(&a->rend.fx, muzzle) && a->wctl.scope_k < 0.5f;
    const float sp = so.spread_deg * 0.017453293f;
    for (int k = 0; k < so.fired; ++k) {
        const float r = sp * sqrtf(0.5f * (weapon_rand(&a->wctl) + 1.0f)), ang = 3.1415927f * weapon_rand(&a->wctl);
        const float ox = tanf(r) * cosf(ang), oy = tanf(r) * sinf(ang);
        float d[3] = { fw[0] + rt[0] * ox + up[0] * oy, fw[1] + rt[1] * ox + up[1] * oy, fw[2] + rt[2] * ox + up[2] * oy };
        const float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int i = 0; i < 3; ++i) d[i] /= dl;
        RayHit hit;
        int kind = world_raycast(&a->world, o, d, SHOT_RANGE_M, MAP_COLL_SHOT, 1, &hit);
        float to[3];
        if (kind != RAY_HIT_NONE) memcpy(to, hit.pos, sizeof to);
        else for (int i = 0; i < 3; ++i) to[i] = o[i] + d[i] * SHOT_RANGE_M;
        app_shot_soldiers(a, o, d, kind != RAY_HIT_NONE ? hit.t : SHOT_RANGE_M, to, &kind);
        const float *from = have_muzzle ? muzzle : o;
        if (k == 0 && kind != RAY_HIT_NONE && kind != RAY_HIT_SOLDIER)                     /* M30: where it lands */
            sfx_at(a, kind == RAY_HIT_TERRAIN ? SND_IMPACT_DIRT : SND_IMPACT_HARD, to, 0.55f, 4.0f, SFX_IMPACT_MAX_M,
                   0.9f + 0.2f * sfx_rand(a));
        if (kind == RAY_HIT_SOLDIER) { if (k < 3) fx_shot(&a->rend.fx, from, to, 0, 0); }   /* no dust on a body */
        else if (k < 3) fx_shot(&a->rend.fx, from, to, kind != RAY_HIT_NONE, kind == RAY_HIT_TERRAIN ? 1 : 2);
        else if (kind != RAY_HIT_NONE) {                 /* extra pellets: puff only */
            float t2[3];
            memcpy(t2, to, sizeof t2);
            fx_shot(&a->rend.fx, t2, to, 1, kind == RAY_HIT_TERRAIN ? 1 : 2);
        }
    }
    fx_flash(&a->rend.fx);
    if (a->hitmark_t == HITMARK_S)                       /* M30: set by this shot */
        sfx(a, a->hitmark_kill ? SND_KILL : (a->hitmark_head ? SND_HEADSHOT : SND_HITMARK), 0.7f, 1.0f);
    health_cancel(&a->health);                           /* firing interrupts healing */
    {
        const float me[3] = { pl->x, pl->y, pl->z };
        bots_noise(&a->bots, me, BOT_PLAYER);            /* M25: bots within earshot come to look */
    }
    a->game.pitch_deg += so.kick_pitch;
    if (a->game.pitch_deg > LOOK_PITCH_LIMIT) a->game.pitch_deg = LOOK_PITCH_LIMIT;
    a->game.yaw_deg += so.kick_yaw;
    while (a->game.yaw_deg >= 360.0f) a->game.yaw_deg -= 360.0f;
    while (a->game.yaw_deg < 0.0f) a->game.yaw_deg += 360.0f;
}

static void app_draw_soldiers(App *a, int draw_player, const float feet[3], float alpha, const TerrainView *tv, int heli)
{
    static float bones[2 + DEV_DUMMIES_MAX + BOT_MAX][ACT_PART_COUNT * 12];
    static float tint[2 + DEV_DUMMIES_MAX + BOT_MAX][ACT_PART_COUNT * 4];
    ActorDraw list[2 + DEV_DUMMIES_MAX + BOT_MAX];
    int n = 0;
    memset(list, 0, sizeof list);
    if (heli && a->rend.actors.ready) {                    /* M20: the helicopter, rotors turning */
        float *bn = bones[n];
        static const float zero3[3] = { 0.0f, 0.0f, 0.0f };
        const float rot0[3] = { 0.0f, 0.0f, 0.0f }, rotor[3] = { a->flight.rotor_deg, 0.0f, 0.0f };
        const float tail[3] = { 0.0f, a->flight.tail_deg, 0.0f };
        const float tail_pv[3] = { 0.0f, ACT_HELI_TAIL_Y * ACTORS_MESH_UNITS, ACT_HELI_TAIL_Z * ACTORS_MESH_UNITS };
        memset(bn, 0, sizeof bones[n]);
        anim_part_m34(rot0, zero3, bn + ACT_HELI_BODY * 12);
        anim_part_m34(rotor, zero3, bn + ACT_HELI_ROTOR * 12);
        anim_part_m34(tail, tail_pv, bn + ACT_HELI_TAIL * 12);
        for (int k = 0; k < ACT_PART_COUNT * 4; ++k) tint[n][k] = 1.0f;
        list[n].mesh = ACTOR_HELI;
        flight_pos(&a->flight, alpha, list[n].pos);
        list[n].yaw_deg = a->flight.yaw_deg;
        list[n].bones = bn;
        list[n].tint = tint[n];
        ++n;
    }
    const int64_t c0 = clock_thread_cpu_ns();
    const AnimSkeleton *sk = &a->rend.actors.skel;
    if (!sk->ready) return;
    if (draw_player) {
        AnimPose pose;
        int shown_scope = 0;
        const int shown = app_shown_gun(a, &shown_scope);
        const int armed = a->armed || shown != 0;
        int gear[3] = { inv_level(a->inv.helmet), inv_level(a->inv.vest), inv_level(a->inv.pack) };
        if (a->gear_override) { gear[0] = a->gear[0]; gear[1] = a->gear[1]; gear[2] = a->gear[2]; }
        anim_pose(&a->panim, a->game.pitch_deg, ground_below(&a->world, feet[0], feet[1], feet[2]) - feet[1],
                  armed, &pose);
        for (int k = 0; k < 3; ++k)
            if (gear[k] == 0) pose.hidden |= 1u << (k == 0 ? ACT_HELMET : (k == 1 ? ACT_VEST : ACT_PACK));
        /* no gun shown: the electrolyte can while drinking, else the knife if carried (user after milestone 3);
         * they hang on the rifle part's bone, so it must be posed (its baked mesh is blanked below) */
#if SR_DEV_TOOLS
        const int pt_drink = a->pt_kind == 6;            /* debug.sr.posetest drink */
#else
        const int pt_drink = 0;
#endif
        const int prop = shown ? 0 : (a->health.med == ITEM_ELECTROLYTE || pt_drink ? ITEM_ELECTROLYTE
                                      : (a->inv.melee && !a->health.med ? ITEM_KNIFE : 0));
        if (prop) pose.hidden &= ~(1u << ACT_RIFLE);
        anim_bones(&pose, sk, bones[n]);
        actors_gear_tint(tint[n], gear[0], gear[1], gear[2]);
        fx_set_reload(&a->rend.fx, shown ? a->panim.reload : 0.0f, a->panim.reload_kind == ANIM_RELOAD_SHELLS,
                      bones[n] + ACT_FARM_L * 12);
        {   /* M22: the gun in hand is its own model (fx), posed by the rifle part; the baked rifle is hidden */
            const int wpn = shown;
            if (wpn && a->match == MATCH_GROUND) {
                fx_set_held(&a->rend.fx, wpn, shown_scope, bones[n] + ACT_RIFLE * 12, feet, a->panim.body_yaw);
                memset(bones[n] + ACT_RIFLE * 12, 0, 12 * sizeof(float));
            } else if (prop && a->match == MATCH_GROUND) {
                fx_set_held(&a->rend.fx, prop, 0, bones[n] + ACT_RIFLE * 12, feet, a->panim.body_yaw);
                memset(bones[n] + ACT_RIFLE * 12, 0, 12 * sizeof(float));
            } else {
                fx_set_held(&a->rend.fx, 0, 0, bones[n], feet, 0.0f);
            }
        }
        memcpy(list[n].pos, feet, sizeof list[n].pos);
        list[n].yaw_deg = a->panim.body_yaw;
        list[n].pitch_deg = 0.0f;                           /* the descent tilts the body in its pose (anim.c) */
        if (a->match == MATCH_DEAD) {                       /* M23: falls forward onto the ground */
            const float k = a->dead_t / 0.6f > 1.0f ? 1.0f : a->dead_t / 0.6f;
            list[n].pitch_deg = 86.0f * k * k;
            list[n].pos[1] -= 0.95f * k * k;
        }
        list[n].bones = bones[n];
        list[n].tint = tint[n];
        list[n].keep_detail = 1;                            /* the player always keeps the near model */
        ++n;
        if (a->match == MATCH_DROP && a->descent.chute) {   /* flies up the lines, fills, swings and banks */
            float *bn = bones[n];
            anim_chute_bones(&a->panim, bn);
            for (int t = 0; t < ACT_PART_COUNT * 4; ++t) tint[n][t] = 1.0f;
            memcpy(list[n].pos, feet, sizeof list[n].pos);
            list[n].mesh = ACTOR_CHUTE;
            list[n].yaw_deg = a->panim.body_yaw;
            list[n].two_sided = 1;
            list[n].bones = bn;
            list[n].tint = tint[n];
            ++n;
        } else if (a->match == MATCH_GROUND && a->land_t < CHUTE_COLLAPSE_S) {   /* collapses ahead (user after M21b) */
            float *bn = bones[n];
            const float c = a->land_t / CHUTE_COLLAPSE_S, U = ACTORS_MESH_UNITS;
            const float k = 1.0f - 0.45f * c, sy = 1.0f - 0.85f * c;
            const float ay = ACT_CHUTE_ANCHOR_Y * U;
            memset(bn, 0, sizeof bones[n]);
            bn[0] = k; bn[5] = sy; bn[10] = k;
            bn[7] = ay - sy * ay - 1.3f * c * U;          /* sinks ... */
            bn[11] = -3.5f * c * U;                       /* ... and falls forward, away from the camera */
            memcpy(bn + 12, bn, 12 * sizeof(float));      /* the risers (part 1) move with it, as before */
            for (int t = 0; t < ACT_PART_COUNT * 4; ++t) tint[n][t] = 1.0f;
            memcpy(list[n].pos, a->land_pos, sizeof list[n].pos);
            list[n].mesh = ACTOR_CHUTE;
            list[n].yaw_deg = a->land_yaw;
            list[n].two_sided = 1;
            list[n].bones = bn;
            list[n].tint = tint[n];
            ++n;
        }
    }
#if SR_DEV_TOOLS
    for (int i = 0; i < a->ndummies; ++i) {
        if (a->dum_hp[i] <= 0.0f) continue;              /* M23: shot down, respawning */
        float p[3];
        for (int k = 0; k < 3; ++k) p[k] = a->dum_prev[i][k] + (a->dum_pos[i][k] - a->dum_prev[i][k]) * alpha;
        AnimPose pose;
        anim_pose(&a->dum_anim[i], 0.0f, world_height(&a->world, p[0], p[2]) - p[1], i != 0, &pose);
        const int h = i % 4, v = (i + 1) % 4, b = (i + 2) % 4;
        if (h == 0) pose.hidden |= 1u << ACT_HELMET;
        if (v == 0) pose.hidden |= 1u << ACT_VEST;
        if (b == 0) pose.hidden |= 1u << ACT_PACK;
        anim_bones(&pose, sk, bones[n]);
        actors_gear_tint(tint[n], h, v, b);
        memcpy(list[n].pos, p, sizeof p);
        list[n].yaw_deg = a->dum_anim[i].body_yaw;
        list[n].bones = bones[n];
        list[n].tint = tint[n];
        ++n;
    }
#endif
    {   /* M24: bots in view (pose only for those that can be drawn) */
        const float cy = a->game.yaw_deg * 0.017453293f, cp = a->game.pitch_deg * 0.017453293f;
        const float fx = sinf(cy) * cosf(cp), fy = sinf(cp), fz = -cosf(cy) * cosf(cp);
        for (int i = 0; i < a->bots.n; ++i) {
            const Bot *b = &a->bots.b[i];
            if (!bot_active(b) && b->state != BS_DEAD) continue;
            float p[3] = { b->p.px + (b->p.x - b->p.px) * alpha, b->p.py + (b->p.y - b->p.py) * alpha,
                           b->p.pz + (b->p.z - b->p.pz) * alpha };
            const float rx = p[0] - tv->cam[0], ry = p[1] + 0.9f - tv->cam[1], rz = p[2] - tv->cam[2];
            const float dd = rx * rx + ry * ry + rz * rz;
            if (dd > ACTOR_DRAW_DIST_M * ACTOR_DRAW_DIST_M) continue;
            if (rx * fx + ry * fy + rz * fz < -2.0f) continue;       /* behind the camera */
            AnimPose pose;
            const Inventory *iv = &b->inv;
            const int armed = iv->active != INV_NO_SLOT && iv->weapon[iv->active];
            anim_pose(&b->anim, 0.0f, world_height(&a->world, p[0], p[2]) - p[1], armed, &pose);
            const int gh = inv_level(iv->helmet), gv = inv_level(iv->vest), gb = inv_level(iv->pack);
            if (!gh) pose.hidden |= 1u << ACT_HELMET;
            if (!gv) pose.hidden |= 1u << ACT_VEST;
            if (!gb) pose.hidden |= 1u << ACT_PACK;
            anim_bones(&pose, sk, bones[n]);
            actors_gear_tint(tint[n], gh, gv, gb);
            memset(&list[n], 0, sizeof list[n]);
            memcpy(list[n].pos, p, sizeof p);
            list[n].yaw_deg = b->anim.body_yaw;
            if (b->state == BS_DEAD) {                   /* falls forward */
                const float k = b->dead_t / 0.6f > 1.0f ? 1.0f : b->dead_t / 0.6f;
                list[n].pitch_deg = 86.0f * k * k;
                list[n].pos[1] -= 0.95f * k * k;
            }
            list[n].bones = bones[n];
            list[n].tint = tint[n];
            ++n;
        }
    }
    (void)alpha;
    /* Governor: the room the soldiers have left under the heavy-scene cap (the scenery is drawn by now). */
    const int room = TRI_HEAVY_CAP - TRI_LATE_RESERVE - (a->map_open ? TRI_MAP_RESERVE : 0)
                     - (int)a->rend.counters.tris;
    const int tris = actors_render(&a->rend.actors, list, n, &tv->vp, tv->cam, room > 1 ? room : 1, a->rend.detail.tex, &a->rend.counters);
#if SR_DEV_TOOLS
    PF_ADD(a, PF_ACTORS, clock_thread_cpu_ns() - c0);
    a->act_cpu_acc_ns += clock_thread_cpu_ns() - c0;
    a->act_frames++;
    a->act_count = n;
    a->act_tris = tris;
    if (a->act_frames >= 300) {
        LOGI("actors: %d soldiers, %d tris, pose+bones+draw %.3f ms/frame (300-frame mean)", a->act_count, a->act_tris,
             ns_to_ms(a->act_cpu_acc_ns) / (float)a->act_frames);
        LOGI("bots: %d alive, AI %.3f ms/step, %.3f ms/frame, stuck events %d, teleports %d", bots_alive(&a->bots),
             a->bot_cpu_steps ? ns_to_ms(a->bot_cpu_acc_ns) / (float)a->bot_cpu_steps : 0.0f,
             ns_to_ms(a->bot_cpu_acc_ns) / (float)a->act_frames, a->bots.stuck_events, a->bots.teleports);
        a->bot_cpu_acc_ns = 0;
        a->bot_cpu_steps = 0;
        a->act_cpu_acc_ns = 0;
        a->act_frames = 0;
    }
#else
    (void)c0; (void)tris;
#endif
}

#if FEATURE_PERF_OVERLAY
/* Overlay + memory sampling; its own thread-CPU cost is measured and shown. */
#if SR_DEV_TOOLS
/* Dev: ray from the camera through the screen centre; result on the overlay. */
static void app_fire_ray(App *a, const float cam[3])
{
    const float y = a->game.yaw_deg * 3.14159265f / 180.0f, p = a->game.pitch_deg * 3.14159265f / 180.0f;
    const float d[3] = { sinf(y) * cosf(p), sinf(p), -cosf(y) * cosf(p) };
    RayHit h;
    const int64_t t0 = clock_thread_cpu_ns();
    world_raycast(&a->world, cam, d, RAY_TEST_MAX_M, MAP_COLL_SHOT, 1, &h);
    const float ms = ns_to_ms(clock_thread_cpu_ns() - t0);
    StrBuf s;
    sb_init(&s, a->ray_line, (int)sizeof a->ray_line);
    sb_str(&s, "RAY ");
    if (h.kind == RAY_HIT_NONE) {
        sb_str(&s, "MISS");
    } else {
        sb_fixed(&s, h.t, 1);
        sb_char(&s, 'M');
        if (h.kind == RAY_HIT_TERRAIN) sb_str(&s, " GROUND");
        else {
            const Collider *c = &a->world.colliders[h.collider];
            sb_str(&s, (c->flags & MAP_COLL_DOOR) ? " DOOR" : ((c->flags & MAP_COLL_FLOOR) ? " FLOOR" :
                       (c->type == MAP_COLL_BOX ? " WALL" : (c->y1 - c->y0 > 3.0f ? " TREE" : " ROCK"))));
        }
    }
    (void)ms;
    sb_str(&s, " C");                                   /* camera position (debugging indoor views) */
    sb_fixed(&s, cam[0], 1); sb_char(&s, ' ');
    sb_fixed(&s, cam[1], 1); sb_char(&s, ' ');
    sb_fixed(&s, cam[2], 1);
}

/* Dev: ray + collision benchmark (thread CPU; this clock ticks at ~30.5 us, so
 * each figure is the average of 10 repetitions). 100 rays from eye height,
 * pitch -8..+8 deg, directions precomputed outside the timer. */
static float bench_rays(App *a, const float eye[3], float dirs[100][3], const float *len, unsigned flags, int terrain,
                        int counts[3])
{
    RayHit h;
    if (counts) counts[0] = counts[1] = counts[2] = 0;
    const int64_t t0 = clock_thread_cpu_ns();
    for (int r = 0; r < 10; ++r)
        for (int i = 0; i < 100; ++i) {
            const int k = world_raycast(&a->world, eye, dirs[i], len ? len[i] : 150.0f, flags, terrain, &h);
            if (counts && r == 0) counts[k]++;
        }
    return ns_to_ms(clock_thread_cpu_ns() - t0) / 10.0f;
}

static void app_raybench(App *a)
{
    if (!a->world.info.ok) return;
    const Player *pl = &a->game.player;
    const float eye[3] = { pl->x, pl->y + 1.6f, pl->z };
    static float dirs[100][3], mixed[100];
    uint32_t ps = 12345u;
    for (int i = 0; i < 100; ++i) {
        ps = ps * 1664525u + 1013904223u;
        const float yaw = (float)(ps >> 8) / 16777216.0f * 6.2831853f;
        ps = ps * 1664525u + 1013904223u;
        const float pitch = ((float)(ps >> 8) / 16777216.0f - 0.5f) * 0.28f;
        dirs[i][0] = sinf(yaw) * cosf(pitch); dirs[i][1] = sinf(pitch); dirs[i][2] = -cosf(yaw) * cosf(pitch);
        mixed[i] = 30.0f + 120.0f * (float)i / 99.0f;      /* plan profile: 30..150 m perception rays */
    }
    int counts[3];
    bench_rays(a, eye, dirs, NULL, MAP_COLL_SHOT, 1, NULL);               /* warm the caches */
    const float empty = bench_rays(a, eye, dirs, NULL, 0u, 0, NULL);
    const float coll = bench_rays(a, eye, dirs, NULL, MAP_COLL_SHOT, 0, NULL);
    const float terr = bench_rays(a, eye, dirs, NULL, 0u, 1, NULL);
    const float full = bench_rays(a, eye, dirs, NULL, MAP_COLL_SHOT, 1, counts);
    const float mix = bench_rays(a, eye, dirs, mixed, MAP_COLL_SHOT, 1, NULL);
    const int64_t t1 = clock_thread_cpu_ns();
    for (int rep = 0; rep < 100; ++rep)
        for (int i = 0; i < 21; ++i) {                     /* 21 characters around the player */
            float x = pl->x + (float)(i % 7) * 1.5f - 4.5f, z = pl->z + (float)(i / 7) * 1.5f - 1.5f;
            collide_resolve(&a->world, &x, &z, world_height(&a->world, x, z), PLAYER_HEIGHT_M, PLAYER_RADIUS_M);
        }
    const float coll_ms = ns_to_ms(clock_thread_cpu_ns() - t1) / 100.0f;
    LOGI("raybench at %.0f,%.0f: 100 rays x 150 m %.3f ms (colliders %.3f, terrain %.3f, empty call %.3f) "
         "hits terrain %d colliders %d miss %d | 100 rays 30-150 m %.3f ms | 21 x collide_resolve %.3f ms",
         pl->x, pl->z, full, coll, terr, empty, counts[RAY_HIT_TERRAIN], counts[RAY_HIT_COLLIDER], counts[RAY_HIT_NONE],
         mix, coll_ms);
}
#endif

static void app_draw_overlay(App *a)
{
    const int64_t c0 = clock_thread_cpu_ns();
    memstat_step(&a->mem, clock_now_ns());

    OverlayInfo info;
    memset(&info, 0, sizeof info);
    info.frame = a->osum;
    info.draws = a->rend.last.draws;
    info.tris = a->rend.last.tris;
    info.res_w = a->egl.width;
    info.res_h = a->egl.height;
    info.pace_half = a->pacer.mode == PACE_HALF;
    info.present_time = a->pacer.use_present_time && a->egl.presentation_time != NULL;
    info.load_ms = a->load_ms;
    info.period_ms = ns_to_ms(a->pacer.period_ns);
    info.pss_kb = a->mem.pss_kb;
    info.swap_kb = a->mem.swap_kb;
    info.rss_kb = a->mem.rss_kb;
    info.overlay_ms = a->ovl_ms;
    info.overlay_max_ms = a->ovl_max_ms;
    info.input_ms = a->in_ms;
    info.sim_ms = a->sim_ms;
    info.font_test = a->font_test;
    info.map_line = a->map_line;
    info.extra = a->ray_line;
#if SR_DEV_TOOLS
    info.submit_ms = a->sub_ms;
    if (a->scene == SCENE_PLAYER || a->scene == SCENE_FLY) {
        StrBuf s;
        sb_init(&s, a->scene_label, (int)sizeof a->scene_label);
        /* Compact: T draws/visible, L lod0 count, C capped frames, texture path, position, state. */
        sb_str(&s, "T");        sb_i32(&s, a->rend.terrain.last.draws);
        sb_char(&s, '/');        sb_i32(&s, a->rend.terrain.last.visible);
        sb_str(&s, " L");       sb_i32(&s, a->rend.terrain.last.lod0);
        sb_str(&s, " C");       sb_i32(&s, a->rend.terrain.capped_frames);
        sb_str(&s, a->rend.detail.tex ? (a->rend.detail.etc1 ? " ETC1" : " 565") : " NOTEX");
        const Player *pl = &a->game.player;
        const float *ps = a->scene == SCENE_FLY ? a->fly : &pl->x;
        sb_char(&s, ' ');            sb_i32(&s, (int32_t)ps[0]);
        sb_char(&s, ' ');            sb_i32(&s, (int32_t)ps[1]);
        sb_char(&s, ' ');            sb_i32(&s, (int32_t)ps[2]);
        if (a->scene == SCENE_PLAYER) sb_str(&s, pl->on_ground ? (pl->blocked ? " BLK" : " GND") : " AIR");
        info.scene = a->scene_label;
    }
    if (a->scene == SCENE_M4) {
        StrBuf s;
        sb_init(&s, a->scene_label, (int)sizeof a->scene_label);
        sb_str(&s, "M4 LOAD ");  sb_i32(&s, a->m4p.load_pct);
        sb_str(&s, "% FILL ");   sb_i32(&s, a->m4p.fill_layers);
        sb_str(&s, a->m4p.use_etc1 ? " ETC1" : " 565");
        sb_str(&s, a->m4p.back_to_front ? " B2F" : " F2B");
        info.scene = a->scene_label;
    }
#endif

    debug_overlay_draw(&a->rend.batch, &info, a->egl.width, a->egl.height);

    const int64_t spent = clock_thread_cpu_ns() - c0;
    a->ovl_cpu_acc_ns += spent;
    if (spent > a->ovl_cpu_max_ns) a->ovl_cpu_max_ns = spent;
    a->ovl_cpu_n++;
}
#endif

/* Camera pitch in the descent, op = 0 freefall .. 1 canopy out: the steep dive view flattens until the soldier shows
 * under the canopy. Look only; the descent itself follows the pitch the player set. */
static float drop_view_pitch(float pitch, float op)
{
    return pitch < CHUTE_CAM_PITCH_DEG ? pitch + (CHUTE_CAM_PITCH_DEG - pitch) * (1.0f - CHUTE_CAM_PITCH_K) * op : pitch;
}

static void app_frame(App *a)
{
#if SR_DEV_TOOLS
    app_poll_devprops(a, clock_now_ns());
    if (!app_is_active(a)) return;      /* a resize may have failed */
#endif
    const int64_t t_start = pacer_wait(&a->pacer);
    const int64_t cpu_start = clock_thread_cpu_ns();

    app_update_input(a);
#if SR_DEV_TOOLS
    if (!app_is_active(a)) return;      /* a dev button may have recreated the surface and failed */
#endif

    /* Fixed-step simulation with accumulator. */
    int64_t dt = t_start - a->sim_prev_ns;
    a->sim_prev_ns = t_start;
    if (dt < 0) dt = 0;
    if (dt > DT_CLAMP_NS) dt = DT_CLAMP_NS;
    if (a->paused) dt = 0;                 /* M27: the match stands still under the pause menu */
    a->sim_acc_ns += dt;
    int steps = 0;
    const int64_t sim0 = clock_thread_cpu_ns();
    while (a->sim_acc_ns >= SIM_DT_NS && steps < SIM_MAX_STEPS) {
        game_step(&a->game, (float)SIM_DT_NS / 1.0e9f, &a->gin);
        a->world.coll_off = a->game.coll_off;
        a->world.door_angle = a->game.door_angle;
        doors_step(&a->game, &a->world, (float)SIM_DT_NS / 1.0e9f);
        if (a->match == MATCH_FLIGHT || (a->match == MATCH_DROP && a->flight.s < a->flight.len)) {
            const int eject = flight_step(&a->flight, (float)SIM_DT_NS / 1.0e9f);   /* flies on after the jump */
            if (a->match == MATCH_FLIGHT && (eject || a->heli_jump)) app_eject(a);
        }
        if (a->game.player_spawned && (a->match == MATCH_DROP || a->match == MATCH_GROUND || a->match == MATCH_DEAD ||
                                       a->match == MATCH_OVER)) {
            const float sdt = (float)SIM_DT_NS / 1.0e9f;
            Player *pl = &a->game.player;
            if (a->match == MATCH_DROP) {
                if (descent_step(&a->descent, pl, &a->world, &a->gin, sdt, a->game.yaw_deg, a->game.pitch_deg)) {
                    a->match = MATCH_GROUND;
                    a->land_t = 0.0f;                    /* ease the camera in, collapse the canopy */
                    a->land_pos[0] = pl->x; a->land_pos[1] = pl->y; a->land_pos[2] = pl->z;
                    a->land_yaw = a->panim.body_yaw;
                    LOGI("match: landed at %.0f %.1f %.0f after %.1f s", pl->x, pl->y, pl->z, a->match_t);
                    sfx(a, SND_LAND, 0.7f, 1.0f);
                }
            } else if (a->match == MATCH_DEAD || a->match == MATCH_OVER) {
                pl->px = pl->x; pl->py = pl->y; pl->pz = pl->z;
            } else {
                a->gin.healing = (uint8_t)(a->health.med != 0);
                player_step(pl, &a->world, &a->gin, sdt, a->game.yaw_deg);
                if (sfx_stride(&a->step_acc, pl, sdt)) {                       /* M30 footsteps */
                    const float me[3] = { pl->x, pl->y, pl->z };
                    sfx_step_at(a, me, sfx_indoors(a, pl), SFX_STEP_SELF * (a->crouched ? 0.5f : 1.0f), 1);
                }
                if (pl->vaulting && !a->snd_vault) sfx(a, SND_GEAR, 0.35f, 1.15f);
                a->snd_vault = pl->vaulting;
                app_weapon_step(a, sdt);
                app_health_step(a, sdt);
                if (a->land_t < LAND_BLEND_S) {          /* tilt the view up while the camera comes in */
                    const float k = sdt / (LAND_BLEND_S - a->land_t + sdt);
                    a->game.pitch_deg += (LAND_PITCH_DEG - a->game.pitch_deg) * k;
                }
                if (a->land_t < 100.0f) a->land_t += sdt;
            }
            if (a->match == MATCH_DEAD || a->match == MATCH_OVER) a->dead_t += sdt;
            if (a->match != MATCH_GROUND) {       /* the sight eases out while not on the ground */
                WeaponInput wi;
                ShotOut so;
                memset(&wi, 0, sizeof wi);
                weapon_step(&a->wctl, &a->inv, &wi, sdt, &a->game.pitch_deg, &a->game.yaw_deg, &so);
            }
            AnimInput ain;                     /* M15: the soldier follows the simulated motion */
            memset(&ain, 0, sizeof ain);
            ain.vx = (pl->x - pl->px) / sdt;
            ain.vz = (pl->z - pl->pz) / sdt;
            ain.vy = pl->vy;
            ain.view_yaw = a->game.yaw_deg;
            ain.on_ground = pl->on_ground;
            ain.aim = (uint8_t)(a->inv.active != INV_NO_SLOT && (a->wctl.scoped || controls_held(&a->controls, BTN_FIRE)));
            ain.face_view = 1;                 /* PUBG-style: the body turns with the camera */
            ain.crouch = a->crouched;
            if (pl->vaulting) {                /* the vault pose faces the climb, hands on the sill */
                ain.vault = player_vault_u(pl);
                ain.view_yaw = pl->vault_yaw;
                player_vault_hand(pl, ain.vault_hand);
            }
            ain.freefall = (uint8_t)(a->match == MATCH_DROP && !a->descent.chute);
            ain.chute = (uint8_t)(a->match == MATCH_DROP && a->descent.chute);
            ain.heal = (uint8_t)(a->health.med == ITEM_BANDAGE ? ANIM_HEAL_BANDAGE : a->health.med == ITEM_FIRSTAID ? ANIM_HEAL_FIRSTAID
                                 : a->health.med == ITEM_HEALTHSHOT ? ANIM_HEAL_SHOT : a->health.med == ITEM_ELECTROLYTE ? ANIM_HEAL_DRINK : ANIM_HEAL_NONE);
            if (a->swap_t > 0.0f && a->swap_len > 0.0f) ain.swap = 1.0f - a->swap_t / a->swap_len;    /* user after milestone 3 */
            if (a->wctl.reloading && a->inv.active != INV_NO_SLOT) {
                const int wr = item_weapon_index(a->inv.weapon[a->inv.active]);
                if (wr >= 0 && k_weapons[wr].reload_s > 0.0f) {
                    ain.reload = 1.0f - a->wctl.reload_t / k_weapons[wr].reload_s;
                    if (ain.reload <= 0.0f) ain.reload = 0.001f;
                    const int it = a->inv.weapon[a->inv.active];
                    ain.reload_kind = (uint8_t)(it == ITEM_SHOTGUN || it == ITEM_DOUBLE_BARREL ? ANIM_RELOAD_SHELLS : ANIM_RELOAD_MAG);
                }
            }
            if (a->melee_t > 0.0f && a->melee_len > 0.0f) { ain.melee = 1.0f - a->melee_t / a->melee_len; ain.melee_kind = a->melee_kind; }
#if SR_DEV_TOOLS
            switch (a->pt_kind) {                  /* debug.sr.posetest: hold an action at one point */
            case 1: ain.swap = a->pt_u; break;
            case 2: ain.reload = a->pt_u; ain.reload_kind = ANIM_RELOAD_MAG; break;
            case 3: ain.reload = a->pt_u; ain.reload_kind = ANIM_RELOAD_SHELLS; break;
            case 4: ain.melee = a->pt_u; ain.melee_kind = ANIM_MELEE_FIST; break;
            case 5: ain.melee = a->pt_u; ain.melee_kind = ANIM_MELEE_KNIFE; break;
            case 6: ain.heal = ANIM_HEAL_DRINK; break;
            default: break;
            }
#endif
            if (a->match == MATCH_DROP) {      /* the descent pose follows the stick (reference video) */
                ain.steer_f = -a->gin.move_y;
                ain.steer_s = a->gin.move_x;
                ain.chute_open = a->descent.open;
                ain.drop_h = a->descent.height;
                ain.view_pitch = a->game.pitch_deg;
                ain.dive = a->descent.dive;
            }
            anim_step(&a->panim, &ain, sdt);
        }
#if SR_DEV_TOOLS
        dummies_step(a, (float)SIM_DT_NS / 1.0e9f);
#endif
        a->gin.jump_pressed = 0;        /* edges are consumed by the first step */
        a->w_fire_pressed = a->w_reload = a->w_scope = a->w_med = a->w_med_item = 0;
        if (a->match != MATCH_MENU && a->world.info.ok) {   /* M24: bots land, loot and roam from PLAY on */
            const int64_t b0 = clock_thread_cpu_ns();
            float pp[3] = { a->game.player.x, a->game.player.y, a->game.player.z };
            if (a->match == MATCH_FLIGHT) flight_pos(&a->flight, 1.0f, pp);
            BotCtx bc;
            memcpy(bc.player, pp, sizeof bc.player);
            bc.player_alive = a->match == MATCH_GROUND && a->health.hp > 0.0f;
            bc.player_crouch = a->panim.crouch;
            bc.player_health = &a->health;
            bc.player_inv = &a->inv;
            bc.god = a->god;
            bc.clock_ns = SR_DEV_TOOLS ? clock_thread_cpu_ns : NULL;
            bots_step(&a->bots, &a->game, &a->world, a->match_t, (float)SIM_DT_NS / 1.0e9f, &bc);
            if (a->audio && a->match != MATCH_FLIGHT) {   /* M30: footsteps of the bots nearby */
                for (int i = 0; i < a->bots.n; ++i) {
                    const Bot *b = &a->bots.b[i];
                    const float dx = b->p.x - a->lis[0], dz = b->p.z - a->lis[2];
                    if (!bot_active(b) || dx * dx + dz * dz > SFX_STEP_MAX_M * SFX_STEP_MAX_M) { a->bot_step_acc[i] = 0.0f; continue; }
                    if (sfx_stride(&a->bot_step_acc[i], &b->p, (float)SIM_DT_NS / 1.0e9f)) {
                        const float p[3] = { b->p.x, b->p.y, b->p.z };
                        sfx_step_at(a, p, sfx_indoors(a, &b->p), SFX_STEP_BOT, 0);
                    }
                }
            }
            a->hp = a->health.hp;
            a->bot_cpu_acc_ns += clock_thread_cpu_ns() - b0;
            PF_ADD(a, PF_BOTS, clock_thread_cpu_ns() - b0);
            a->bot_cpu_steps++;
        }
        if (a->match != MATCH_MENU && a->match != MATCH_DEAD && a->match != MATCH_OVER)
            a->match_t += (float)SIM_DT_NS / 1.0e9f;      /* the timer starts at PLAY and stops at the end (M27) */
        a->sim_acc_ns -= SIM_DT_NS;
        ++steps;
    }
    if (a->sim_acc_ns >= SIM_DT_NS) a->sim_acc_ns = 0;   /* spiral guard: drop backlog */
    a->sim_cpu_acc_ns += clock_thread_cpu_ns() - sim0;
    PF_ADD(a, PF_SIM, clock_thread_cpu_ns() - sim0);
    const float alpha = (float)a->sim_acc_ns / (float)SIM_DT_NS;

#if SR_DEV_TOOLS
    if (a->load_ms > 0) {   /* simulated CPU work for pacing tests */
        const int64_t until = t_start + (int64_t)a->load_ms * 1000000LL;
        while (clock_now_ns() < until) {
        }
    }
#endif

    /* One batch for everything after the clears: scene quads, controls,
     * debug view and overlay -> a single draw call. */
    renderer_frame_begin(&a->rend);
    int scene = SCENE_PLAYER;
#if SR_DEV_TOOLS
    scene = a->scene;
#endif
#if SR_DEV_TOOLS
    if (scene == SCENE_M4 && a->rend.m4.ready) {
        /* Player-driven test camera: look/FIRE-drag turn, stick walks
         * (relative to view), ADS zooms. */
        const float dts = (float)dt / 1.0e9f, yaw = a->game.yaw_deg * 3.14159265f / 180.0f;
        const float fwd = -a->controls.stick.out_y, side = a->controls.stick.out_x;
        a->m4p.cam_x += (sinf(yaw) * fwd + cosf(yaw) * side) * 6.0f * dts;
        a->m4p.cam_z += (-cosf(yaw) * fwd + sinf(yaw) * side) * 6.0f * dts;
        const float r = sqrtf(a->m4p.cam_x * a->m4p.cam_x + a->m4p.cam_z * a->m4p.cam_z);
        if (r > 40.0f) { a->m4p.cam_x *= 40.0f / r; a->m4p.cam_z *= 40.0f / r; }
        a->m4p.yaw_deg = a->game.yaw_deg;
        a->m4p.pitch_deg = a->game.pitch_deg * 0.5f;
        a->m4p.fov_deg = controls_held(&a->controls, BTN_ADS) ? 40.0f : 60.0f;
        const int64_t s0 = clock_thread_cpu_ns();
        m4_scene_render(&a->rend.m4, &a->m4p, ns_to_ms(t_start - a->t_start_ns) / 1000.0f,
                        a->egl.width, a->egl.height, &a->rend.counters);
        a->sub_cpu_acc_ns += clock_thread_cpu_ns() - s0;
        a->sub_cpu_n++;
        batch_set_canvas(&a->rend.batch, (float)a->egl.width, (float)a->egl.height);
    } else
#endif
    if (scene == SCENE_M3) {
        render_frame(&a->game, alpha, a->egl.width, a->egl.height, &a->rend.batch);
    } else {
        TerrainView tv;
        float fov = VIEW_FOV_DEG, view_pitch = a->game.pitch_deg;
        float feet[3] = { 0.0f, 0.0f, 0.0f };
        const int player_view = scene == SCENE_PLAYER && a->game.player_spawned &&
                                (a->match == MATCH_DROP || a->match == MATCH_GROUND || a->match == MATCH_DEAD ||
                                 a->match == MATCH_OVER);
        const int air_view = scene == SCENE_PLAYER && (a->match == MATCH_MENU || a->match == MATCH_FLIGHT);
        float far_m = a->view_dist;                         /* M28: quality level / setting */
        int max_draws = TERRAIN_MAX_DRAWS;
        const float gfog_s = FOG_START_M * a->view_dist / FAR_PLANE_M, gfog_e = FOG_END_M * a->view_dist / FAR_PLANE_M;
        g_fog.start = gfog_s;
        g_fog.end = gfog_e;
#if SR_DEV_TOOLS
        const float cam_orbit = a->cam_orbit;
#else
        const float cam_orbit = 0.0f;
#endif
        if (player_view) {
            /* Third-person camera around the interpolated player (the only gameplay camera). */
            const Player *pl = &a->game.player;
            feet[0] = pl->px + (pl->x - pl->px) * alpha;
            feet[1] = pl->py + (pl->y - pl->py) * alpha;
            feet[2] = pl->pz + (pl->z - pl->pz) * alpha;
            CameraView cv;
            const float cam_feet[3] = { feet[0], feet[1] - CAM_CROUCH_DROP_M * a->panim.crouch, feet[2] };
            camera_third_person(&cv, &a->world, cam_feet, a->game.yaw_deg + cam_orbit, a->game.pitch_deg, 0);
            if (pl->vaulting) camera_vault(&cv, &a->world, pl, feet, a->game.pitch_deg);   /* through the window */
            tv.cam[0] = cv.pos[0]; tv.cam[1] = cv.pos[1]; tv.cam[2] = cv.pos[2];
            fov = cv.fov_deg;
            if (a->match == MATCH_DROP) {
                /* Freefall / parachute: behind and above, further back once the canopy is out (M21). */
                const float ou = 1.0f - a->descent.open, op = 1.0f - ou * ou * ou;   /* the opening jolts it back */
                view_pitch = drop_view_pitch(view_pitch, op);
                const float y = (a->game.yaw_deg + cam_orbit) * 0.017453293f, pch = view_pitch * 0.017453293f;
                const float fx = sinf(y) * cosf(pch), fy = sinf(pch), fz = -cosf(y) * cosf(pch);
                const float dist = DROP_CAM_DIST_M + (CHUTE_CAM_DIST_M - DROP_CAM_DIST_M) * op;
                const float ty = feet[1] + 1.0f + 3.8f * op;   /* aim between soldier and canopy */
                tv.cam[0] = feet[0] - fx * dist;
                tv.cam[1] = ty - fy * dist;
                tv.cam[2] = feet[2] - fz * dist;
                const float gnd = world_height(&a->world, tv.cam[0], tv.cam[2]) + 0.6f;
                if (tv.cam[1] < gnd) tv.cam[1] = gnd;
                fov = VIEW_FOV_DEG;
                const float hi = a->descent.height / 60.0f > 1.0f ? 1.0f : a->descent.height / 60.0f;
                /* Milestone 3: the far view, the draw count and the fog all close in together as the ground nears
                 * (the dense hand-made towns cost up to 21k triangles low over them with the helicopter's 48 chunks). */
                far_m = far_m + (FLIGHT_FAR_PLANE_M - far_m) * hi;
                max_draws = TERRAIN_MAX_DRAWS_AIR + (int)((float)(DROP_MAX_DRAWS - TERRAIN_MAX_DRAWS_AIR) * hi);
                g_fog.start = gfog_s + (FLIGHT_FOG_START_M - gfog_s) * hi;
                g_fog.end = gfog_e + (FLIGHT_FOG_END_M - gfog_e) * hi;
            } else if (a->match == MATCH_GROUND && a->land_t < LAND_BLEND_S) {
                /* Just landed: glide in from the parachute camera to the shoulder camera (eased). */
                view_pitch = drop_view_pitch(view_pitch, 1.0f);
                const float y = (a->game.yaw_deg + cam_orbit) * 0.017453293f, pch = view_pitch * 0.017453293f;
                const float fx = sinf(y) * cosf(pch), fy = sinf(pch), fz = -cosf(y) * cosf(pch);
                const float ty = feet[1] + 1.0f + 3.8f;
                float from[3] = { feet[0] - fx * CHUTE_CAM_DIST_M, ty - fy * CHUTE_CAM_DIST_M, feet[2] - fz * CHUTE_CAM_DIST_M };
                const float gnd = world_height(&a->world, from[0], from[2]) + 0.6f;
                if (from[1] < gnd) from[1] = gnd;
                float t = (a->land_t + alpha * (float)SIM_DT_NS / 1.0e9f) / LAND_BLEND_S;
                t = t > 1.0f ? 1.0f : t;
                const float w = t * t * (3.0f - 2.0f * t);   /* smoothstep */
                for (int i = 0; i < 3; ++i) tv.cam[i] = from[i] + (tv.cam[i] - from[i]) * w;
                view_pitch += (a->game.pitch_deg - view_pitch) * w;
                fov = VIEW_FOV_DEG + (fov - VIEW_FOV_DEG) * w;
            }
            if (a->match == MATCH_GROUND && a->wctl.scope_k > 0.0f && a->inv.active != INV_NO_SLOT &&
                a->inv.weapon[a->inv.active]) {
                /* M22: through the sight - the camera moves to the eye, the view narrows. */
                const float k = a->wctl.scope_k * a->wctl.scope_k * (3.0f - 2.0f * a->wctl.scope_k);
                const float eye[3] = { feet[0], feet[1] + SCOPE_EYE_Y_M - SCOPE_EYE_CROUCH_M * a->panim.crouch, feet[2] };
                for (int i = 0; i < 3; ++i) tv.cam[i] += (eye[i] - tv.cam[i]) * k;
                fov += (weapon_scope_fov(a->inv.weapon[a->inv.active], a->inv.scope[a->inv.active]) - fov) * k;
            }
            if (a->match == MATCH_GROUND) { memcpy(a->cam_last, tv.cam, sizeof a->cam_last); a->cam_last_ok = 1; }
#if SR_DEV_TOOLS
            if (a->fire_ray_pending) { a->fire_ray_pending = 0; app_fire_ray(a, tv.cam); }
#endif
        } else if (air_view && a->match == MATCH_FLIGHT) {
            /* Helicopter: orbit camera around it (look drag turns), far view (M20). */
            float hp[3];
            flight_pos(&a->flight, alpha, hp);
            const float y = (a->game.yaw_deg + cam_orbit) * 0.017453293f, pch = a->game.pitch_deg * 0.017453293f;
            const float fx = sinf(y) * cosf(pch), fy = sinf(pch), fz = -cosf(y) * cosf(pch);
            tv.cam[0] = hp[0] - fx * FLIGHT_CAM_DIST_M;
            tv.cam[1] = hp[1] + 2.0f - fy * FLIGHT_CAM_DIST_M;
            tv.cam[2] = hp[2] - fz * FLIGHT_CAM_DIST_M;
            const float gnd = world_height(&a->world, tv.cam[0], tv.cam[2]) + 3.0f;
            if (tv.cam[1] < gnd) tv.cam[1] = gnd;
            far_m = FLIGHT_FAR_PLANE_M;
            max_draws = FLIGHT_MAX_DRAWS;
            g_fog.start = FLIGHT_FOG_START_M;
            g_fog.end = FLIGHT_FOG_END_M;
        } else if (air_view) {
            /* Start screen: slow orbit around the island, looking at its centre. */
            a->menu_t += (float)dt / 1.0e9f;
            const float ang = a->menu_t * 0.035f;
            tv.cam[0] = 500.0f + sinf(ang) * MENU_ORBIT_R_M;
            tv.cam[1] = MENU_ORBIT_ALT_M;
            tv.cam[2] = 500.0f - cosf(ang) * MENU_ORBIT_R_M;
            a->game.yaw_deg = atan2f(500.0f - tv.cam[0], -(500.0f - tv.cam[2])) * 57.29578f;
            a->game.pitch_deg = -atan2f(MENU_ORBIT_ALT_M - 25.0f, MENU_ORBIT_R_M * 0.55f) * 57.29578f;
            far_m = FLIGHT_FAR_PLANE_M;
            max_draws = FLIGHT_MAX_DRAWS;
            g_fog.start = FLIGHT_FOG_START_M;
            g_fog.end = FLIGHT_FOG_END_M;
        } else {
            app_fly(a, (float)dt / 1.0e9f);
            tv.cam[0] = a->fly[0]; tv.cam[1] = a->fly[1]; tv.cam[2] = a->fly[2];
            if (controls_held(&a->controls, BTN_ADS)) fov = 40.0f;
        }
        const Mat4 proj = mat4_perspective(fov, (float)a->egl.width / (float)a->egl.height,
                                           air_view ? 1.0f : NEAR_PLANE_M, far_m);
        const Mat4 view = mat4_view_yaw_pitch(a->game.yaw_deg + cam_orbit, view_pitch + a->wctl.punch, NULL);
        tv.vp = mat4_mul(&proj, &view);
        tv.view_dist = far_m;
        tv.max_draws = max_draws;
        tv.tri_budget = 0;
        if (player_view && a->match == MATCH_GROUND) {
            /* Even the cheapest bots still cost triangles. Reserve their far
             * meshes before drawing the world, regardless of camera heading. */
            int nearby = 0;
            for (int i = 0; i < a->bots.n; ++i) {
                const Bot *b = &a->bots.b[i];
                if (!bot_active(b) && b->state != BS_DEAD) continue;
                const float dx = b->p.x - tv.cam[0], dz = b->p.z - tv.cam[2];
                if (dx * dx + dz * dz <= ACTOR_DRAW_DIST_M * ACTOR_DRAW_DIST_M) ++nearby;
            }
#if SR_DEV_TOOLS
            nearby += a->ndummies;
#endif
            tv.tri_budget = TRI_HEAVY_CAP - TRI_LATE_RESERVE - (a->map_open ? TRI_MAP_RESERVE : 0)
                            - a->rend.actors.lod_tris[0]
                            - nearby * a->rend.actors.lod_tris[2];
        }
        tv.lod0_m = (a->match == MATCH_DROP || (a->match == MATCH_GROUND && a->land_t < LAND_BLEND_S)) ? TERRAIN_LOD0_AIR_M : 0.0f;
#if SR_DEV_TOOLS
        const int64_t s0 = clock_thread_cpu_ns();
#endif
        terrain_render(&a->rend.terrain, &a->world, &tv, a->egl.width, a->egl.height,
                       a->rend.detail.tex ? a->rend.detail.tex : a->rend.tex_ui, &a->rend.counters);
        const uint32_t scenery_tris = a->rend.counters.tris;   /* governor: loot detail in heavy views */
#if SR_DEV_TOOLS
        uint32_t tri_mark = a->rend.counters.tris;
        a->pf_tri_frame[0] = tri_mark;
#define PF_TRI(i) do { a->pf_tri_frame[i] += a->rend.counters.tris - tri_mark; tri_mark = a->rend.counters.tris; } while (0)
#else
#define PF_TRI(i) ((void)0)
#endif
        /* The character is hidden when walls push the camera into it (tight rooms). */
        int draw_player = player_view;
        if (player_view) {
            const float hx = tv.cam[0] - feet[0], hy = tv.cam[1] - (feet[1] + CAM_PIVOT_Y), hz = tv.cam[2] - feet[2];
            if (hx * hx + hy * hy + hz * hz < CAM_HIDE_PLAYER_M * CAM_HIDE_PLAYER_M) draw_player = 0;
            if (a->wctl.scope_k > 0.5f) draw_player = 0;    /* M22: looking through the sight */
        }
        app_draw_soldiers(a, draw_player, feet, alpha, &tv,
                          scene == SCENE_PLAYER && (a->match == MATCH_FLIGHT || (a->match == MATCH_DROP && a->flight.s < a->flight.len)));
        PF_TRI(1);
        doors_render(&a->rend.doors, &a->rend.terrain, &a->world, a->game.door_angle, &tv.vp, tv.cam, &a->rend.counters);
        {
#if SR_DEV_TOOLS
            const int64_t l0 = clock_thread_cpu_ns();
#endif
            PF_TRI(3);
            loot_render(&a->rend.loot, &a->rend.terrain, &a->game.loot, &tv.vp, tv.cam,
                         a->match != MATCH_GROUND ? 0 : (a->map_open || scenery_tris > TRI_HEAVY_SCENERY || a->rend.terrain.last.reduced
                                                         ? LOOT_DETAIL_MAX_HEAVY : LOOT_DETAIL_MAX),
                        &a->rend.counters);
            PF_TRI(2);
#if SR_DEV_TOOLS
            a->loot_cpu_acc_ns += clock_thread_cpu_ns() - l0;
            PF_ADD(a, PF_LOOTDRAW, clock_thread_cpu_ns() - l0);   /* drawing: part of the scene */
            if (++a->loot_frames >= 300) {
                LOGI("loot markers: %d boxes in %d draws, cpu %.3f ms/frame | pickup+inventory %.3f ms/frame (300-frame means)",
                     a->rend.loot.last_drawn, a->rend.loot.last_ranges, ns_to_ms(a->loot_cpu_acc_ns) / 300.0f,
                     ns_to_ms(a->inv_cpu_acc_ns) / 300.0f);
                a->inv_cpu_acc_ns = 0;
                a->loot_cpu_acc_ns = 0;
                a->loot_frames = 0;
            }
#endif
        }
        app_sound_frame(a, tv.cam);                         /* M30 */
        {   /* M25: tracers and puffs of the bots' shots near the camera */
            const uint32_t total = a->bots.shot_count;
            uint32_t k = a->bot_shots_seen;
            if (total - k > BOT_SHOTS) k = total - BOT_SHOTS;
            for (; k < total; ++k) {
                const BotShot *e = &a->bots.shots[k % BOT_SHOTS];
                const float dx = e->from[0] - tv.cam[0], dz = e->from[2] - tv.cam[2];
                if (dx * dx + dz * dz < 250.0f * 250.0f) fx_shot(&a->rend.fx, e->from, e->to, e->hit, e->surface);
                if (e->first && a->audio) {                 /* M30: the report, the crack of a near miss, the impact */
                    sfx_shot_at(a, e->weapon, e->from);
                    const float sx = e->to[0] - e->from[0], sy = e->to[1] - e->from[1], sz = e->to[2] - e->from[2];
                    const float l2 = sx * sx + sy * sy + sz * sz;
                    const float hx = a->game.player.x - e->from[0], hy = a->game.player.y + 1.5f - e->from[1],
                                hz = a->game.player.z - e->from[2];
                    float t = l2 > 1e-4f ? (hx * sx + hy * sy + hz * sz) / l2 : 0.0f;
                    if (t > 0.0f && t < 1.0f && a->match == MATCH_GROUND) {
                        const float cx = e->from[0] + sx * t, cy = e->from[1] + sy * t, cz = e->from[2] + sz * t;
                        const float mx = cx - a->game.player.x, my = cy - a->game.player.y - 1.5f, mz = cz - a->game.player.z;
                        const float miss = sqrtf(mx * mx + my * my + mz * mz);
                        if (miss < SFX_WHIZ_M && t * sqrtf(l2) > 8.0f) {
                            const float cp[3] = { cx, cy, cz };
                            sfx_at(a, SND_WHIZ, cp, 0.8f, 2.0f, 30.0f, 0.9f + 0.2f * sfx_rand(a));
                        }
                    }
                    if (e->hit) sfx_at(a, e->surface == 1 ? SND_IMPACT_DIRT : SND_IMPACT_HARD, e->to, 0.55f, 4.0f,
                                       SFX_IMPACT_MAX_M, 0.9f + 0.2f * sfx_rand(a));
                }
            }
            a->bot_shots_seen = total;
        }
        fx_update(&a->rend.fx, (float)dt / 1.0e9f);         /* M22: gun in hand, flash, tracers, puffs */
        fx_render(&a->rend.fx, &a->rend.terrain, &a->rend.sky, &tv.vp, tv.cam, draw_player && player_view,
                  &a->rend.counters);
        sky_render(&a->rend.sky, &tv.vp, &a->rend.counters);   /* last: only uncovered pixels */
        PF_TRI(3);
#undef PF_TRI
#if SR_DEV_TOOLS
        a->sub_cpu_acc_ns += clock_thread_cpu_ns() - s0;
        PF_ADD(a, PF_SCENE, clock_thread_cpu_ns() - s0);
        a->sub_cpu_n++;
#endif
        batch_set_canvas(&a->rend.batch, (float)a->egl.width, (float)a->egl.height);
    }
    const int64_t h0 = clock_thread_cpu_ns();
    const uint32_t q0 = a->rend.batch.quads;
    if (scene == SCENE_PLAYER && a->settings_open) {        /* M28 */
        char now[64];
        StrBuf sb;
        sb_init(&sb, now, (int)sizeof now);
        sb_str(&sb, a->set.auto_q ? "IN USE NOW: " : "IN USE: ");
        sb_i32(&sb, a->egl.width);
        sb_str(&sb, " X ");
        sb_i32(&sb, a->egl.height);
        sb_str(&sb, " - ");
        sb_i32(&sb, (int32_t)a->view_dist);
        sb_str(&sb, " M - ");
        sb_str(&sb, a->pacer.mode == PACE_HALF ? "28 FPS" : (a->swap_interval == 0 ? "UNCAPPED" : "57 FPS"));
        hud_settings(&a->rend.batch, a->egl.width, a->egl.height, a->set.auto_q, now);
    }
    if (scene == SCENE_PLAYER && a->match == MATCH_MENU && !a->settings_open) {
        hud_menu(&a->rend.batch, a->egl.width, a->egl.height);
        if (renderer_sight_use(&a->rend, SIGHT_LOGO)) {    /* the logo (user): the badge, top centre */
            const float kx = (float)a->egl.width / (float)DISPLAY_REF_W, ky = (float)a->egl.height / (float)DISPLAY_REF_H;
            const float s = MENU_LOGO_PX;
            batch_image(&a->rend.batch, &a->rend.counters, a->rend.tex_sight, SIGHT_W, SIGHT_H, (427.0f - s * 0.5f) * kx,
                        MENU_LOGO_Y * ky, s * kx, s * ky, 0.0f, 0.0f, (float)SIGHT_LOGO_PX, (float)SIGHT_LOGO_PX, 0xFFFFFFFFu);
        }
    }
    HudState hs_top;                                      /* hud_top: drawn after the buttons */
    int hud_top_ok = 0;
    if (scene == SCENE_PLAYER && a->match != MATCH_MENU && !a->settings_open) {      /* HUD v1 (M18); M20 phases */
        HudState hs;
        memset(&hs, 0, sizeof hs);
        hs.mode = a->match == MATCH_FLIGHT ? HUD_FLIGHT : (a->match == MATCH_DROP ? HUD_DROP : HUD_GROUND);
        hs.auto_jump_s = flight_time_left(&a->flight);
        hs.height_m = a->descent.height;
        hs.start_m = a->descent.start_h;
        hs.fall_kmh = -a->descent.vy * 3.6f;
        hs.chute = a->descent.chute;
        const Inventory *v = &a->inv;
        const int wpn = v->active != INV_NO_SLOT ? v->weapon[v->active] : 0;
        hs.hp = a->hp;
        hs.yaw_deg = a->game.yaw_deg;
        hs.alive = (a->match == MATCH_DEAD ? 0 : 1) + bots_alive(&a->bots);   /* you + the bots (PUBG counts the same) */
        hs.time_s = a->match_t;
        hs.weapon = wpn ? item_label(wpn) : NULL;
        hs.weapon_icon = wpn ? item_weapon_index(wpn) : -1;
        hs.ammo = wpn ? (int)v->count[k_items[wpn].ammo] : -1;
        hs.mag = wpn ? (int)v->mag[v->active] : -1;
        if (wpn && a->wctl.reloading) {
            const float rs = k_weapons[item_weapon_index(wpn)].reload_s;
            hs.reload_k = 1.0f - a->wctl.reload_t / rs;
            hs.reload_left = a->wctl.reload_t;
            if (hs.reload_k < 0.01f) hs.reload_k = 0.01f;
        }
        if (wpn && a->wctl.scope_k > 0.95f) {
            const int sc = v->scope[v->active];
            hs.sight = sc == ITEM_SCOPE_RD ? 2 : (sc == ITEM_SCOPE_2X ? 3 : (sc == ITEM_SCOPE_4X ? 4 : 1));
        }
        hs.crosshair = -1.0f;
        hs.kick = a->wctl.punch;
        hs.boost = a->health.boost;
        hs.med = a->health.med;
        hs.med_k = a->health.med ? a->health.use_t / a->health.use_len : 0.0f;
        hs.med_left = a->health.med ? a->health.use_len - a->health.use_t : 0.0f;
        hs.med_open = a->med_open && a->controls.btn[BTN_MED].visible;
        for (int i = 0; i < HUD_MEDS; ++i) {
            hs.med_count[i] = k_med_items[i] == a->med_sel ? 0 : (int)v->count[k_med_items[i]];   /* list: the others */
            hs.med_usable[i] = health_can_use(&a->health, v, k_med_items[i]);
        }
        hs.med_btn = a->controls.btn[BTN_MED].visible && !a->med_btn_cancel;
        hs.med_sel = a->med_sel;
        hs.med_sel_count = a->med_sel ? (int)v->count[a->med_sel] : 0;
        hs.med_sel_usable = a->med_sel ? health_can_use(&a->health, v, a->med_sel) : 0;
        hs.bag_btn = a->controls.btn[BTN_BAG].visible;
        hs.reload_btn = a->controls.btn[BTN_RELOAD].visible;
        hs.bag_k = inv_capacity(v) > 0.0f ? inv_weight(v) / inv_capacity(v) : 0.0f;
        hs.hitmark = a->hitmark_t > 0.0f ? (a->hitmark_kill ? 3 : (a->hitmark_head ? 2 : 1)) : 0;
        for (int i = 0; i < 4; ++i) {
            hs.hurt_rel[i] = a->health.hurt_dir[i] - a->game.yaw_deg;
            hs.hurt_a[i] = a->health.hurt_t[i] > 0.0f ? a->health.hurt_t[i] / HURT_SHOW_S : 0.0f;
        }
        hs.dead = a->match == MATCH_DEAD;
        hs.result = a->match == MATCH_OVER ? a->result : 0;
        hs.kills = a->bots.kills_by_player;
        hs.time_left = MATCH_LEN_S - a->match_t;
        hs.paused = a->paused;
        if (a->paused) hs.sight = 0;                       /* no sight picture under the pause menu */
        hs.place = a->place;
        hs.players = 1 + a->bots.n;
        hs.bots_left = bots_alive(&a->bots);
        hs.killer = a->killer_item ? item_label(a->killer_item) : NULL;
        hs.fell = a->fell;
        if (wpn) {                                          /* gap = the spread cone at the screen */
            WeaponInput ci;
            memset(&ci, 0, sizeof ci);
            ci.moving = (uint8_t)(a->gin.move_x * a->gin.move_x + a->gin.move_y * a->gin.move_y > 0.04f);
            ci.in_air = (uint8_t)!a->game.player.on_ground;
            ci.crouched = a->crouched;
            const float spr = weapon_spread(&a->wctl, v, &ci) * 0.017453293f;
            hs.crosshair = 4.0f + tanf(spr) / tanf(VIEW_FOV_DEG * 0.5f * 0.017453293f) * (float)DISPLAY_REF_H * 0.5f;
        }
        hs.helmet = inv_level(v->helmet);
        hs.vest = inv_level(v->vest);
        hs.pack = inv_level(v->pack);
        if (a->gear_override) { hs.helmet = a->gear[0]; hs.vest = a->gear[1]; hs.pack = a->gear[2]; }
        const int sight_img = hs.sight == 1 ? hs.weapon_icon
                            : (hs.sight == 2 ? (hs.weapon_icon == 0 || hs.weapon_icon == 1 ? SIGHT_RD_PISTOL : SIGHT_RD_RIFLE) : -1);
        if (sight_img >= 0 && renderer_sight_use(&a->rend, sight_img)) {
            /* the sight picture (hand-made iron sights, red dot), jumping with the recoil */
            const float kx = (float)a->egl.width / (float)DISPLAY_REF_W, ky = (float)a->egl.height / (float)DISPLAY_REF_H;
            const float y0 = (SIGHT_REF_Y0 - hs.kick * 5.0f) * ky, hh = (480.0f - SIGHT_REF_Y0) * ky + hs.kick * 5.0f * ky;
            batch_image(&a->rend.batch, &a->rend.counters, a->rend.tex_sight, SIGHT_W, SIGHT_H, SIGHT_REF_X0 * kx, y0,
                        (SIGHT_REF_X1 - SIGHT_REF_X0) * kx, hh, 0.0f, 0.0f, (float)SIGHT_W, (float)SIGHT_H, 0xFFFFFFFFu);   /* whole picture (hand-made, may be asymmetric) */
            hs.iron_baked = 1;
        }
        if (a->marker) {
            const float dx = a->marker_x - a->game.player.x, dz = a->marker_z - a->game.player.z;
            hs.marker = 1;
            hs.marker_bearing = atan2f(dx, -dz) * 57.29578f;
        }
        hud_draw(&a->rend.batch, a->egl.width, a->egl.height, &hs);
        hs_top = hs;
        hud_top_ok = 1;
        if (a->controls.btn[BTN_MAP].visible && !hs.dead && !hs.result) {   /* map + minimap */
            MapMarks mk;
            memset(&mk, 0, sizeof mk);
            mk.player = a->match != MATCH_FLIGHT;
            mk.px = a->game.player.x; mk.pz = a->game.player.z; mk.yaw = a->game.yaw_deg;
            mk.marker = a->marker; mk.mx = a->marker_x; mk.mz = a->marker_z;
            if ((a->match == MATCH_FLIGHT || (a->match == MATCH_DROP && a->flight.s < a->flight.len)) &&
                a->flight.path >= 0 && a->flight.path < a->world.nflight) {
                const MapFlight *f = &a->world.flight[a->flight.path];
                float hp[3];
                flight_pos(&a->flight, alpha, hp);
                mk.flight = 1;
                mk.fx0 = f->x0; mk.fz0 = f->z0; mk.fx1 = f->x1; mk.fz1 = f->z1;
                mk.hx = hp[0]; mk.hz = hp[2];
            }
            if (a->map_open) {
                mapui_full(&a->rend.batch, a->egl.width, a->egl.height, &a->mapui, &mk);
            } else {
                mapui_minimap(&a->rend.batch, a->egl.width, a->egl.height, &a->mapui, &mk);   /* clipped in code: no flush */
            }
        }
    }
    if (a->set.show_fps && !a->settings_open && scene == SCENE_PLAYER)
        hud_fps(&a->rend.batch, a->egl.width, a->egl.height, a->fps_shown, a->egl.width, a->egl.height);
    controls_draw(&a->controls, &a->rend.batch, a->egl.width, a->egl.height, a->viz, &a->input);
    if (hud_top_ok) hud_top(&a->rend.batch, a->egl.width, a->egl.height, &hs_top);
    if (a->inv_open && scene == SCENE_PLAYER) invui_draw(&a->rend.batch, a->egl.width, a->egl.height, &a->inv);
    if (a->crate_open && scene == SCENE_PLAYER) crateui_draw(&a->rend.batch, a->egl.width, a->egl.height, &a->game.loot, a->crate_open - 1);
    a->hud_cpu_acc_ns += clock_thread_cpu_ns() - h0;
    PF_ADD(a, PF_HUD, clock_thread_cpu_ns() - h0);
    a->hud_quads = a->rend.batch.quads - q0;
#if SR_DEV_TOOLS
    if (++a->hud_frames >= 300) {
        LOGI("hud: %u quads (%u tris), HUD + controls %.3f ms/frame (300-frame mean)", a->hud_quads, a->hud_quads * 2u,
             ns_to_ms(a->hud_cpu_acc_ns) / 300.0f);
        a->hud_cpu_acc_ns = 0;
        a->hud_frames = 0;
    }
#endif
    app_draw_map_error(a);
#if FEATURE_PERF_OVERLAY
    if (a->rend.ready && !a->ovl_off && !a->inv_open && !a->map_open && !a->paused && !a->settings_open && a->match != MATCH_MENU && a->match != MATCH_DEAD &&
        a->match != MATCH_OVER) {
        const int64_t o0 = clock_thread_cpu_ns();
        app_draw_overlay(a);
        PF_ADD(a, PF_OVERLAY, clock_thread_cpu_ns() - o0);
    }                                   /* menus and end screens stay readable */   /* panel and title stay readable */
#endif
    batch_flush(&a->rend.batch, &a->rend.counters);
    render_end_frame(&a->caps);
#if SR_DEV_TOOLS
    if (a->gpu_time) {
        const int64_t g = egl_gpu_finish_ns(&a->egl);
        if (g >= 0) {
            a->gpu_acc_ns += g;
            if (g > a->gpu_max_ns) a->gpu_max_ns = g;
            a->gpu_n++;
        }
    }
#endif

    const int64_t t_swap = clock_now_ns();
    const int64_t present_at = a->egl.presentation_time ? pacer_present_time(&a->pacer, t_swap) : 0;
    const int64_t sw0 = clock_thread_cpu_ns();
    const EGLint err = egl_swap(&a->egl, present_at);
    PF_ADD(a, PF_SWAP, clock_thread_cpu_ns() - sw0);
    const int64_t t_done = clock_now_ns();
    if (err != EGL_SUCCESS) {
        app_handle_swap_error(a, err);
        return;
    }
    renderer_frame_end(&a->rend);
    if (a->ctx_t0) {                                       /* M29 gate: rebuild -> first frame on screen */
        LOGW("context rebuild #%d: first frame %.1f ms after the loss", a->ctx_rebuilds, ns_to_ms(t_done - a->ctx_t0));
        a->ctx_t0 = 0;
    }

    pacer_frame_done(&a->pacer, t_start, t_done);
    const int64_t miss_ns = pacer_target_ns(&a->pacer) * MISS_FACTOR_X100 / 100;
    const int64_t cpu_ns = clock_thread_cpu_ns() - cpu_start;
    frame_stats_add(&a->stats, t_done, cpu_ns, t_swap - t_start, t_done - t_swap, miss_ns);
    a->frames_total++;
#if SR_DEV_TOOLS
    {   /* M31 profiler: fold this frame */
        a->pf_cur[PF_TOTAL] = cpu_ns;
        if (a->bots.perc_ns < a->pf_perc0 || a->bots.rays < a->pf_rays0) a->pf_perc0 = a->pf_rays0 = 0;   /* new match */
        a->pf_cur[PF_PERC] = a->bots.perc_ns - a->pf_perc0;
        a->pf_perc0 = a->bots.perc_ns;
        for (int i = 0; i < PF_N; ++i) {
            a->pf_sum[i] += a->pf_cur[i];
            if (a->pf_cur[i] > a->pf_max[i]) a->pf_max[i] = a->pf_cur[i];
            a->pf_cur[i] = 0;
        }
        const uint32_t rays = (uint32_t)(a->bots.rays - a->pf_rays0);
        a->pf_rays0 = a->bots.rays;
        a->pf_rays_sum += rays;
        if (rays > a->pf_rays_max) a->pf_rays_max = rays;
        if (a->rend.last.draws > a->pf_draws_max) a->pf_draws_max = a->rend.last.draws;
        if (a->rend.last.tris > a->pf_tris_max) {
            a->pf_tris_max = a->rend.last.tris;
            uint32_t world = 0;
            for (int i = 0; i < 4; ++i) world += a->pf_tri_frame[i];
            a->pf_tri_frame[4] = a->rend.last.tris > world ? a->rend.last.tris - world : 0;   /* HUD batch */
            memcpy(a->pf_tri, a->pf_tri_frame, sizeof a->pf_tri);
        }
        memset(a->pf_tri_frame, 0, sizeof a->pf_tri_frame);
        a->pf_frames++;
    }
#endif
    a->fps_frames++;
    if (t_done - a->fps_t0 >= 1000000000LL) {                   /* M28 FPS counter: 1 s windows */
        a->fps_shown = a->fps_t0 ? (int)((int64_t)a->fps_frames * 1000000000LL / (t_done - a->fps_t0)) : 0;
        a->fps_t0 = t_done;
        a->fps_frames = 0;
    }
    {   /* M28 adaptive quality (not under the pause menu or the settings page) */
        const int64_t interval = a->prev_done_ns ? t_done - a->prev_done_ns : 0;
        a->prev_done_ns = t_done;
        if (a->paused || a->settings_open) {
            a->q_frozen = 1;
        } else if (a->q_frozen) {
            a->q_frozen = 0;
            quality_restart(&a->q, t_done);
        } else if (interval > 0 &&
                   quality_frame(&a->q, t_done, interval, cpu_ns, pacer_target_ns(&a->pacer), a->pacer.mode == PACE_HALF)) {
            const QualityLevel *l = quality_level(&a->q);
            LOGI("quality: level %d of %d -> %dx%d, %.0f m, %s (2 s mean %.1f ms, change %d)", a->q.cur, a->q.n - 1,
                 k_ladder[l->res][0], k_ladder[l->res][1], k_view_dist[l->dist], l->half ? "half" : "full",
                 a->q.last_avg_ms, a->q.changes);
            app_apply_level(a);
        }
    }

#if FEATURE_PERF_OVERLAY
    frame_stats_add(&a->ostats, t_done, cpu_ns, t_swap - t_start, t_done - t_swap, miss_ns);
    if (frame_stats_window_done(&a->ostats, t_done)) {
        frame_stats_summarize(&a->ostats, t_done, &a->osum);
        a->ovl_ms = a->ovl_cpu_n ? ns_to_ms(a->ovl_cpu_acc_ns) / (float)a->ovl_cpu_n : 0.0f;
        a->ovl_max_ms = ns_to_ms(a->ovl_cpu_max_ns);
        a->ovl_cpu_acc_ns = 0;
        a->ovl_cpu_n = 0;
        a->ovl_cpu_max_ns = 0;
        a->in_ms = a->in_cpu_n ? ns_to_ms(a->in_cpu_acc_ns) / (float)a->in_cpu_n : 0.0f;
        a->sim_ms = a->in_cpu_n ? ns_to_ms(a->sim_cpu_acc_ns) / (float)a->in_cpu_n : 0.0f;
        a->sim_cpu_acc_ns = 0;
        a->in_cpu_acc_ns = 0;
        a->in_cpu_n = 0;
#if SR_DEV_TOOLS
        a->sub_ms = a->sub_cpu_n ? ns_to_ms(a->sub_cpu_acc_ns) / (float)a->sub_cpu_n : 0.0f;
        a->sub_cpu_acc_ns = 0;
        a->sub_cpu_n = 0;
#endif
        frame_stats_new_window(&a->ostats, t_done);
    }
#endif
#if SR_DEV_TOOLS
    if (t_done >= a->gl_check_next_ns) {
        a->gl_check_next_ns = t_done + GL_ERROR_CHECK_NS;
        gl_check_errors("frame");
    }
#endif

    if (!a->first_frame_logged) {
        a->first_frame_logged = 1;
        LOGI("first frame presented at %.1f ms after android_main", ns_to_ms(t_done - a->t_start_ns));
        log_self_memory("first_frame");
    }
    if (a->resize_t0_ns > 0) {
        LOGI("resize stall %.1f ms (surface recreate %.1f ms) -> surface %dx%d",
             ns_to_ms(t_done - a->resize_t0_ns), ns_to_ms(a->resize_recreate_ns),
             a->egl.width, a->egl.height);
        a->resize_t0_ns = 0;
    }
    if (frame_stats_window_done(&a->stats, t_done)) app_log_perf(a, t_done);
}

/* ---- Lifecycle ---------------------------------------------------------------- */

static const char *cmd_name(int32_t cmd)
{
    switch (cmd) {
    case APP_CMD_INPUT_CHANGED:        return "INPUT_CHANGED";
    case APP_CMD_INIT_WINDOW:          return "INIT_WINDOW";
    case APP_CMD_TERM_WINDOW:          return "TERM_WINDOW";
    case APP_CMD_WINDOW_RESIZED:       return "WINDOW_RESIZED";
    case APP_CMD_WINDOW_REDRAW_NEEDED: return "WINDOW_REDRAW_NEEDED";
    case APP_CMD_CONTENT_RECT_CHANGED: return "CONTENT_RECT_CHANGED";
    case APP_CMD_GAINED_FOCUS:         return "GAINED_FOCUS";
    case APP_CMD_LOST_FOCUS:           return "LOST_FOCUS";
    case APP_CMD_CONFIG_CHANGED:       return "CONFIG_CHANGED";
    case APP_CMD_LOW_MEMORY:           return "LOW_MEMORY";
    case APP_CMD_START:                return "START";
    case APP_CMD_RESUME:               return "RESUME";
    case APP_CMD_SAVE_STATE:           return "SAVE_STATE";
    case APP_CMD_PAUSE:                return "PAUSE";
    case APP_CMD_STOP:                 return "STOP";
    case APP_CMD_DESTROY:              return "DESTROY";
    default:                           return "UNKNOWN";
    }
}

/* Focus/window loss: Android may never deliver the UP, so release every touch
 * now and let the controls drop ownership immediately. */
static void app_release_touches(App *a)
{
    if (input_active_count(&a->input) == 0) return;
    input_cancel_all(&a->input, clock_now_ns());
    controls_update(&a->controls, &a->input);
    controls_reset(&a->controls);
    a->gin.move_x = a->gin.move_y = 0.0f;
    a->gin.fire_held = 0;
}

#if SR_DEV_TOOLS
/* M29 soak: plays match after match without touches (god mode): PLAY, jump from the helicopter
 * after a random wait, wander the island with turns, short bursts and jumps, RESTART 5 s after
 * the end. Returns 1 when it consumed the frame's input (menu / end screens). */
static uint32_t soak_rand(App *a) { a->soak_rng = a->soak_rng * 1664525u + 1013904223u; return a->soak_rng >> 8; }
static float soak_unit(App *a) { return (float)(soak_rand(a) & 0xFFFF) / 65535.0f; }

static int app_soak_pilot(App *a)
{
    const int64_t now = clock_now_ns();
    if (a->match != a->soak_match) {
        a->soak_match = a->match;
        a->soak_phase_t0 = now;
        a->soak_next_ns = now;
    }
    const float t = (float)ns_to_ms(now - a->soak_phase_t0) / 1000.0f;
    switch (a->match) {
    case MATCH_MENU:
        if (t > 2.0f && a->world.info.ok) { app_start_flight(a); a->soak_matches++; LOGI("soak: match %d", a->soak_matches); }
        return 1;
    case MATCH_FLIGHT:
        if (t > 6.0f + (float)(a->soak_matches % 4) * 5.0f) a->heli_jump = 1;   /* different drop zones */
        return 0;
    case MATCH_DEAD:
    case MATCH_OVER:
        if (t > 5.0f) { app_start_flight(a); a->soak_matches++; LOGI("soak: match %d", a->soak_matches); }
        return 1;
    case MATCH_DROP:
        a->gin.move_x = 0.0f;
        a->gin.move_y = -0.6f;                             /* glide forward */
        return 0;
    default: break;
    }
    if (now >= a->soak_next_ns) {                          /* a new leg every 3-8 s */
        a->soak_next_ns = now + (int64_t)((3.0f + 5.0f * soak_unit(a)) * 1e9f);
        const float ang = soak_unit(a) * 6.2831853f;
        a->soak_mx = 0.35f * sinf(ang);
        a->soak_my = -0.65f - 0.35f * soak_unit(a);        /* mostly forward */
        a->soak_turn = (soak_unit(a) - 0.5f) * 3.0f;
        a->soak_fire = soak_unit(a) < 0.3f ? 20 + (int)(soak_rand(a) % 40) : 0;
        if (a->game.player.blocked || soak_unit(a) < 0.25f) a->gin.jump_pressed = 1;
    }
    a->gin.move_x = a->soak_mx;
    a->gin.move_y = a->soak_my;
    a->gin.sprint = 0;
    game_apply_look(&a->game, a->soak_turn, 0.0f);
    if (a->soak_fire > 0) { a->soak_fire--; a->gin.fire_held = 1; if ((a->soak_fire & 7) == 0) a->w_fire_pressed = 1; }
    if (a->game.player.blocked && (soak_rand(a) & 31) == 0) a->gin.jump_pressed = 1;
    return 0;
}
#endif

static void on_app_cmd(struct android_app *android, int32_t cmd)
{
    App *a = (App *)android->userData;
    LOGI("cmd %s (t=%.1f ms)", cmd_name(cmd), ns_to_ms(clock_now_ns() - a->t_start_ns));

    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        a->has_window = 1;
        app_create_surface(a);
        break;
    case APP_CMD_TERM_WINDOW:
        a->has_window = 0;
        app_release_touches(a);
        egl_surface_destroy(&a->egl);     /* context and GL objects are kept */
        break;
    case APP_CMD_GAINED_FOCUS:
        a->focused = 1;
        app_reset_timing(a);
        break;
    case APP_CMD_LOST_FOCUS:
        a->focused = 0;
        if (app_can_pause(a) && !a->paused) { a->paused = 1; LOGI("match: paused (focus lost) at t %.2f", a->match_t); }
        app_release_touches(a);           /* e.g. notification shade: no UP will come */
        break;
    case APP_CMD_RESUME:
        a->resumed = 1;
        audio_set_active(a->audio, 1);                     /* M30 */
        app_reset_timing(a);
        break;
    case APP_CMD_PAUSE:
        a->resumed = 0;
        audio_set_active(a->audio, 0);                     /* M30: silent in the background */
        app_release_touches(a);
        log_self_memory("pause");
        break;
    case APP_CMD_CONFIG_CHANGED:
        LOGI("config: orientation=%d (1=port 2=land)", AConfiguration_getOrientation(android->config));
        break;
    case APP_CMD_LOW_MEMORY:
        /* M29: nothing is allocated after load (arena + fixed pools) and most of the PSS is clean pages
         * mapped from the APK (map.bin, sights.bin) that the kernel drops and re-reads by itself, so
         * there is no cache to release. Log it; if Android kills the game in the background the next
         * launch is a clean cold start with the settings kept. */
        a->low_memory++;
        LOGW("system reports LOW_MEMORY (#%d)", a->low_memory);
        log_self_memory("low_memory");
        break;
    default:
        break;
    }
}

static int32_t on_input_event(struct android_app *android, AInputEvent *e)
{
    App *a = (App *)android->userData;
    const int32_t type = AInputEvent_getType(e);

    if (type == AINPUT_EVENT_TYPE_KEY) {
        const int32_t key = AKeyEvent_getKeyCode(e);
        /* Unhandled MENU makes NativeActivity open an empty options panel
         * ("AtchDlg") that steals focus and pauses the game (found in M1).
         * Consume it; a later milestone maps it to the pause menu. */
        const int up = AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP;
        if (key == AKEYCODE_BACK && a->map_open && !a->paused && !a->settings_open) {   /* the map closes first */
            if (up) a->map_open = 0;
            return 1;
        }
        if (key == AKEYCODE_BACK && a->med_open && !a->paused && !a->settings_open) {   /* so does the med column */
            if (up) a->med_open = 0;
            return 1;
        }
        if (key == AKEYCODE_BACK && a->crate_open && !a->paused && !a->settings_open) {   /* and a death crate */
            if (up) a->crate_open = 0;
            return 1;
        }
        if ((key == AKEYCODE_BACK || key == AKEYCODE_MENU) && a->settings_open) {   /* M28 */
            if (up) app_close_settings(a);
            return 1;
        }
        if (key == AKEYCODE_MENU || (key == AKEYCODE_BACK && a->match != MATCH_MENU)) {
            /* M27: in a match BACK / MENU open and close the pause menu; on an end screen BACK goes home */
            if (up) {
                if (app_can_pause(a)) {
                    a->paused = (uint8_t)!a->paused;
                    if (a->paused) { a->wctl.scoped = 0; a->controls.stick.sprint_lock = 0; }
                    LOGI("match: %s (key) at t %.2f", a->paused ? "paused" : "resumed", a->match_t);
                } else if (key == AKEYCODE_BACK && (a->match == MATCH_DEAD || a->match == MATCH_OVER)) {
                    app_go_home(a);
                }
            }
            return 1;
        }
        if (key == AKEYCODE_BACK && up) LOGI("back pressed on the start screen: finishing");
        return 0;   /* system default: back on the start screen finishes the activity */
    }
    if (type == AINPUT_EVENT_TYPE_MOTION) return input_on_motion(&a->input, e);
    return 0;
}

/* ---- Entry ------------------------------------------------------------------- */

void android_main(struct android_app *android)
{
    App *a = &g_app;
    memset(a, 0, sizeof *a);
    a->force_565 = DETAIL_RGB565;
    a->android = android;
    /* gear[] = 0: plain clothes until a helmet / vest / backpack is equipped (user after M15). */
    a->t_start_ns = clock_now_ns();
    /* A player can stand still for long stretches (hiding, aiming): never let the screen time out. */
    ANativeActivity_setWindowFlags(android->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
    a->res_index = RES_DEFAULT_INDEX;
    a->res_w = k_ladder[RES_DEFAULT_INDEX][0];
    a->res_h = k_ladder[RES_DEFAULT_INDEX][1];
    a->swap_interval = SWAP_INTERVAL_DEFAULT;
    a->swap_forced = -1;
    a->egl.swap_interval = SWAP_INTERVAL_DEFAULT;
    a->egl.display = EGL_NO_DISPLAY;
    a->egl.context = EGL_NO_CONTEXT;
    a->egl.surface = EGL_NO_SURFACE;
    pacer_init(&a->pacer, PACE_HALF_DEFAULT ? PACE_HALF : PACE_FULL, VSYNC_PERIOD_NS_DEFAULT);
    frame_stats_init(&a->stats, PERF_LOG_PERIOD_NS, a->t_start_ns);
    game_reset(&a->game);
    input_init(&a->input);
    controls_init(&a->controls, SR_DEV_TOOLS);
#if FEATURE_PERF_OVERLAY
    frame_stats_init(&a->ostats, OVERLAY_WINDOW_NS, a->t_start_ns);
    memstat_init(&a->mem);
#endif
#if SR_DEV_TOOLS
    devprop_init(&a->prop_res, "debug.sr.res");
    devprop_init(&a->prop_swap, "debug.sr.swap");
    devprop_init(&a->prop_pace, "debug.sr.pace");
    devprop_init(&a->prop_load, "debug.sr.load");
    devprop_init(&a->prop_ptime, "debug.sr.ptime");
    devprop_init(&a->prop_font, "debug.sr.fonttest");
    devprop_init(&a->prop_scene, "debug.sr.scene");
    devprop_init(&a->prop_m4load, "debug.sr.m4load");
    devprop_init(&a->prop_m4fill, "debug.sr.m4fill");
    devprop_init(&a->prop_m4tex, "debug.sr.m4tex");
    devprop_init(&a->prop_m4order, "debug.sr.m4order");
    devprop_init(&a->prop_bench, "debug.sr.bench");
    devprop_init(&a->prop_gputime, "debug.sr.gputime");
    devprop_init(&a->prop_maptest, "debug.sr.maptest");
    devprop_init(&a->prop_mapfail, "debug.sr.mapfail");
    devprop_init(&a->prop_tex, "debug.sr.tex");
    devprop_init(&a->prop_tp, "debug.sr.tp");
    devprop_init(&a->prop_drop, "debug.sr.drop");
    devprop_init(&a->prop_give, "debug.sr.give");
    devprop_init(&a->prop_hurt, "debug.sr.hurt");
    devprop_init(&a->prop_botsnear, "debug.sr.botsnear");
    devprop_init(&a->prop_god, "debug.sr.god");
    devprop_init(&a->prop_ovl, "debug.sr.ovl");
    devprop_init(&a->prop_ctxlost, "debug.sr.ctxlost");
    devprop_init(&a->prop_soak, "debug.sr.soak");
    devprop_init(&a->prop_matchtime, "debug.sr.matchtime");
    devprop_init(&a->prop_botkill, "debug.sr.botkill");
    devprop_init(&a->prop_botfight, "debug.sr.botfight");
    devprop_init(&a->prop_botdump, "debug.sr.botdump");
    devprop_init(&a->prop_slopetest, "debug.sr.slopetest");
    devprop_init(&a->prop_raybench, "debug.sr.raybench");
    devprop_init(&a->prop_dummies, "debug.sr.dummies");
    devprop_init(&a->prop_gear, "debug.sr.gear");
    devprop_init(&a->prop_orbit, "debug.sr.orbit");
    devprop_init(&a->prop_armed, "debug.sr.armed");
    devprop_init(&a->prop_posetest, "debug.sr.posetest");
    devprop_init(&a->prop_lootseed, "debug.sr.lootseed");
    devprop_init(&a->prop_lootstress, "debug.sr.lootstress");
    devprop_init(&a->prop_where, "debug.sr.where");
    a->scene = SCENE_PLAYER;
    a->m4p.load_pct = 100;
    a->m4p.use_etc1 = 1;
#endif

    /* M28: the player's settings (resolution, frame rate, view distance, look) */
    {
        const int ok = settings_load(&a->set, android->activity->internalDataPath);
        LOGI("settings: %s", ok ? "loaded" : "defaults");
        app_apply_settings(a);
    }

    a->audio = audio_init(android->activity->assetManager);   /* M30 (NULL = silent) */
    audio_set_master(a->audio, k_sound_vol[a->set.sound]);
    a->sfx_rng = 0x50D5EEDu;
    a->snd_hp = 100.0f;

    android->userData = a;
    android->onAppCmd = on_app_cmd;
    android->onInputEvent = on_input_event;

    log_startup_facts(a);

    /* Baked map: loaded before any window exists (PLAN.md 6.3). */
    log_self_memory("before_map");
    world_load(&a->world, android->activity->assetManager, "map.bin");
    log_self_memory("after_map");
    mapui_build(&a->mapui, &a->world);
    LOGI("map ui: %d road runs, %d buildings", a->mapui.nseg, a->mapui.nhouse);
    {
        StrBuf s;
        sb_init(&s, a->map_line, (int)sizeof a->map_line);
        if (a->world.info.ok) {
            sb_str(&s, "MAP SEED ");  sb_u32(&s, (uint32_t)a->world.info.seed);
            sb_str(&s, " V");         sb_u32(&s, a->world.info.version);
            sb_str(&s, " ");          sb_fixed(&s, a->world.info.t_total_ms, 0);
            sb_str(&s, "MS T");       sb_i32(&s, a->world.towns);
            sb_str(&s, " C");         sb_i32(&s, a->world.nsites - a->world.towns);
            sb_str(&s, " RD ");       sb_fixed(&s, a->world.road_km, 1);
            sb_str(&s, "KM W");       sb_fixed(&s, a->world.water_pct, 0);
            sb_str(&s, "% H");        sb_i32(&s, a->world.nhouses);
        } else {
            sb_str(&s, "MAP ERROR");
        }
    }

    while (!android->destroyRequested) {
        /* Drain events; block while inactive so a paused game uses no CPU. */
        for (;;) {
            struct android_poll_source *source = NULL;
            const int ident = ALooper_pollOnce(app_is_active(a) ? 0 : -1, NULL, NULL, (void **)&source);
            if (ident == ALOOPER_POLL_TIMEOUT) break;
            if (ident == ALOOPER_POLL_ERROR) {
                LOGE("ALooper_pollOnce error; finishing");
                ANativeActivity_finish(android->activity);
                break;
            }
            if (source) source->process(android, source);
            if (android->destroyRequested) break;
        }
        if (android->destroyRequested) break;
        if (app_is_active(a)) app_frame(a);
    }

    /* No surface is current here (TERM_WINDOW released it), so GL objects are
     * not deleted one by one: destroying the context frees them all. */
    renderer_gl_lost(&a->rend);
    audio_shutdown(a->audio);                             /* M30 */
    a->audio = NULL;
    world_geometry_release(&a->world);
#if FEATURE_PERF_OVERLAY
    memstat_close(&a->mem);
#endif
    egl_shutdown(&a->egl);
    log_self_memory("exit");
    LOGI("android_main exit after %.1f ms, %u frames", ns_to_ms(clock_now_ns() - a->t_start_ns), a->frames_total);
}
