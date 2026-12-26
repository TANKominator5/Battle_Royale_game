/*
 * Survive Royale - every tunable lives here (PLAN.md section 2.6).
 * Later milestones add their groups (quality, memory, world, camera, player,
 * drop, match, AI, controls) to this one file. Never scatter magic numbers.
 */
#ifndef SR_CONFIG_H
#define SR_CONFIG_H

/* ---- Identity ---------------------------------------------------------- */
#define GAME_NAME     "Survive Royale"
#define GAME_VERSION  "0.0.53-map"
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
#ifndef FEATURE_AUDIO
#define FEATURE_AUDIO 1                 /* M30: OpenSL ES sound effects (scripts\build.ps1 -NoAudio builds 0) */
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
#define RES_LADDER_COUNT         6
#define RES_LADDER_INIT          { {854, 480}, {720, 405}, {640, 360}, {569, 320}, {480, 270}, {427, 240} }
#define RES_DEFAULT_INDEX        1      /* 720x405: chosen by the user at VC1 (M8) */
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

/* ---- World / view (M6) ---------------------------------------------------- */
#define NEAR_PLANE_M             0.2f   /* close to walls indoors without slicing them (24-bit depth: ~2 cm at 250 m) */
#define FAR_PLANE_M              250.0f
#define FOG_START_M              60.0f
#define FOG_END_M                240.0f
#define VIEW_FOV_DEG             60.0f  /* vertical */
#define DETAIL_RGB565            1      /* ETC1's shared modifier leaks panel seams into the grass */
/* GLSL decimal literals for the world and soldier vertex shaders. */
#define SCENE_CONTRAST           1.15
#define SCENE_PIVOT              0.42
#define SCENE_SATURATION         1.20
#define SCENE_SHADOW_FLOOR       0.70
#define SURFACE_GRAIN            0.35
#define SURFACE_PATTERN          0.70
#define CLOTH_PATTERN            0.72f
#define SKY_UPPER_RGB            { 188, 207, 220 }, { 152, 188, 216 }, { 107, 161, 207 }, { 85, 144, 198 }
#define SKY_APEX_RGB             { 78, 138, 194 }
#define TERRAIN_VIEW_DIST        FAR_PLANE_M  /* distance cull = far plane; fog is opaque by 240 m */
#define TERRAIN_LOD0_M           80.0f  /* chunk centre closer -> LOD0, farther -> LOD1 ... */
#define TERRAIN_LOD0_HYST_M      4.0f   /* ... with 8 m of hysteresis */
#define TERRAIN_LOD0_AIR_M       40.0f  /* M31: under the parachute and while the landing camera eases in (60 until milestone 3) */
#define TERRAIN_MAX_DRAWS_AIR    18     /* milestone 3: chunks drawn low under the parachute ... */
#define DROP_MAX_DRAWS           40     /* ... up to this many 60 m and more above the ground (the helicopter draws 48) */
#define TERRAIN_MAX_DRAWS        24     /* nearest visible chunks; logged when the cap bites */
#define SKY_FOG_R                0xB8   /* fog colour = sky colour at the horizon */
#define SKY_FOG_G                0xC2
#define SKY_FOG_B                0xC4
/* Debug fly camera (dev scene until the player camera in M9). */
#define FLY_SPEED                20.0f  /* m/s at full stick; FIRE held = x4 */
#define FLY_CLIMB                12.0f  /* m/s: JUMP up, R down */
#define FLY_MIN_AGL              1.5f   /* metres above the terrain */
#define FLY_MAX_Y                300.0f

/* ---- Player + third-person camera (M9) ----------------------------------- */
#define PLAYER_RUN_SPEED         5.5f   /* m/s at full stick */
#define PLAYER_SPRINT_SPEED      6.6f   /* m/s while sprint-locked */
#define PLAYER_SIDE_FACTOR       0.80f  /* strafing speed / forward speed (user: PUBG-style movement) */
#define PLAYER_BACK_FACTOR       0.55f  /* backpedalling speed / forward speed */
#define PLAYER_CROUCH_FACTOR     0.45f  /* crouched speed / standing speed (M19) */
#define CAM_CROUCH_DROP_M        0.45f  /* the camera follows the head down when crouched */

/* ---- Match start: helicopter (M20) ---- */
#define FLIGHT_SPEED_MPS         36.0f  /* user after M20: slower (was 42) */
#define FLIGHT_ALT_EXTRA_M       30.0f  /* user after M20: higher - added to the baked 120 m (map stays locked) */
#define FLIGHT_MAX_S             40.0f  /* auto-eject at the latest after this */
#define FLIGHT_EJECT_MARGIN_M    60.0f  /* auto-eject this far before the last land on the path */
#define FLIGHT_CAM_DIST_M        24.0f  /* orbit camera around the helicopter */
#define FLIGHT_FOG_START_M       130.0f /* the fog moves out in the air */
#define FLIGHT_FOG_END_M         360.0f
#define FLIGHT_FAR_PLANE_M       370.0f
#define FLIGHT_MAX_DRAWS         48     /* terrain chunks drawn from the air (LOD1 by distance) */
/* Descent (M21, user references): freefall glide, then an automatic parachute. Speeds measured in the user's second
 * reference video (docs/perf_log.md), freefall x 0.40 and canopy x 0.45 for our lower drop and smaller island: looking
 * level with the stick forward covers the ground, looking down with it drops straight and fast. */
