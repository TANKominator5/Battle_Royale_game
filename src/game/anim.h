/*
 * Survive Royale - soldier animation (M15, PLAN.md 4.6).
 *
 * Rigid parts on the actors.bin skeleton. Keyframed half-cycles for walk and
 * run (the second half mirrors left/right), blended by ground speed; the gait
 * phase advances with the distance travelled, so the stride matches the speed
 * (no foot sliding). Idle breathing, jump/fall, landing, crouch and aim are
 * poses layered on top. Pure maths: no allocation, no GL.
 */
#ifndef SR_ANIM_H
#define SR_ANIM_H

#include <stdint.h>

#include "actorsfile.h"

typedef struct AnimState {
    float   phase;          /* gait cycle 0..1 (0 = left foot forward) */
    float   run;            /* 0 walk .. 1 run */
    float   speed;          /* smoothed ground speed, m/s */
    float   t;              /* time, s (breathing) */
    float   air;            /* 0..1 in-air weight */
    float   land;           /* landing recovery: 1 at touchdown .. 0 done */
    float   land_k;         /* how deep the knees give (from the impact speed) */
    float   jump_u;         /* place in the jump: 0 push-off, 0.5 top, 1 touchdown (linear in time) */
    float   jump_m;         /* 0 standing jump .. 1 running jump */
    float   fall_v;         /* last vertical speed in the air, m/s */
    uint8_t jumped;         /* left the ground by jumping, not by walking off an edge */
    uint8_t lead_r;         /* running jump: the right knee leads */
    float   crouch;         /* 0..1 */
    float   aim;            /* 0..1 */
    float   body_yaw;       /* facing, degrees (0 = -Z) */
    float   leg_yaw;        /* legs relative to the body, degrees (strafing) */
    float   hip_y, hip_v;   /* pelvis, chest and head turned towards the run (degrees off the facing), and rates */
    float   tor_y, tor_v;
    float   hea_y, hea_v;
    float   face_t;         /* seconds the chest still keeps the facing after a shot or a hit */
    float   dir;            /* +1 forwards .. -1 backwards gait */
    uint8_t on_ground;
    float   ff, ch;         /* freefall / parachute pose weights */
    float   hl;             /* healing pose weight */
    uint8_t heal_kind;      /* ANIM_HEAL_* shown (kept while blending out) */
    float   heal_t;         /* seconds into this healing action */
    /* Descent motion (reference video): smoothed stick, turn rate, body tilt and swings. */
    float   sf, ss;         /* stick forward (+) / back (-), right (+) / left (-), smoothed */
    float   turn;           /* body yaw rate, deg/s (smoothed) */
    float   tilt, tilt_v;   /* body tilt, deg (+ = head forward / belly down) and its rate */
    float   bank, bank_v;   /* roll into a drift or turn, deg, and rate */
    float   sw, sw_v;       /* hanging swing under the canopy, deg (+ = feet back), and rate */
    float   open;           /* canopy deployment 0..1 (Descent.open) */
    float   calm;           /* 1 high up .. 0 at touchdown: swings fade out */
    float   ff_t, ch_t;     /* seconds in freefall / under the canopy */
    float   vu, vw;         /* window vault: progress 0..1 (kept while blending out) and pose weight */
    float   vh[2];          /* window vault: hand hold on the sill (forward, up from the feet), m */
    /* user after milestone 3: weapon switch, reload, melee (progress 0..1, 0 = not doing it) */
    float   swap, reload, melee;
    uint8_t reload_kind;    /* ANIM_RELOAD_* */
    uint8_t melee_kind;     /* ANIM_MELEE_* */
    /* freefall */
    float   arf, arf_v, ars, ars_v;   /* arms: stick forward / sideways as they follow it (quick) */
    float   lgf, lgf_v, lgs, lgs_v;   /* legs: the same, trailing behind the body */
    float   arw, arw_v, lgw, lgw_v;   /* arms / legs opened by steering, 0..1: stay open from side to side */
    float   wind;                     /* air speed 0..1 of a full dive: flutter */
    /* parachute (sw above = the body's own pitch under the rig) */
    float   pit, pit_v;     /* rig (canopy + lines) pitch, deg (+ = canopy ahead, nose down), and rate */
    float   rol, rol_v;     /* rig roll, deg (+ = right) */
    float   bb, bb_v;       /* the body's roll, following rol late */
    float   lg, lg_v;       /* the legs, following sw later still */
    float   lb, lb_v;       /* ... and bb */
    float   flare, reach;   /* 0..1 by time to touchdown: toggles down and legs up, then legs down to the ground */
} AnimState;