#define FALL_SINK_MPS            14.0f  /* belly down, whatever the stick (video 35) */
#define FALL_DIVE_SINK_MPS       26.0f  /* full dive (video 65) */
#define FALL_BRAKE_SINK_MPS      10.0f  /* stick back: spread out, slower */
#define FALL_GLIDE_MPS           3.0f   /* forward drift with the stick neutral */
#define FALL_FWD_MPS             16.5f  /* stick forward, looking level: covers the most ground (video 41) */
#define FALL_DIVE_GLIDE_MPS      1.5f   /* full dive: almost straight down (video 0 - 2) */
#define FALL_SIDE_MPS            11.0f  /* stick sideways (video 25 - 28) */
#define FALL_LOOK_LEVEL_DEG      35.0f  /* looking down less than this glides level ... */
#define FALL_LOOK_DIVE_DEG       55.0f  /* ... and this far is a full dive (LOOK_PITCH_LIMIT is 60) */
#define FALL_SINK_ACC            9.3f   /* m/s2: the falling speed builds up and bleeds off gradually ... */
#define FALL_SINK_TAU            0.55f  /* ... and eases into its new value, s */
#define FALL_FWD_ACC             12.0f  /* forward speed builds up slowly ... */
#define FALL_FWD_TAU             0.60f
#define FALL_FWD_LOSS_ACC        28.0f  /* ... but tipping into a dive kills it at once */
#define FALL_FWD_LOSS_TAU        0.30f
#define FALL_TILT_DEG            78.0f  /* body tilt in freefall (belly down) */
#define CHUTE_AUTO_OPEN_M        40.0f  /* the parachute opens by itself at this height above the ground (user: lower, was 55) */
#define ROOF_SLIDE_MPS           5.0f   /* a gable roof slides the descending player off (M21) */
#define CHUTE_OPEN_S             1.0f   /* canopy unfolds */
#define CHUTE_SINK_MPS           3.2f   /* stick released: floats furthest (video 6.4 - 7.2) */
#define CHUTE_FWD_SINK_MPS       6.1f   /* stick forward (video 13 - 14.5) */
#define CHUTE_DIVE_SINK_MPS      7.7f   /* ... and looking down (video 17.2) */
#define CHUTE_FWD_MPS            5.9f   /* glide forward, stick neutral (video 13) */
#define CHUTE_FWD_MAX_MPS        7.2f   /* stick forward (video 16) */
#define CHUTE_DIVE_FWD_MPS       5.4f   /* ... and looking down (video 11 - 13) */
#define CHUTE_SIDE_MPS           5.0f
#define CHUTE_BRAKE_ACC          20.0f  /* m/s2: the filled canopy brakes the fall (video 148 -> 60 km/h in 1 s) */
#define CHUTE_SLOW_TAU           0.50f  /* sinking slower / faster eases in over this, s */
#define CHUTE_FAST_TAU           0.90f
#define DROP_CAM_DIST_M          5.5f   /* camera behind the falling soldier */
#define CHUTE_CAM_DIST_M         12.5f  /* ... and further back under the canopy, which stays in frame */
#define CHUTE_CAM_PITCH_DEG      -28.0f /* looking down further than this under the canopy tips the camera less, ... */
#define CHUTE_CAM_PITCH_K        0.5f   /* ... by this factor: from straight above the canopy would hide the soldier */
/* Descent animation (user reference video after M31): look only. */
#define FALL_TILT_FWD_DEG        112.0f /* stick forward: the body tips with the view, this far when looking level (video) ... */
#define FALL_TILT_MIN_DEG        84.0f  /* ... from flat when looking up ... */
#define FALL_TILT_MAX_DEG        162.0f /* ... to a head-down dive */
#define FALL_TILT_BRAKE_DEG      52.0f  /* stick back: sits up, arms high in a V, knees wide */
#define FALL_BANK_DEG            42.0f  /* stick sideways: rolls into the drift */
#define FALL_TURN_BANK           0.12f  /* ... plus this many degrees of roll per deg/s of turning */
#define FALL_BANK_MAX_DEG        50.0f
#define FALL_TURN_ARMS           0.0035f /* turning opens the arms and legs like the stick does, per deg/s */
#define FALL_ARM_HZ              1.7f   /* the arms answer the stick first ... */
#define FALL_BODY_HZ             1.05f  /* ... the body tips over in about 0.8 s ... */
#define FALL_ROLL_HZ             0.95f  /* ... and rolls into a turn in about 0.6 s ... */
#define FALL_LEG_HZ              1.05f  /* ... and the legs trail and swing past */
#define FALL_EXIT_ROLL_DPS       -220.0f /* leaving the door: a kick of roll to the left, which rights itself */
#define FALL_WOBBLE_DEG          1.2f   /* slow float of the body on the air */
#define FALL_FLUTTER_DEG         1.3f   /* quick flutter of the forearms and shins at full speed */
#define FALL_BOB_M               0.035f /* rise and fall on the air */
#define CHUTE_BUNDLE             0.30f  /* share of CHUTE_OPEN_S the canopy stays a bundle, streaming off the pack */
#define CHUTE_LINE_STRETCH       0.42f  /* ... until the lines are out ... */
#define CHUTE_FILL               0.66f  /* ... and until the cells are full (the video: 0.2 s from ball to wing) */
#define CHUTE_JOLT_HZ            0.95f  /* the opening swings the body from belly-down to hanging ... */
#define CHUTE_JOLT_DAMP          0.38f  /* ... past vertical and back (damping ratio) */
#define CHUTE_JOLT_DPS           270.0f /* ... but never whips round faster than this, even out of a full dive */
#define CHUTE_PULL_ROLL          -170.0f /* reaching for the handle rolls the body, right shoulder up, deg/s */
#define CHUTE_PITCH_DEG          30.0f  /* stick forward: canopy and lines lean ahead of the body as one rig */
#define CHUTE_LOOK_DEG           12.0f  /* ... and this much more when also looking down (video: the fast descent) */
#define CHUTE_BACK_DEG           12.0f  /* stick back: ... and lean back */
#define CHUTE_PITCH_HZ           0.70f
#define CHUTE_PITCH_DAMP         0.85f
#define CHUTE_BANK_DEG           15.0f  /* stick sideways: the rig banks into the drift */
#define CHUTE_TURN_BANK          0.12f  /* ... plus degrees of bank per deg/s of turning */
#define CHUTE_BANK_HZ            0.60f
#define CHUTE_BANK_DAMP          0.70f
#define CHUTE_SWING              0.85f  /* the hanging body takes up this share of the rig's pitch ... */
#define CHUTE_SWING_HZ           0.55f  /* ... late and swinging: a pendulum under the canopy */
#define CHUTE_SWING_DAMP         0.35f
#define CHUTE_LEG_HZ             1.10f  /* the legs dangle behind the body's swing */
#define CHUTE_LEG_DAMP           0.30f
#define CHUTE_FLARE_S            1.9f   /* this long before touchdown the toggles come down, the legs rise and the rig levels ... */
#define CHUTE_REACH_S            0.38f  /* ... and this long before it the legs reach for the ground */
#define CHUTE_TOE_M              0.12f  /* ankle to toe: keeps the soles on the ground at touchdown */
#define CHUTE_CALM_M             4.0f   /* swing and bank settle below this height: neutral at touchdown */
#define LAND_BLEND_S             1.4f   /* after landing the camera eases in to the shoulder view (user after M21b) */
#define LAND_PITCH_DEG           -8.0f  /* ... and tilts up from looking down to about this */
#define CHUTE_COLLAPSE_S         1.2f   /* the canopy collapses behind the landed player */
#define MENU_ORBIT_R_M           480.0f /* start screen: slow orbit around the island */
#define MENU_ORBIT_ALT_M         150.0f

/* ---- Soldier (M15) ---- */
#define ACTOR_LOD0_M             15.0f  /* near model below this camera distance */
#define ACTOR_LOD1_M             60.0f  /* mid model below this, far model beyond */
#define ACTORS_MAX_DRAW          40     /* soldiers + helicopter + chutes per frame (capacity) */
/* Triangle governor (re-profile 2026-12-13: towns peaked at 19.3k): soldiers get the room left under
 * TRI_HEAVY_CAP after the scenery and a reserve for loot, effects and the HUD drawn later in the frame. */
#define TRI_HEAVY_CAP            20000  /* PLAN.md section 3: heavy scenes, hard cap */
#define TRI_LATE_RESERVE         3200   /* loot + fx + HUD, including combat bursts */
#define TRI_HEAVY_SCENERY        12000  /* scenery above this: loot keeps fewer full models */
#define LOOT_DETAIL_MAX_HEAVY    4      /* full loot models per near cell in heavy views (else LOOT_DETAIL_MAX) */
#define ACTOR_DRAW_DIST_M        250.0f
#define ANIM_WALK_MAX_MPS        2.0f   /* pure walk cycle up to this speed */
#define ANIM_RUN_MIN_MPS         4.0f   /* pure run cycle from this speed */
#define ANIM_WALK_CYCLE_M        1.5f   /* metres per gait cycle (two steps): stride matches speed */
#define ANIM_RUN_CYCLE_M         2.6f
#define ANIM_CROUCH_CYCLE_M      1.1f
#define ANIM_LAND_S              0.38f  /* landing: knees give, then push back up */
#define ANIM_LAND_FLEX           0.75f  /* knee bend after a normal standing jump (1 = 88 deg) */
#define ANIM_LAND_MIN_MPS        2.0f   /* slower touchdowns (kerbs, stairs) do not bend the knees */
#define ANIM_TURN_DEG_S          900.0f /* body turn rate (the player follows the camera) */
/* Running at an angle to the view. Aiming, hitting or going backwards the chest keeps the facing: */
#define ANIM_HIP_TWIST           0.30f  /* share of the turn taken by the pelvis; the thighs turn for the rest (user: the waist split) */
#define ANIM_TORSO_FOLLOW        0.20f  /* share of the turn the upper body follows (user); the head keeps looking ahead */
/* ... otherwise the whole body turns into the run and leans that way (user reference video): */
#define ANIM_RUN_HIP             0.95f  /* shares of the turn: pelvis, */
#define ANIM_RUN_CHEST           0.95f  /* chest */
#define ANIM_RUN_HEAD            0.92f  /* and head */
#define ANIM_RUN_LEAN_DEG        16.0f  /* extra lean into the run at 45 degrees and more (video: 30 in all) */
#define ANIM_RUN_ELBOW_DEG       45.0f  /* empty hands: the elbow opens this much as the arm swings back */
#define ANIM_LEG_TURN_DEG_S      540.0f /* the legs turn first ... */
#define ANIM_RUN_TURN_HZ         2.6f   /* ... then hips, chest and head (video: half way in 0.11 - 0.17 s, no overshoot) */
#define ANIM_FACE_HZ             4.5f   /* back to the view when aiming or hitting ... */
#define ANIM_FACE_HOLD_S         0.45f  /* ... and this long after it, so a tapped shot does not leave sideways */
#define DEV_DUMMIES_MAX          6      /* dev: animated soldiers around the player (debug.sr.dummies) */
#define LOOT_MARKER_SCALE        1.35f  /* loot drawn larger than life so it reads on a 4.5" screen */
#define PICKUP_REACH_M           1.8f   /* PICK UP appears for the nearest item within this */
#define CTRL_LABEL_CAP           13.0f  /* button label capital height, reference units (M18 HUD font) */
#define INV_CAP_NONE             50.0f  /* backpack capacity (PLAN 7.2) */
#define INV_CAP_L1               150.0f
#define INV_CAP_L2               200.0f
#define INV_CAP_L3               250.0f
#define INV_VEST_L1              30.0f  /* vests add room too (user after milestone 3) */
#define INV_VEST_L2              40.0f
#define INV_VEST_L3              50.0f
#define SLOT_DROP_HOLD_S         0.8f   /* hold a weapon slot this long to drop the weapon */
#define PLAYER_JUMP_V            4.2f   /* m/s */
#define GRAVITY                  9.8f
#define PLAYER_SLOPE_MAX_TAN     0.8391f /* tan(40 deg): steeper uphill steps are refused */
#define PLAYER_WADE_MAX_M        1.2f   /* deepest water the player may enter */
#define PLAYER_SPAWN_X           500.0f /* searched outward for dry land */
#define PLAYER_SPAWN_Z           520.0f
#define CAM_PIVOT_Y              1.50f  /* pivot height above the feet */
#define CAM_BACK_M               1.8f   /* user after M15: closer (was 3.6, 2.9, 2.4, 2.0) */
#define CAM_RIGHT_M              0.30f  /* shoulder offset (0 = centred camera); user after M15: was 0.6 */
#define CAM_UP_M                 0.30f
#define CAM_ADS_BACK_M           1.3f
#define CAM_ADS_RIGHT_M          0.45f
#define CAM_ADS_FOV_DEG          45.0f
#define CAM_GROUND_PAD_M         0.25f  /* camera stays this far above the terrain */
#define CAM_WALL_PAD_M           0.25f  /* camera stops this far in front of CAMERA colliders */
#define CAM_HIDE_PLAYER_M        0.8f   /* hide the character when the camera is this close to its head */
#define PLAYER_RADIUS_M          0.35f  /* collision cylinder (M12) */
#define PLAYER_HEIGHT_M          1.80f
#define LOOT_SCOPE_PCT           18     /* M22: share of weapon spots that hold a sight instead */
#define LOOT_PER_POINT           2      /* items per baked loot point (user after M25: loot was scarce) */
#define LOOT_PER_POINT_MAX       4
#define LOOT_EXTRA_PCT           40     /* chance of one more */
/* Damage and healing (M23, PLAN.md 7.1-7.2). */
#define SOLDIER_HIT_R            0.32f  /* hit cylinder */
#define SOLDIER_HIT_H            1.80f
#define SOLDIER_HIT_CROUCH_H     1.25f
#define HURT_SHOW_S              1.6f   /* damage direction arc on screen */
#define MED_CAP_SMALL            75.0f  /* bandage / first-aid kit cap */
#define MED_BANDAGE_S            4.0f
#define MED_BANDAGE_HP           10.0f
#define MED_FIRSTAID_S           6.0f
#define MED_SHOT_S               4.0f
#define MED_SHOT_HP              40.0f
#define MED_SHOT_OVER_S          20.0f
#define MED_MOVE_FACTOR          0.45f  /* walking speed while using a med */
#define MED_DRINK_S              3.0f   /* electrolyte drink (user): 3 s to drink ... */
#define MED_DRINK_HP             25.0f  /* ... then +25 HP over ... */
#define MED_DRINK_OVER_S         15.0f  /* ... 15 s (up to 100) */
#define LOOT_KNIFE_PCT           6      /* weapon spots that hold a knife instead */
/* Melee (user after milestone 3): fists with nothing in hand, the knife once picked up. */
#define MELEE_FIST_S             0.45f  /* one punch */
#define MELEE_KNIFE_S            0.55f  /* one slash */
#define MELEE_HIT_U              0.30f  /* the blow lands at this share of the swing */
#define MELEE_FIST_DMG           15.0f  /* torso; head x1.5, legs x0.8 */
#define MELEE_KNIFE_DMG          45.0f
#define MELEE_FIST_M             1.4f   /* reach from the chest */
#define MELEE_KNIFE_M            1.8f
#define SWAP_EMPTY_S             0.4f   /* putting the gun away (taking one up uses its draw time) */
#define CRATE_REACH_M            2.2f   /* death crate: PICK UP reads OPEN this close (user after milestone 3) */
#define CRATE_CLOSE_M            3.5f   /* ... and its panel closes past this */
#define FALL_SAFE_MPS            9.5f   /* landing faster than this hurts (about a 4.6 m drop) */
#define FALL_DMG_PER_MPS         9.0f
#define HITMARK_S                0.22f
#define DUMMY_RESPAWN_S          4.0f   /* dev targets */
#define MATCH_LEN_S              600.0f /* alive at 10:00 = YOU SURVIVED (PLAN 7.4) */
/* Bots (M24, PLAN.md 7.3). */
#define BOT_LAND_MIN_S           5.0f   /* land between these match times */
#define BOT_LAND_MAX_S           60.0f
#define BOT_LOOT_RADIUS_M        80.0f
#define BOT_LOOT_MIN_S           45.0f
#define BOT_LOOT_MAX_S           90.0f
#define BOT_LOOT_PICKUPS         4
#define BOT_ARRIVE_M             1.0f
#define BOT_NODE_M               4.0f   /* road nodes count as reached within this */
#define BOT_PICK_M               1.3f
#define BOT_FEELER_M             4.0f
#define BOT_TURN_DPS             240.0f
#define BOT_NEAR_M               200.0f /* decisions 10 Hz inside, 2 Hz outside */
#define BOT_STUCK_MOVE_M         0.6f   /* less than this in a second = no progress */
#define BOT_STUCK_SIDE_S         2.0f
#define BOT_STUCK_NEWGOAL_S      4.0f
#define BOT_STUCK_TELEPORT_S     8.0f
#define BOT_TELEPORT_HIDE_M      80.0f  /* only teleport when the player is at least this far */
#define BOT_BODY_S               12.0f  /* a dead bot's body stays this long */
/* Bot combat (M25, PLAN.md 7.3). */
#define BOT_SEE_M                150.0f
#define BOT_CONE_COS             0.5736f /* 110 degree view cone */
#define BOT_SEE_ALWAYS_M         12.0f  /* all round when this close */
#define BOT_HEAR_M               120.0f
#define BOT_EYE_Y                1.55f
#define BOT_REACT_MIN_S          0.7f   /* user: bots killed too fast (was 0.5 - 0.9) */
#define BOT_REACT_MAX_S          1.2f
#define BOT_SPREAD_MUL           4.8f   /* x the gun's spread (2.5 before the guns were tightened: bots stay as accurate as before) */
#define BOT_AIM_ERR_DEG          0.6f
#define BOT_ADS_M                40.0f  /* aimed spread beyond this */
#define BOT_MIN_SPREAD_DEG       2.5f   /* user: no bot is more accurate than this, whatever the gun (LONGBOW aimed = 0) */
#define BOT_DMG_MULT             0.55f  /* user: bots killed too fast (was 0.7) */
#define BOT_SEMI_EXTRA_S         0.18f  /* semi-auto: time between trigger pulls */
#define BOT_PAUSE_MIN_S          0.4f   /* between bursts */
#define BOT_PAUSE_MAX_S          0.9f
#define BOT_AIM_TURN_DPS         300.0f
#define BOT_CLOSE_IN             1.2f   /* x the gun's full-damage range */
#define BOT_FLEE_HP              30.0f
#define BOT_FLEE_M               45.0f
#define BOT_FLEE_S               10.0f
#define BOT_UNARMED_FLEE_M       25.0f
#define BOT_CHASE_S              10.0f
#define BOT_INVEST_S             5.0f   /* looking round at the point */
#define BOT_SCAN_DPS             90.0f
#define BOT_HURT_ALERT_S         2.0f   /* all-round view after a hit */
/* M26 (PLAN 7.3-7.4): hints, far duels, HUNT. */
#define BOT_FAR_M                200.0f /* bots meeting beyond this from the player duel in the abstract */
#define BOT_DUEL_MIN_S           3.0f
#define BOT_DUEL_MAX_S           8.0f
#define BOT_DUEL_COST_MIN        10.0f  /* HP the winner loses */
#define BOT_DUEL_COST_MAX        55.0f
#define BOT_HINT_FIRST_S         90.0f  /* first hint (bots have landed and looted a little) */
#define BOT_HINT_PERIOD_S        60.0f
#define BOT_HINT_JITTER_S        10.0f
#define BOT_HINT_LATE_S          30.0f  /* with <= 3 bots left */
#define BOT_HINT_MIN_M           30.0f  /* the hint is this far off the player's real position */
#define BOT_HINT_MAX_M           60.0f
#define BOT_HUNT_PERIOD_S        3.0f   /* the last bot gets the exact position this often */
#define BOT_HUNT_LOOT_S          30.0f  /* unarmed last bot: loot this long, then it finds a gun */
#define BOT_HUNT_HEAL_HP         60.0f  /* the hunter heals below this when out of sight */
#define BOT_HUNT_CLOSE_M         30.0f  /* the hunter closes in to this range */
#define BOT_HUNT_START_S         75.0f  /* user after milestone 3: from now on one bot at a time comes for the player ... */
#define BOT_HUNT_GAP_S           40.0f  /* ... the next one this long after the last hunter dies ... */
#define BOT_HUNT_GAP_MIN_S       15.0f  /* ... shrinking to this by the end of the match */
#define BOT_RELOOT_S             20.0f  /* roaming under-equipped: look for loot again after this */
/* Weapons (M22; per-gun stats and recoil live in game/weapons.c). */
#define SCOPE_IN_S               0.14f  /* raising / lowering the sight */
#define SCOPE_RD_FOV_LESS        4.0f   /* red dot: a little tighter than the iron sights */
#define SCOPE_EYE_Y_M            1.58f  /* eye height through the sight (standing) */
#define SCOPE_EYE_CROUCH_M       0.45f  /* ... lower when crouched */
#define SPREAD_MOVING_MUL        1.3f   /* user: bullets too inaccurate (was 1.5) */
#define SPREAD_AIR_MUL           2.5f
#define SPREAD_CROUCH_MUL        0.8f
#define BLOOM_PER_SHOT           0.08f  /* x hip spread (was 0.12) */
#define BLOOM_MAX                0.5f   /* was 0.8 */
#define BLOOM_DECAY              4.0f   /* 1/s */
#define RECOIL_RECOVER_DELAY     0.12f  /* s after the last shot */
#define RECOIL_CROUCH_MUL        0.8f
#define BURST_RESET_S            0.30f
#define PUNCH_DECAY              14.0f  /* 1/s */
#define SHOT_RANGE_M             400.0f /* hitscan ray length */
#define FX_FLASH_S               0.055f
#define FX_SMOKE_S               0.19f
#define FX_FLASH_LENGTHS         {0.21f,0.34f,0.26f,0.22f,0.39f,0.36f,0.45f,0.40f,0.49f,0.54f,0.52f}
#define FX_FLASH_SPREAD          0.44f
#define FX_FLASH_HALO            0.69f
#define FX_FLASH_CORE            0.22f
#define FX_FLASH_RAYS            5
#define FX_TRACER_MIN_W          0.008f
#define FX_SMOKE_RADIUS_M        0.16f
#define FX_TRACERS               32
#define FX_PUFFS                 16
#define FX_NEAR_M                40.0f
#define FX_IMPACT_MAX_M          145.0f
#define FX_CHIP_S                0.22f
#define FX_GRAVITY               9.81f
#define FX_SPARK_SPEED           5.5f
#define FX_CHIP_SPEED            2.1f
#define FX_SPARK_WIDTH_M         0.017f
#define FX_CHIP_WIDTH_M          0.021f
#define FX_SPARK_TRAIL_S         0.044f
#define FX_WOOD_TRAIL_S          0.034f
#define FX_CHIP_TRAIL_S          0.018f
#define FX_MAX_QUADS             320
#define FX_IMPACT_QUADS          84
#define FX_TRACER_MPS            380.0f
#define FX_TRACER_LEN_M          4.5f
#define FX_TRACER_PX_W           0.00165f
#define FX_PUFF_S                0.32f
#define FX_PUFF_R                0.24f
#define COLL_STEP_M              0.35f  /* colliders whose top is this close to the feet are stepped over */
/* Window vault (user after M21c): JUMP next to a window climbs through it.
 * Reworked after M31 (user: "bad and doesn't work in many places"): hands on
 * the sill, hop with the knees tucked, over the sill bent forward under the
 * lintel, drop and land on the far side - all inside VAULT_S. */