typedef struct AnimInput {
    float   vx, vz;         /* ground velocity, m/s */
    float   vy;             /* vertical velocity in the air, m/s (+ = up) */
    float   view_yaw;       /* camera yaw, degrees */
    uint8_t on_ground;
    uint8_t crouch;
    uint8_t aim;            /* ADS / firing: rifle up */
    uint8_t face_view;      /* body always faces view_yaw (player, PUBG-style); else the travel direction */
    uint8_t freefall;       /* M21: spread belly-down */
    uint8_t chute;          /* M21: hanging under the canopy */
    uint8_t heal;           /* healing (user after M31): ANIM_HEAL_* */
    float   steer_f, steer_s;   /* descent stick: forward (+) / back (-), right (+) / left (-), -1..1 */
    float   chute_open;     /* canopy deployment 0..1 */
    float   drop_h;         /* height above the ground in the descent, m */
    float   view_pitch;     /* camera pitch in the descent, degrees (+ = up): the diving body tips with it */
    float   dive;           /* Descent.dive, 0..1 */
    float   vault;          /* window vault progress 0..1 (0 = not vaulting); view_yaw = the climb direction */
    float   vault_hand[2];  /* the sill edge to plant the hands on: forward, up from the feet, m */
    float   swap;           /* weapon switch progress 0..1: the old one goes down, the new one comes up (0 = none) */
    float   reload;         /* reload progress 0..1 (0 = not reloading) */
    uint8_t reload_kind;    /* ANIM_RELOAD_MAG / ANIM_RELOAD_SHELLS */
    float   melee;          /* punch / knife swing progress 0..1 (0 = none) */
    uint8_t melee_kind;     /* ANIM_MELEE_FIST / ANIM_MELEE_KNIFE */
} AnimInput;

enum { ANIM_RELOAD_MAG = 0, ANIM_RELOAD_SHELLS = 1 };
enum { ANIM_MELEE_FIST = 0, ANIM_MELEE_KNIFE = 1 };

enum { ANIM_HEAL_NONE = 0, ANIM_HEAL_BANDAGE, ANIM_HEAL_FIRSTAID, ANIM_HEAL_SHOT, ANIM_HEAL_DRINK };

/* Per part: yaw, pitch, roll (degrees, about the part's pivot) + root offsets. */
typedef struct AnimPose {
    float    rot[ACT_PART_COUNT][3];
    float    root_y;        /* metres (bob, crouch, landing) */
    float    shadow_y;      /* metres: the shadow disc stays on the ground */
    uint32_t hidden;        /* bit per part */
    uint8_t  has_root;      /* descent: root[] tilts / swings the whole body */
    float    root[12];      /* 3x4 row-major, model units, applied above the pelvis */
} AnimPose;

typedef struct AnimSkeleton {
    float   pivot[ACT_PART_COUNT][3];   /* model units */
    uint8_t parent[ACT_PART_COUNT];
    int     ready;
} AnimSkeleton;

void anim_init(AnimState *s, float yaw_deg);
void anim_step(AnimState *s, const AnimInput *in, float dt);

/* aim_pitch: camera pitch in degrees (arms and head follow it while aiming).
 * ground_dy: ground height minus feet height, metres (<= 0 in the air).
 * armed: rifle in hand (low ready / aim); unarmed: rifle hidden, arms swing freely. */
void anim_pose(const AnimState *s, float aim_pitch, float ground_dy, int armed, AnimPose *out);

/* One part's 3x4 matrix: rotation (yaw, pitch, roll degrees) about pivot (model units). */
void anim_part_m34(const float rot[3], const float pivot[3], float out[12]);

/* 3x4 row-major matrix per part (12 floats), model units, for the P1 shader. */
void anim_bones(const AnimPose *p, const AnimSkeleton *sk, float out[ACT_PART_COUNT * 12]);

/* Parachute bones (actors.bin ACTSEC_CHUTE): part 0 = canopy + upper line ends
 * (flies up the lines, inflates, pitches and banks), part 1 = lower line ends and
 * risers (they follow the body). Identity scale and no swing once fully open and
 * calm, which is where the landing collapse takes over. */
void anim_chute_bones(const AnimState *s, float out[ACT_PART_COUNT * 12]);

#endif /* SR_ANIM_H */