#define VAULT_S                  0.85f  /* duration, ending on the floor beyond (short drops) */
#define VAULT_PLANT_U            0.10f  /* hands on the sill: the feet leave the ground */
#define VAULT_UP_U               0.30f  /* progress where the feet clear the sill */
#define VAULT_DROP_U             0.55f  /* progress where the drop on the far side starts */
#define VAULT_CLEAR_M            0.08f  /* feet above the sill while crossing */
#define VAULT_NEAR_M             0.18f  /* body centre before the near wall face when the feet clear the sill */
#define VAULT_FAR_M              0.15f  /* ... and past the far face when the drop starts */
#define VAULT_DROP_MAX_M         1.7f   /* deeper drops (upper floors) leave the vault falling */
#define VAULT_REACH_M            1.1f   /* pane within this distance ahead */
#define VAULT_SILL_MIN_M         0.4f   /* sill height above the feet */
#define VAULT_SILL_MAX_M         1.45f
#define VAULT_OPEN_MIN_M         0.8f   /* opening height (bunker slits are too small) */
#define VAULT_WIDTH_MIN_M        0.7f
#define VAULT_FACING_COS         0.5f   /* within 60 deg of facing the window */
#define VAULT_LAND_M             0.55f  /* landing point beyond the wall face */
#define VAULT_BODY_HALF_M        0.27f  /* shoulder half-width: the path stays this far inside the jambs */
#define VAULT_TUCK_H_M           0.95f  /* body height over the sill (bent double) */
#define VAULT_CAM_NEAR_M         0.45f  /* camera distance behind the head as it follows through the window */
#define VAULT_CAM_PAD_M          0.28f  /* the camera pivot stays this far inside the opening */
#define VAULT_HOLD_M             0.12f  /* hands on the sill this far in from its near edge */
#define VAULT_HOLD_UP_M          0.07f  /* ... the wrist this far above it (the hand's thickness) */
/* Soldier skeleton (actors.bin rest pose, metres) for the vault pose's hand reach. */
#define ANIM_SK_PELVIS_Y         0.98f
#define ANIM_SK_CHEST_Y          1.05f
#define ANIM_SK_SHOULDER_Y       1.44f
#define ANIM_SK_HIP_Y            0.93f
#define ANIM_SK_UARM_M           0.27f
#define ANIM_SK_FARM_M           0.29f
#define ANIM_SK_THIGH_M          0.43f
#define ANIM_SK_SHIN_M           0.50f  /* knee to sole */
#define PLAYER_STEP_DOWN_M       0.45f  /* snap down stairs up to this; more is a fall (M13b) */
#define COLL_RAY_MAX_SLOPE       1.2f   /* terrain ray march assumes no steeper ground (seed max 0.91) */
#define RAY_TEST_MAX_M           400.0f /* dev FIRE ray readout */

/* ---- Input (M3) ---------------------------------------------------------- */
#define INPUT_MAX_POINTERS       10     /* tracked touches; extra fingers are dropped */
#define INPUT_QUEUE_LEN          64     /* down/up/cancel events between frames */

/* ---- Controls layout, reference units 854x480 (PLAN.md section 8) ------- */
/* Provisional until M19. Circles: centre x, y, radius. Rects: x, y, w, h.
 * Touch targets >= 64 px (7.2 mm at 226 ppi). */
#define CTRL_HIT_SLACK           8.0f   /* extra hit radius / margin */
#define CTRL_JOY_X               150.0f /* fixed joystick centre (user, after M14b) */
#define CTRL_JOY_Y               370.0f
#define CTRL_JOY_RADIUS          70.0f
#define CTRL_JOY_GRAB_R          125.0f /* a touch this close to the centre takes the stick */
#define CTRL_JOY_DEADZONE        0.12f
#define CTRL_SPRINT_LOCK_DY      165.0f /* sprint-lock target: this far above the stick centre */
#define CTRL_SPRINT_LOCK_R       30.0f
#define CTRL_SPRINT_LOCK_HIT_R   46.0f  /* release within this of the target to lock */
#define CTRL_SPRINT_LOCK_SHOW    0.55f  /* target shown once the stick is pushed this far forward */
#define CTRL_FIRE                752.0f, 318.0f, 52.0f
#define CTRL_ADS                 640.0f, 250.0f, 36.0f
#define CTRL_RELOAD              652.0f, 410.0f, 36.0f
#define CTRL_JUMP                790.0f, 428.0f, 36.0f
#define CTRL_MED                 264.0f, 396.0f, 58.0f, 62.0f   /* user: a square holding a med, its list arrow on top (compact strip) */
#define CTRL_MED_TAB_H           18.0f  /* the arrow strip at the top of MED: opens / closes the list */
/* M3 fix: PLAN.md's slots overlapped RELOAD and PICK UP overlapped FIRE/ADS. */
#define CTRL_SLOT1               360.0f, 408.0f, 124.0f, 50.0f  /* user: compact strip - wide, short; health bar below */
#define CTRL_SLOT2               488.0f, 408.0f, 124.0f, 50.0f
#define CTRL_PICKUP              330.0f, 300.0f, 170.0f, 64.0f   /* below-left of the crosshair (M17) */
#define CTRL_BAG                 44.0f, 436.0f, 30.0f           /* user: round, bottom-left corner; its rim fills with the load */
#define CTRL_PAUSE               16.0f, 16.0f, 64.0f, 64.0f
#define CTRL_OPEN                520.0f, 308.0f, 120.0f, 64.0f   /* contextual door button (M13b) */
#define CTRL_CROUCH              812.0f, 236.0f, 36.0f           /* M19: right edge above FIRE (tap = toggle) */
#define CTRL_PLAY                307.0f, 330.0f, 240.0f, 80.0f   /* M20 start screen */
#define MENU_LOGO_PX             236.0f /* the logo badge on the start screen (user) */
#define MENU_LOGO_Y              8.0f
#define CTRL_HELI_JUMP           640.0f, 300.0f, 180.0f, 80.0f   /* M20 helicopter (PLAN section 8) */
#define CTRL_CHUTE               610.0f, 372.0f, 190.0f, 76.0f   /* M21 freefall: open the parachute early */
#define CTRL_RESUME              307.0f, 190.0f, 240.0f, 76.0f   /* M27 pause menu */
#define CTRL_HOME                207.0f, 300.0f, 200.0f, 76.0f   /* M27 pause menu + end screens */
#define CTRL_RESTART             447.0f, 300.0f, 200.0f, 76.0f
#define END_BUTTONS_AFTER_S      1.5f   /* M27: HOME / RESTART appear this long after the end */
#define CTRL_SETTINGS            24.0f, 400.0f, 200.0f, 64.0f    /* M28: start screen + pause menu */
#define CTRL_SET_BACK            16.0f, 16.0f, 150.0f, 64.0f
#define SET_COUNT                7      /* M28 settings page (+ SOUND, M30): 3 columns x 3 rows of value buttons */
#define SET_COLS                 3
#define SET_COL0_X               40.0f
#define SET_COL_DX               265.0f
#define SET_BTN_W                245.0f
#define SET_BTN_H                64.0f
#define SET_ROW0_Y               120.0f
#define SET_ROW_DY               120.0f

/* ---- Adaptive quality + settings (M28, PLAN 4.7) ---- */
#define QUALITY_WINDOW_NS        2000000000LL   /* down: mean frame interval over 2 s ... */
#define QUALITY_DOWN_FULL_NS     20000000LL     /* ... above 20 ms at full rate */
#define QUALITY_DOWN_HALF_NS     36000000LL     /* ... above 36 ms at half rate */
#define QUALITY_UP_AFTER_NS      10000000000LL  /* up: 10 s nearly clean, 10 s after the last change */
#define QUALITY_UP_CPU_PCT       60             /* ... and CPU below 60 % of the frame time */
#define QUALITY_MISS_X100        150            /* a frame interval above 1.5 x the target is a miss */
#define QUALITY_UP_MISS_PCT      2              /* up: at most 2 % missed frames over the 10 s */
#define QUALITY_FAIL_NS          10000000000LL  /* a step up undone within 10 s ... */
#define QUALITY_BLOCK_NS         60000000000LL  /* ... blocks that level for 60 s */
#define QUALITY_SKIP_FRAMES      3              /* frames ignored after a change (surface recreate) */
#define QUALITY_INTERVAL_CLAMP_NS 100000000LL
#define SET_RES_FIRST            0              /* 854x480 offered too (user after M28b); 720x405 stays the default */
#define VIEW_DIST_COUNT          3
#define VIEW_DIST_OPTIONS        { 250.0f, 200.0f, 170.0f }
#define LOOK_SENS_COUNT          6
#define LOOK_SENS_OPTIONS        { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f }
#define LOOK_SENS_DEFAULT        2              /* 100 % */
/* Dev buttons (SR_DEV_TOOLS): top-right row, react on press. */
#define CTRL_DEV_X0              496.0f /* right of the perf overlay panel */
#define CTRL_DEV_Y               4.0f
#define CTRL_DEV_W               86.0f
#define CTRL_DEV_H               64.0f
#define CTRL_DEV_GAP             3.0f
#define LOOK_DEG_PER_UNIT        0.25f  /* look sensitivity: degrees per reference unit */
#define LOOK_PITCH_LIMIT         60.0f

/* ---- M1-M3 test scene (fog sky, grass band, moving pacing bar) ---------- */
#define M3_PLAYER_SPEED          300.0f /* marker speed, reference units/s at full stick */
#define M3_FOV_DEG               90.0f  /* horizontal FOV used to place the test "trees" */
#define M3_TREE_COUNT            12
#define M1_BAR_SPEED             0.5f   /* screen widths per second */
#define M1_BAR_WIDTH_FRAC        0.04f  /* bounce margin (fraction of width) */
#define M1_BAR_WIDTH_PX          6      /* drawn width in render pixels */
#define M1_HORIZON_FRAC          0.45f  /* from the top */

#define HEAL_WRAP_HZ             1.5f   /* bandage: wraps per second (user after M31: healing animations) */
#define HEAL_DAB_HZ              2.2f   /* first aid: hand movements per second */

/* ---- Sound (M30) -------------------------------------------------------------- */
#define AUDIO_FRAMES             512    /* per OpenSL buffer (23 ms at 22050 Hz), 2 queued */
#define AUDIO_VOICES             16     /* one-shots mixed at once (the quietest is replaced) */
#define SOUND_VOL_COUNT          4
#define SOUND_VOL_OPTIONS        { 0.0f, 0.35f, 0.65f, 1.0f }   /* OFF, LOW, MEDIUM, HIGH */
#define SOUND_VOL_DEFAULT        3
#define SFX_SHOT_SELF            0.80f  /* own gun */
#define SFX_RELOAD               0.90f  /* own reload (one sound per gun; clicky - user) */
#define SFX_SHOT_BOT             0.95f  /* a bot's gun at SFX_SHOT_REF_M */
#define SFX_SHOT_REF_M           10.0f  /* full level within; 1/distance beyond */
#define SFX_SHOT_NEAR_M          150.0f /* beyond: the distant report */
#define SFX_SHOT_FAR_MAX_M       650.0f
#define SFX_WHIZ_M               3.0f   /* a bot's bullet passing this close cracks by */
#define SFX_IMPACT_MAX_M         45.0f
#define SFX_STEP_SELF            0.28f
#define SFX_STEP_BOT             0.70f
#define SFX_STEP_REF_M           2.5f
#define SFX_STEP_MAX_M           35.0f
#define SFX_STRIDE_WALK_M        0.75f
#define SFX_STRIDE_RUN_M         1.05f
#define SFX_HELI_CABIN           0.55f  /* in the helicopter */
#define SFX_HELI_OUT             0.90f  /* outside, at SFX_HELI_REF_M */
#define SFX_HELI_REF_M           25.0f
#define SFX_WIND_FALL            0.75f  /* freefall wind at full speed */
#define SFX_WIND_CHUTE           0.30f
#define SFX_AMBIENT              0.08f  /* soft outdoor wind on the ground and the start screen */
#define SFX_UI                   0.45f

/* ---- Map and minimap (user after M31) ----------------------------------------- */
#define MINIMAP_X                732.0f /* top right, under ALIVE / KILLS, clear of CROUCH */
#define MINIMAP_Y                66.0f
#define MINIMAP_S                112.0f
#define MINIMAP_RANGE_M          125.0f /* half the width shown */
#define MAPFULL_LEFT             ((DISPLAY_REF_W - DISPLAY_REF_H) * 0.5f) /* square fitted to screen height */
#define MAPFULL_SCALE            ((float)DISPLAY_REF_H / 1000.0f) /* reference units per metre at fit */
#define CTRL_MAP_CLOSE           (DISPLAY_REF_W - 72.0f), 18.0f, 64.0f, 64.0f
#define MAPFULL_MAX_ZOOM         4.0f
#define MAP_PINCH_MIN_SPAN       12.0f  /* reference units; avoids jumps when fingers nearly meet */
#define MAP_DRAG_SLOP            8.0f   /* movement before a map touch stops being a tap */
#define MAPFULL_NOTE_CAP         11.0f  /* marker hint / distance text */
#define MAPUI_ROAD_TOL_M         1.5f   /* road polylines simplified to runs within this */
#define MAP_MARKER_HIT           14.0f  /* a tap this close to the marker clears it (reference units) */

/* ---- Med picker (user after M31): MED opens a column of the meds you carry ---- */
/* Slots stack upwards from just above MED, one per med in the bag (bandage at the
 * bottom, then first-aid kit, then health shot), with a collapse arrow on top.
 * While a med is in use: a progress ring with the seconds left, its name and
 * MED turned into CANCEL under it. Reference units (854x480). */
#define MEDCOL_X                 264.0f /* column left edge: over MED */
#define MEDCOL_BOTTOM            392.0f /* bottom of the lowest slot (MED's arrow strip starts at 396) */
#define MEDCOL_SLOT              58.0f  /* square slots: each one touch target (as wide as MED) */
#define MEDCOL_GAP               6.0f
#define MEDCOL_HEAD_H            26.0f  /* the collapse arrow above the slots (tap = close) */
#define MEDCOL_RGBA              0x101412C0u   /* slot fill */
#define MEDCOL_EDGE_RGBA         0xF4F4F0B0u   /* usable slot outline */
#define MEDCOL_OFF_RGBA          0xF4F4F040u   /* greyed: cannot be used now (e.g. bandage at 75 HP) */
#define MEDRING_X                427.0f /* progress ring centre: just under the crosshair */
#define MEDRING_Y                276.0f
#define MEDRING_R                28.0f
#define MEDRING_W                5.0f   /* ring thickness */
#define MEDRING_SEGS             48     /* quads in the full ring */
#define MEDRING_RGBA             0x6CD06CFFu   /* progress */
#define MEDRING_TRACK_RGBA       0x10141290u   /* the part still to go */
#define MEDRING_TEXT_Y           312.0f /* "APPLYING BANDAGE" (cap top) */
#define CTRL_MED_CANCEL          362.0f, 330.0f, 130.0f, 56.0f   /* MED while a med is in use (PICK UP is hidden then) */
#define MED_CANCEL_RGBA          0xE8782CD0u   /* the orange CANCEL */

#endif /* SR_CONFIG_H */
