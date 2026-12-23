/* Survive Royale - soldier animation (see anim.h). */
#include "game/anim.h"

#include <math.h>
#include <string.h>

#include "config.h"

#define DEG 0.017453293f

/* One key of a half gait cycle. A = left leg/arm, B = right. Angles in degrees:
 * thigh/upper arm + = forward, shin - = knee bent, forearm + = elbow bent,
 * chest pitch - = leaning forward. bob in metres. */
typedef struct GaitKey {
    float thA, shA, thB, shB, uaA, faA, uaB, faB, pelv_yaw, chest_yaw, chest_pitch, bob;
} GaitKey;

/* contact (left foot forward), loading, passing, flight/up. */
static const GaitKey k_walk[4] = {
    {  22,  -4, -14, -12, -16, 12,  14, 20,  4, -4, -2,  0.000f },
    {  14, -14, -20, -30, -10, 12,   8, 16,  3, -3, -2, -0.020f },
    {  -4,  -4,  14, -58,   0, 10,   0, 12,  0,  0, -2,  0.025f },
    { -14,  -6,  24, -30,  10, 16, -12, 12, -3,  3, -2,  0.010f },
};
static const GaitKey k_run[4] = {
    {  38, -18, -22,  -60, -38, 85,  40, 95,  6, -8, -10, -0.010f },
    {  18, -35, -30,  -95, -25, 85,  28, 90,  4, -6, -10, -0.050f },
    { -15, -15,  30, -105,   0, 85,   0, 85,  0,  0, -10,  0.020f },
    { -30, -55,  48,  -45,  30, 95, -32, 85, -5,  7, -10,  0.050f },
};

/* Parachute arms: upper arm roll, pitch, forearm roll, pitch (the right arm's; the left mirrors
 * the rolls). Fitted to the canopy mesh: up on the toggles with the elbows out, the same reaching
 * higher, one hand pulled down along its riser, both down at the hips (flare), flung out to the
 * sides, reaching back for the handle. */
enum { CH_ARM_UP = 0, CH_ARM_FWD, CH_ARM_PULL, CH_ARM_FLARE, CH_ARM_OUT, CH_ARM_GRAB };
static const float k_ch_arm[6][4] = {
    { 108, 0, 116, 15 }, { 115, 7, 106, 3 }, { 88, -4, 150, 0 }, { 38, 14, 5, 9 }, { 92, 8, 14, 6 }, { 24, -48, 0, 52 },
};
/* Parachute legs: thigh and shin pitch, left then right. */
enum { CH_LEG_HANG = 0, CH_LEG_FWD, CH_LEG_SIT, CH_LEG_LAG, CH_LEG_KICK, CH_LEG_LAND };
static const float k_ch_leg[6][2][2] = {
    { {  13, -26 }, {   4, -15 } },   /* hanging, one knee softer */
    { {  -5, -52 }, { -13, -64 } },   /* forward: trailing, soles back */
    { {  78, -30 }, {  70, -22 } },   /* flare: sitting, feet ahead */
    { { -14, -72 }, { -20, -84 } },   /* the jolt pulls the body up first, the feet are still behind */
    { {  74, -28 }, {  80, -20 } },   /* ... then swing through to the front */
    { {  24, -36 }, {  16, -28 } },   /* reaching for the ground on soft knees */
};

/* Jump keys over AnimState.jump_u. Lead = the knee that drives up, trail = the leg that pushed
 * off; arms are the empty-handed ones (the lead side's arm swings back), gun = both arms lift
 * the rifle by this much. The last running key is the run cycle's contact pose, so the lead
 * foot lands straight into the next stride. */
typedef struct JumpKey {
    float u, thL, shL, thT, shT, chest, uaL, faL, uaT, faT, roll, gun;
} JumpKey;
#define JUMP_KEYS 5
static const JumpKey k_jump_stand[JUMP_KEYS] = {
    { 0.00f,   4, -10,  -6,  -8,   2,   24, 50,  18, 50,  12,   8 },   /* push-off: legs long, arms swing up */
    { 0.20f,  26, -48,  14, -38,  -4,   30, 66,  22, 66,  18,  12 },   /* knees follow */
    { 0.50f,  46, -82,  32, -70, -12,   14, 62,   6, 62,  26,   5 },   /* top: tucked */
    { 0.80f,  26, -40,  16, -34,  -8,    4, 44,  -2, 44,  30,   8 },   /* legs reach down, arms out for balance */
    { 1.00f,  16, -28,  10, -22,  -8,    6, 36,   2, 36,  26,  10 },   /* touchdown on soft knees */
};
static const JumpKey k_jump_run[JUMP_KEYS] = {
    { 0.00f,  48, -70, -28, -10,  -8,  -35, 80,  45, 85,   8,   6 },   /* lead knee up, trail leg pushes back */
    { 0.20f,  62, -82, -30, -28,  -9,  -32, 75,  48, 80,  14,  10 },
    { 0.50f,  56, -58, -24, -52, -10,  -24, 65,  38, 70,  22,   5 },   /* top: long split */
    { 0.80f,  42, -26, -18, -58,  -9,  -24, 68,  32, 72,  20,   6 },   /* lead leg reaches */
    { 1.00f,  36, -18, -20, -58, -10,  -30, 78,  36, 84,  12,   4 },   /* contact, as in k_run[0] */
};

static void descent_root(const AnimState *s, float m[12]);

static GaitKey mirror(const GaitKey *k)
{
    GaitKey m = *k;
    m.thA = k->thB; m.shA = k->shB; m.thB = k->thA; m.shB = k->shA;
    m.uaA = k->uaB; m.faA = k->faB; m.uaB = k->uaA; m.faB = k->faA;
    m.pelv_yaw = -k->pelv_yaw; m.chest_yaw = -k->chest_yaw;
    return m;
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

static GaitKey key_lerp(const GaitKey *a, const GaitKey *b, float t)
{
    GaitKey r;
    const float *pa = &a->thA, *pb = &b->thA;
    float *pr = &r.thA;
    for (int i = 0; i < (int)(sizeof(GaitKey) / sizeof(float)); ++i) pr[i] = lerpf(pa[i], pb[i], t);
    return r;
}

/* Gait at phase 0..1: keys with a cosine ease, the second half mirrored. */
static GaitKey gait(const GaitKey keys[4], float phase)
{
    float h = phase * 2.0f;
    const int half = h >= 1.0f;
    if (half) h -= 1.0f;
    const float f = h * 4.0f;
    int k = (int)f;
    if (k > 3) k = 3;
    const float u = f - (float)k, w = 0.5f - 0.5f * cosf(u * 3.14159265f);
    GaitKey a = keys[k], b = k < 3 ? keys[k + 1] : mirror(&keys[0]);
    if (half) { a = mirror(&a); b = mirror(&b); }
    return key_lerp(&a, &b, w);
}

static float wrap180(float a)
{
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

static float approach(float v, float target, float rate, float dt)
{
    const float d = target - v, s = rate * dt;
    return d > s ? v + s : (d < -s ? v - s : target);
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float smooth01(float v) { v = clamp01(v); return v * v * (3.0f - 2.0f * v); }

/* Damped spring (semi-implicit Euler, stable at the 57 Hz step). */
static void spring(float *x, float *v, float target, float hz, float damp, float dt)
{
    const float w = 6.2831853f * hz;
    *v += (w * w * (target - *x) - 2.0f * damp * w * *v) * dt;
    *x += *v * dt;
}

/* Descent motion (reference video): freefall lean and roll follow the stick; when the canopy
 * opens the body swings from belly-down to hanging, past vertical and back; under the canopy
 * the rig leans with the stick and with turning, and body and legs swing after it. */
static void drop_step(AnimState *s, const AnimInput *in, float dyaw, float dt)
{
    if (!in->freefall && !in->chute) {
        s->sf = s->ss = s->turn = s->tilt = s->tilt_v = s->bank = s->bank_v = s->sw = s->sw_v = 0.0f;
        s->open = s->calm = s->ff_t = s->ch_t = 0.0f;
        s->arf = s->arf_v = s->ars = s->ars_v = s->lgf = s->lgf_v = s->lgs = s->lgs_v = 0.0f;
        s->arw = s->arw_v = s->lgw = s->lgw_v = s->wind = 0.0f;
        return;
    }
    s->sf = approach(s->sf, clampf(in->steer_f, -1.0f, 1.0f), 2.4f, dt);
    s->ss = approach(s->ss, clampf(in->steer_s, -1.0f, 1.0f), 2.4f, dt);
    s->turn += (dyaw / dt - s->turn) * clamp01(dt * 5.0f);
    s->open = in->chute ? clamp01(in->chute_open) : 0.0f;
    s->calm = smooth01((in->drop_h - 0.3f) / (CHUTE_CALM_M - 0.3f));
    const float fwd = s->sf > 0.0f ? s->sf : 0.0f, back = s->sf < 0.0f ? -s->sf : 0.0f;
    if (in->freefall) {
        if (s->ff_t <= 0.0f) s->bank_v = FALL_EXIT_ROLL_DPS;
        s->ff_t += dt;
        const float push = fwd > in->dive ? fwd : in->dive;    /* the body tips with the view while the stick is pushed */
        const float tilt = lerpf(FALL_TILT_DEG, clampf(FALL_TILT_FWD_DEG - in->view_pitch, FALL_TILT_MIN_DEG, FALL_TILT_MAX_DEG), push)
                         - (FALL_TILT_DEG - FALL_TILT_BRAKE_DEG) * back;
        spring(&s->tilt, &s->tilt_v, tilt, FALL_BODY_HZ, 0.85f, dt);
        spring(&s->bank, &s->bank_v, clampf(FALL_BANK_DEG * s->ss + FALL_TURN_BANK * s->turn, -FALL_BANK_MAX_DEG, FALL_BANK_MAX_DEG),
               FALL_ROLL_HZ, 0.65f, dt);
        /* The arms lead, the legs trail: each follows the stick (and the turn) at its own pace. */
        const float f = clampf(in->steer_f, -1.0f, 1.0f), sd = clampf(in->steer_s + FALL_TURN_ARMS * s->turn, -1.0f, 1.0f);
        spring(&s->arf, &s->arf_v, f, FALL_ARM_HZ, 0.8f, dt);
        spring(&s->ars, &s->ars_v, sd, FALL_ARM_HZ, 0.8f, dt);
        spring(&s->lgf, &s->lgf_v, f, FALL_LEG_HZ, 0.6f, dt);
        spring(&s->lgs, &s->lgs_v, sd, FALL_LEG_HZ, 0.5f, dt);
        const float wide = clamp01(1.4f * fabsf(sd));
        spring(&s->arw, &s->arw_v, wide, FALL_ARM_HZ, 0.9f, dt);
        spring(&s->lgw, &s->lgw_v, wide, FALL_LEG_HZ, 0.8f, dt);
        s->wind += (clamp01(-in->vy / FALL_DIVE_SINK_MPS) - s->wind) * clamp01(dt * 3.0f);
    } else {
        if (s->ch_t <= 0.0f) {
            s->pit = s->pit_v = s->rol = s->rol_v = s->lg = s->lg_v = s->lb_v = 0.0f;
            s->bb = s->lb = s->bank;                         /* a freefall roll is pulled level under the canopy */
            s->bb_v = CHUTE_PULL_ROLL * (1.0f - clamp01(fabsf(s->bank) / 25.0f));
        }
        s->ch_t += dt;
        const float eta = in->drop_h / clampf(-in->vy, 3.0f, CHUTE_DIVE_SINK_MPS);      /* seconds to touchdown */
        s->flare = smooth01((CHUTE_FLARE_S - eta) / (0.45f * CHUTE_FLARE_S));
        s->reach = smooth01((CHUTE_REACH_S - eta) / (CHUTE_REACH_S - 0.04f));
        /* The canopy leads, the body follows it as a damped pendulum, the legs follow the body.
         * The jolt only bites once the lines are taut. */
        const float taut = smooth01((s->open - CHUTE_BUNDLE) / 0.20f), keep = taut * (1.0f - s->flare);
        spring(&s->tilt, &s->tilt_v, 0.0f, CHUTE_JOLT_HZ * (0.15f + 0.85f * taut), CHUTE_JOLT_DAMP, dt);
        s->tilt_v = clampf(s->tilt_v, -CHUTE_JOLT_DPS, CHUTE_JOLT_DPS);
        spring(&s->bank, &s->bank_v, 0.0f, 0.8f, 1.0f, dt);    /* the freefall roll lets go */
        spring(&s->pit, &s->pit_v, ((CHUTE_PITCH_DEG + CHUTE_LOOK_DEG * in->dive) * fwd - CHUTE_BACK_DEG * back) * keep - 9.0f * s->flare, CHUTE_PITCH_HZ, CHUTE_PITCH_DAMP, dt);
        const float bank = clampf(CHUTE_BANK_DEG * s->ss + CHUTE_TURN_BANK * s->turn, -24.0f, 24.0f) * keep;
        spring(&s->rol, &s->rol_v, bank, CHUTE_BANK_HZ, CHUTE_BANK_DAMP, dt);
        const float hz = CHUTE_SWING_HZ * (1.0f + 0.8f * s->flare), damp = CHUTE_SWING_DAMP + 0.4f * s->flare;   /* settles for the landing */
        spring(&s->sw, &s->sw_v, CHUTE_SWING * s->pit, hz, damp, dt);
        spring(&s->bb, &s->bb_v, s->rol, hz, damp, dt);
        spring(&s->lg, &s->lg_v, s->sw, CHUTE_LEG_HZ, CHUTE_LEG_DAMP, dt);
        spring(&s->lb, &s->lb_v, s->bb, CHUTE_LEG_HZ, CHUTE_LEG_DAMP, dt);
    }
}

void anim_init(AnimState *s, float yaw_deg)
{
    memset(s, 0, sizeof *s);
    s->body_yaw = yaw_deg;
    s->dir = 1.0f;
    s->on_ground = 1;
}

/* Jump and fall: the pose is keyed on the vertical speed, so it fits the arc whatever its
 * length; walking off an edge starts past the top (legs already reaching down). */
static void jump_step(AnimState *s, const AnimInput *in, float dt)
{
    const float m = s->dir > 0.0f ? clamp01((s->speed - 1.5f) / 2.5f) : 0.0f;
    if (!in->on_ground) {
        if (s->on_ground) {
            s->jumped = in->vy > 1.0f;
            s->jump_m = m;
            s->lead_r = s->phase > 0.15f && s->phase < 0.65f;   /* the knee already coming forward */
            s->land = 0.0f;
        }
        s->jump_m = approach(s->jump_m, m, 3.0f, dt);
        s->fall_v = in->vy;
        const float u = clamp01(0.5f - 0.5f * in->vy / PLAYER_JUMP_V);
        s->jump_u = s->jumped ? u : lerpf(0.7f, 1.0f, clamp01(2.0f * u - 1.0f));
    } else if (!s->on_ground && s->fall_v < -ANIM_LAND_MIN_MPS) {
        s->land = 1.0f;
        s->land_k = clampf(ANIM_LAND_FLEX * -s->fall_v / PLAYER_JUMP_V, 0.0f, 1.1f) * (1.0f - 0.5f * s->jump_m);
        if (s->jump_m > 0.3f) s->phase = s->lead_r ? 0.5f : 0.0f;   /* the run goes on from the lead foot */
    }
    s->on_ground = in->on_ground;
    s->air = approach(s->air, in->on_ground ? 0.0f : 1.0f, in->on_ground || s->jumped ? 10.0f : 5.0f, dt);
    s->land = approach(s->land, 0.0f, 1.0f / ANIM_LAND_S, dt);
}

/* Running at an angle (reference video): the legs turn first, then the hips, the chest and the head
 * follow, so the body runs where it goes instead of strafing square to the camera. */
static void run_turn_step(AnimState *s, float face, int quick, float dt)
{
    const float y = s->leg_yaw, hz = quick ? ANIM_FACE_HZ : ANIM_RUN_TURN_HZ;
    spring(&s->hip_y, &s->hip_v, y * lerpf(ANIM_RUN_HIP, ANIM_HIP_TWIST, face), 1.25f * hz, 0.95f, dt);
    spring(&s->tor_y, &s->tor_v, y * lerpf(ANIM_RUN_CHEST, ANIM_TORSO_FOLLOW * (1.0f - s->aim), face), hz, 0.95f, dt);
    spring(&s->hea_y, &s->hea_v, y * lerpf(ANIM_RUN_HEAD, 0.0f, face), hz, 1.0f, dt);
}

void anim_step(AnimState *s, const AnimInput *in, float dt)
{
    s->t += dt;
    if (s->t > 1000.0f) s->t -= 1000.0f;
    /* The descent's glide (up to its touchdown step: ch_t is still set) is no run: no gait, no running landing. */
    const float sp = in->freefall || in->chute || s->ch_t > 0.0f ? 0.0f : sqrtf(in->vx * in->vx + in->vz * in->vz);
    s->speed += (sp - s->speed) * clamp01(dt * 12.0f);
    s->run = approach(s->run, clamp01((s->speed - ANIM_WALK_MAX_MPS) / (ANIM_RUN_MIN_MPS - ANIM_WALK_MAX_MPS)), 4.0f, dt);

    /* Facing: the camera (player, or anyone aiming), else the direction of travel. */
    const float yaw0 = s->body_yaw;
    const float move_yaw = atan2f(in->vx, -in->vz) / DEG;
    float target = s->body_yaw;
    if (in->aim || in->face_view) target = in->view_yaw;
    else if (sp > 0.3f) target = move_yaw;
    const float turn = wrap180(target - s->body_yaw);
    const float step = ANIM_TURN_DEG_S * dt;
    s->body_yaw = wrap180(s->body_yaw + (turn > step ? step : (turn < -step ? -step : turn)));

    /* Legs follow the travel direction relative to the body (strafe, backpedal). */
    float rel = sp > 0.3f ? wrap180(move_yaw - s->body_yaw) : 0.0f;
    float dir = 1.0f;
    if (rel > 100.0f || rel < -100.0f) { dir = -1.0f; rel = wrap180(rel - 180.0f); }
    s->face_t = in->aim || in->melee > 0.0f ? ANIM_FACE_HOLD_S : approach(s->face_t, 0.0f, 1.0f, dt);
    const int fight = s->face_t > 0.0f;
    const float face = fight || dir < 0.0f ? 1.0f : 0.0f;         /* the chest keeps the facing */
    rel = clampf(rel, face > 0.0f ? -70.0f : -90.0f, face > 0.0f ? 70.0f : 90.0f);
    s->leg_yaw = approach(s->leg_yaw, rel, ANIM_LEG_TURN_DEG_S, dt);
    s->dir = approach(s->dir, dir, 10.0f, dt);                    /* the stride slows and turns round, no snap */
    run_turn_step(s, face, fight, dt);

    /* Gait phase from distance travelled: the stride matches the speed. */
    float cycle = lerpf(ANIM_WALK_CYCLE_M, ANIM_RUN_CYCLE_M, s->run);
    cycle = lerpf(cycle, ANIM_CROUCH_CYCLE_M, s->crouch);
    if (in->on_ground) {
        s->phase += s->dir * sp * dt / cycle;
        s->phase -= floorf(s->phase);
    }

    jump_step(s, in, dt);
    s->crouch = approach(s->crouch, in->crouch ? 1.0f : 0.0f, 6.0f, dt);
    s->aim = approach(s->aim, in->aim ? 1.0f : 0.0f, 8.0f, dt);
    s->ff = approach(s->ff, in->freefall ? 1.0f : 0.0f, 3.0f, dt);
    s->ch = approach(s->ch, in->chute ? 1.0f : 0.0f, 3.0f, dt);
    /* Healing (user after M31): the pose of the item in use; the weapon goes away meanwhile. */
    if (in->heal && in->heal != s->heal_kind) { s->heal_kind = in->heal; s->heal_t = 0.0f; }
    if (in->heal) s->heal_t += dt;
    s->hl = approach(s->hl, in->heal ? 1.0f : 0.0f, 6.0f, dt);
    if (s->hl <= 0.0f) s->heal_kind = ANIM_HEAL_NONE;
    /* Window vault (after M31): the pose follows the climb; landing on the far side flexes the knees. */
    if (in->vault <= 0.0f && s->vw > 0.99f && s->vu > 0.99f && in->on_ground) { s->land = 0.75f; s->land_k = 0.4f; }
    if (in->vault > 0.0f) { s->vu = in->vault; s->vh[0] = in->vault_hand[0]; s->vh[1] = in->vault_hand[1]; }
    s->vw = approach(s->vw, in->vault > 0.0f ? 1.0f : 0.0f, in->vault > 0.0f ? 16.0f : 6.0f, dt);
    s->swap = in->swap;                          /* user after milestone 3: keyed directly on the action's progress */
    s->reload = in->reload;
    s->reload_kind = in->reload_kind;
    s->melee = in->melee;
    s->melee_kind = in->melee_kind;
    drop_step(s, in, wrap180(s->body_yaw - yaw0), dt);
}

/* Healing poses (user after M31), blended in by s->hl over whatever the arms were doing.
 *  bandage:   left forearm across the chest, the right hand circles round it (wrapping);
 *  first aid: both hands busy at the chest, alternating dabs, leaning in, knees bent when still;
 *  shot:      the syringe comes up, stabs into the left thigh and is pressed home. */
static void heal_pose(const AnimState *s, float (*r)[3], AnimPose *o)
{
    const float a = s->hl, t = s->heal_t, still = 1.0f - clamp01(s->speed / 1.5f);
    float set[ACT_PART_COUNT][3];
    int use[ACT_PART_COUNT];
    memset(use, 0, sizeof use);
#define SET(p, y, x, z) do { set[p][0] = (y); set[p][1] = (x); set[p][2] = (z); use[p] = 1; } while (0)
    if (s->heal_kind == ANIM_HEAL_BANDAGE) {
        const float w = t * 6.2831853f * HEAL_WRAP_HZ, cw = cosf(w), sw = sinf(w);
        SET(ACT_UARM_L, 10.0f, 22.0f, 6.0f);                  /* elbow by the side, forearm up across the chest */
        SET(ACT_FARM_L, -58.0f, 100.0f, 0.0f);
        SET(ACT_UARM_R, -8.0f, 28.0f + 10.0f * sw, -6.0f + 6.0f * cw);
        SET(ACT_FARM_R, 52.0f + 10.0f * sw, 104.0f + 14.0f * cw, 0.0f);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], -9.0f, a);
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], -24.0f, a);
    } else if (s->heal_kind == ANIM_HEAL_FIRSTAID) {
        const float d = sinf(t * 6.2831853f * HEAL_DAB_HZ);
        SET(ACT_UARM_L, 6.0f, 26.0f + 6.0f * d, 6.0f);        /* hands together at the chest */
        SET(ACT_FARM_L, -40.0f, 96.0f - 6.0f * d, 0.0f);
        SET(ACT_UARM_R, -6.0f, 26.0f - 6.0f * d, -6.0f);
        SET(ACT_FARM_R, 40.0f, 96.0f + 6.0f * d, 0.0f);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], -16.0f, a);
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], -30.0f, a);
        const float k = a * still * (1.0f - s->crouch);       /* knees bend over the kit when standing still */
        r[ACT_THIGH_L][1] += 30.0f * k; r[ACT_THIGH_R][1] += 24.0f * k;
        r[ACT_SHIN_L][1] -= 52.0f * k; r[ACT_SHIN_R][1] -= 44.0f * k;
        o->root_y -= 0.14f * k;
    } else if (s->heal_kind == ANIM_HEAL_SHOT) {
        /* 0..0.35 s: raise the syringe; 0.35..0.55 s: stab into the left thigh; then press and hold. */
        const float up = clamp01(t / 0.35f), stab = clamp01((t - 0.35f) / 0.2f);
        const float press = t > 0.55f ? 3.0f * sinf((t - 0.55f) * 6.2831853f * 0.8f) : 0.0f;
        SET(ACT_UARM_R, lerpf(-10.0f, 10.0f, stab), lerpf(lerpf(5.0f, 40.0f, up), 8.0f, stab), lerpf(-4.0f, 4.0f, stab));
        SET(ACT_FARM_R, lerpf(30.0f, 70.0f, stab), lerpf(lerpf(20.0f, 110.0f, up), 46.0f + press, stab), 0.0f);
        SET(ACT_UARM_L, 0.0f, 10.0f, -4.0f);                   /* the free hand by the hip */
        SET(ACT_FARM_L, -30.0f, 40.0f, 0.0f);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], -10.0f * stab - 4.0f, a);
        r[ACT_CHEST][0] += 10.0f * stab * a;                   /* turns a little to the thigh */
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], -32.0f * stab - 6.0f, a);
    } else if (s->heal_kind == ANIM_HEAL_DRINK) {
        /* user: the electrolyte drink. 0..0.4 s: the can comes up to the mouth; then sips with the head tipped back. */
        const float up = clamp01(t / 0.4f), sip = t > 0.4f ? 4.0f * sinf((t - 0.4f) * 6.2831853f * 0.9f) : 0.0f;
        SET(ACT_UARM_R, lerpf(-6.0f, -22.0f, up), lerpf(5.0f, 62.0f, up), lerpf(-4.0f, 6.0f, up));
        SET(ACT_FARM_R, lerpf(20.0f, 60.0f, up), lerpf(20.0f, 128.0f + sip, up), 0.0f);
        SET(ACT_UARM_L, 0.0f, 8.0f, -4.0f);                    /* the free hand by the hip */
        SET(ACT_FARM_L, -20.0f, 30.0f, 0.0f);
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], 16.0f * up + 0.5f * sip, a);   /* tipped back */
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], 4.0f * up, a);
    }
#undef SET
    for (int p = 0; p < ACT_PART_COUNT; ++p)
        if (use[p]) for (int k = 0; k < 3; ++k) r[p][k] = lerpf(r[p][k], set[p][k], a);
    if (a > 0.5f) o->hidden |= 1u << ACT_RIFLE;              /* the gun is put away while healing */
}

/* Window vault (reworked after M31), keyed on the climb progress. game.c moves the body
 * (feet off the ground at VAULT_PLANT_U, over the sill at VAULT_UP_U, drop from VAULT_DROP_U);
 * the pose follows: hands planted on the sill (two-bone reach to the point game.c gives),
 * a squat and a hop with the knees tucked to the chest, bent forward under the lintel while
 * the legs swing through, then the legs reach down for the landing. The hips sit so the
 * lower foot is on the moving feet point. Angles in degrees: lean = the whole body forward
 * about the hips, th = thigh from vertical in the world (+ = knee forward), sh = knee bend,
 * ua/fa = free arm (upper arm from hanging in the world, elbow bend), plant = hands on the
 * sill; uaG/faG/yawG = the right arm carrying the gun across the body, muzzle off the wall. */
typedef struct VaultKey {
    float u, lean, chest, thL, shL, thR, shR, hip, ua, fa, plant, uaG, faG, yawG;
} VaultKey;
/* hip: highest the hips go above the feet point (the legs may hang below it beyond the wall). */
static const VaultKey k_vault[] = {
    /*  u              lean chest  thL   shL   thR   shR   hip     ua   fa  plant  uaG  faG yawG */
    { 0.00f,             4,   0,    0,    0,    0,    0,  2.0f,    0,  10,  0.0f,   5,  60,  35 },
    { VAULT_PLANT_U,    28,   6,   35,  -68,   24,  -52,  2.0f,   40,  30,  1.0f,  35,  80,  70 },  /* hands on the sill, squat */
    { VAULT_UP_U,       68,  12,  110, -150,  100, -140,  2.0f,   20,  20,  1.0f,  10,  85,  80 },  /* knees tucked up */
    { 0.43f,            62,  10,   80,  -30,   70,  -25,  2.0f,   30,  40,  0.0f,  10,  85,  80 },  /* legs shoot through */
    { VAULT_DROP_U,     40,   6,   64,  -66,   54,  -56,  0.45f,  25,  35,  0.0f,   5,  80,  70 },  /* off the sill */
    { 0.70f,            24,   4,   50,  -64,   40,  -52,  0.6f,   20,  35,  0.0f,   5,  75,  60 },  /* dropping */
    { 0.87f,            12,   2,   24,  -30,   16,  -24,  0.95f,  12,  30,  0.0f,   5,  70,  50 },  /* legs reach for the floor */
    { 1.00f,            16,   4,   48,  -86,   42,  -80,  2.0f,   14,  35,  0.0f,   5,  60,  35 },  /* landing crouch */
};

/* Two-bone reach in the body's side plane: upper arm angle in the world (from hanging,
 * + forward) and elbow bend that put the hand on (tf, ty) from the shoulder (sf, sy). */
static void reach2(float sf, float sy, float tf, float ty, float *ua, float *fa)
{
    const float a = ANIM_SK_UARM_M, b = ANIM_SK_FARM_M, df = tf - sf, dy = ty - sy;
    float d = sqrtf(df * df + dy * dy);
    d = clampf(d, 0.05f, a + b - 0.005f);
    const float cb = clampf((d * d - a * a - b * b) / (2.0f * a * b), -1.0f, 1.0f), bend = acosf(cb);
    const float phi = atan2f(b * sinf(bend), a + b * cb);
    *ua = (atan2f(df, -dy) - phi) / DEG;
    *fa = bend / DEG;
}

static void vault_pose(const AnimState *s, int armed, float (*r)[3], AnimPose *o)
{
    const int nk = (int)(sizeof k_vault / sizeof k_vault[0]);
    int k = 0;
    while (k < nk - 2 && s->vu > k_vault[k + 1].u) ++k;
    const VaultKey *ka = &k_vault[k], *kb = &k_vault[k + 1];
    const float t = clamp01((s->vu - ka->u) / (kb->u - ka->u)), e = 0.5f - 0.5f * cosf(t * 3.14159265f);
    VaultKey v;
    const float *pa = &ka->u, *pb = &kb->u;
    float *pv = &v.u;
    for (int i = 0; i < (int)(sizeof(VaultKey) / sizeof(float)); ++i) pv[i] = lerpf(pa[i], pb[i], e);
    const float w = s->vw, body = v.lean + v.chest;       /* the arms hang from the leaning chest */
    /* Hips: the lower foot on the feet point. */
    const float extL = ANIM_SK_THIGH_M * cosf(v.thL * DEG) + ANIM_SK_SHIN_M * cosf((v.thL + v.shL) * DEG);
    const float extR = ANIM_SK_THIGH_M * cosf(v.thR * DEG) + ANIM_SK_SHIN_M * cosf((v.thR + v.shR) * DEG);
    float ext = extL > extR ? extL : extR;
    if (ext > v.hip) ext = v.hip;
    const float up = ext - ANIM_SK_HIP_Y;
    /* Shoulder in the side plane (forward, up from the feet point) for the hand reach. */
    const float pvy = ANIM_SK_PELVIS_Y + up, l = v.lean * DEG, bd = body * DEG;
    const float cf = (ANIM_SK_CHEST_Y - ANIM_SK_PELVIS_Y) * sinf(l), cy = pvy + (ANIM_SK_CHEST_Y - ANIM_SK_PELVIS_Y) * cosf(l);
    const float sf = cf + (ANIM_SK_SHOULDER_Y - ANIM_SK_CHEST_Y) * sinf(bd), sy = cy + (ANIM_SK_SHOULDER_Y - ANIM_SK_CHEST_Y) * cosf(bd);
    float ua = v.ua, fa = v.fa;
    if (v.plant > 0.0f) {
        float pu, pf;
        reach2(sf, sy, s->vh[0], s->vh[1], &pu, &pf);
        ua = lerpf(ua, pu, v.plant);
        fa = lerpf(fa, pf, v.plant);
    }
    r[ACT_PELVIS][0] = lerpf(r[ACT_PELVIS][0], 0.0f, w);
    r[ACT_PELVIS][1] = lerpf(r[ACT_PELVIS][1], -v.lean, w);
    r[ACT_CHEST][0] = lerpf(r[ACT_CHEST][0], 0.0f, w);
    r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], -v.chest, w);
    r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], 0.65f * body, w);             /* eyes on the way ahead */
    r[ACT_THIGH_L][1] = lerpf(r[ACT_THIGH_L][1], v.thL + v.lean, w);   r[ACT_THIGH_L][2] = lerpf(r[ACT_THIGH_L][2], 0.0f, w);
    r[ACT_THIGH_R][1] = lerpf(r[ACT_THIGH_R][1], v.thR + v.lean, w);   r[ACT_THIGH_R][2] = lerpf(r[ACT_THIGH_R][2], 0.0f, w);
    r[ACT_SHIN_L][1] = lerpf(r[ACT_SHIN_L][1], v.shL, w);
    r[ACT_SHIN_R][1] = lerpf(r[ACT_SHIN_R][1], v.shR, w);
    r[ACT_UARM_L][0] = lerpf(r[ACT_UARM_L][0], 0.0f, w);
    r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], ua + body, w);
    r[ACT_UARM_L][2] = lerpf(r[ACT_UARM_L][2], -10.0f, w);
    r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], 0.0f, w);
    r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], fa, w);
    r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], 0.0f, w);
    r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], (armed ? v.uaG : ua) + body, w);
    r[ACT_UARM_R][2] = lerpf(r[ACT_UARM_R][2], 10.0f, w);
    r[ACT_FARM_R][0] = lerpf(r[ACT_FARM_R][0], armed ? v.yawG : 0.0f, w);
    r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], armed ? v.faG : fa, w);
    o->root_y = lerpf(o->root_y, up, w);
}

/* User after milestone 3. Reload: the gun tips onto its side; magazine guns - the left hand drops to the
 * magazine, pulls it down to the vest, brings a new one up and slaps it home, then goes back to the fore-end;
 * shotguns - the left hand goes from the vest to the loading port shell after shell. */
static void reload_pose(const AnimState *s, float (*r)[3])
{
    const float u = s->reload;
    const float in = smooth01(u / 0.12f), out = smooth01((1.0f - u) / 0.12f), k = in < out ? in : out;   /* in and out */
    r[ACT_FARM_R][2] = lerpf(r[ACT_FARM_R][2], -28.0f, k);           /* tip the gun (it follows the right hand) */
    r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], r[ACT_FARM_R][1] + 12.0f, k);
    r[ACT_CHEST][1] -= 6.0f * k;
    r[ACT_HEAD][1] -= 14.0f * k;                                       /* eyes on the gun */
    float ua, fa, fy;                                                  /* left upper arm pitch, elbow, forearm yaw */
    if (s->reload_kind == ANIM_RELOAD_SHELLS) {
        const float c = 0.5f - 0.5f * cosf(u * 6.2831853f * 4.0f);   /* four trips vest -> port */
        ua = lerpf(18.0f, 42.0f, c); fa = lerpf(70.0f, 40.0f, c); fy = lerpf(-20.0f, -48.0f, c);
    } else {
        /* key times: 0.12 at the magazine, 0.35 down at the vest (old one away, new one out), 0.6 back under the gun,
         * 0.70 slap it home, 0.78 up to the charging handle, 0.86 pulled back, 0.95 on the fore-end again */
        static const float kt[8] = { 0.0f, 0.12f, 0.35f, 0.60f, 0.70f, 0.78f, 0.86f, 0.95f };
        static const float kua[8] = { 40.0f, 30.0f, 6.0f, 30.0f, 40.0f, 52.0f, 46.0f, 40.0f };
        static const float kfa[8] = { 4.0f, 48.0f, 100.0f, 52.0f, 30.0f, 36.0f, 58.0f, 4.0f };
        static const float kfy[8] = { -45.0f, -30.0f, -8.0f, -30.0f, -40.0f, -62.0f, -72.0f, -45.0f };
        int i = 0;
        while (i < 6 && u > kt[i + 1]) ++i;
        const float f = smooth01((u - kt[i]) / (kt[i + 1] - kt[i]));
        if (u >= kt[7]) { ua = kua[7]; fa = kfa[7]; fy = kfy[7]; }
        else { ua = lerpf(kua[i], kua[i + 1], f); fa = lerpf(kfa[i], kfa[i + 1], f); fy = lerpf(kfy[i], kfy[i + 1], f); }
        if (u > 0.68f && u < 0.74f) r[ACT_FARM_R][1] += 6.0f * sinf((u - 0.68f) / 0.06f * 3.14159265f);   /* the slap jolts the gun */
    }
    r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], ua, k);
    r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], fa, k);
    r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], fy, k);
}

/* Weapon switch: the arms drop the gun to the hip and bring the next one up (the gun changes at the bottom). */
static void swap_pose(const AnimState *s, float (*r)[3])
{
    const float k = sinf(s->swap * 3.14159265f);                       /* 0 -> 1 at the switch -> 0 */
    r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], -12.0f, k);
    r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], 18.0f, k);
    r[ACT_FARM_R][0] = lerpf(r[ACT_FARM_R][0], 10.0f, k);
    r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], 4.0f, k);              /* the left hand lets go */
    r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], 12.0f, k);
    r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], 0.0f, k);
    r[ACT_CHEST][0] += 10.0f * k;                                      /* a turn of the shoulders */
    r[ACT_HEAD][1] -= 6.0f * k;
}

/* Melee: a straight right jab (fists) or a backhand slash (knife), the left hand up in guard. */
static void melee_pose(const AnimState *s, float (*r)[3])
{
    const float u = s->melee;
    const float strike = u < 0.3f ? smooth01(u / 0.3f) : 1.0f - smooth01((u - 0.3f) / 0.7f);
    const float guard = smooth01(u / 0.15f) * (1.0f - smooth01((u - 0.75f) / 0.25f));
    r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], 40.0f, guard);
    r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], 115.0f, guard);
    r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], -30.0f, guard);
    if (s->melee_kind == ANIM_MELEE_KNIFE) {
        const float sweep = smooth01(u / 0.45f);                        /* from out right to across the body */
        r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], 72.0f, guard);
        r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], lerpf(-50.0f, 45.0f, sweep), guard);
        r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], 38.0f, guard);
        r[ACT_CHEST][0] += lerpf(-18.0f, 22.0f, sweep) * guard;
    } else {
        r[ACT_UARM_R][1] = lerpf(lerpf(r[ACT_UARM_R][1], 45.0f, guard), 84.0f, strike);
        r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], 8.0f, strike);
        r[ACT_FARM_R][1] = lerpf(lerpf(r[ACT_FARM_R][1], 110.0f, guard), 8.0f, strike);
        r[ACT_CHEST][0] += 18.0f * strike;                              /* shoulder into the punch */
    }
}

/* Smooth curve through the keys (no stop at each one). */
static JumpKey jump_key(const JumpKey k[JUMP_KEYS], float u)
{
    int i = 0;
    while (i < JUMP_KEYS - 2 && u > k[i + 1].u) ++i;
    const JumpKey *a = &k[i], *b = &k[i + 1], *p = i > 0 ? a - 1 : a, *n = i < JUMP_KEYS - 2 ? b + 1 : b;
    const float h = b->u - a->u, t = clamp01((u - a->u) / h), t2 = t * t, t3 = t2 * t;
    const float h0 = 2.0f * t3 - 3.0f * t2 + 1.0f, h1 = 1.0f - h0;
    const float m0 = (t3 - 2.0f * t2 + t) * h / (b->u - p->u), m1 = (t3 - t2) * h / (n->u - a->u);
    JumpKey r;
    const float *pa = &a->u, *pb = &b->u, *pp = &p->u, *pn = &n->u;
    float *pr = &r.u;
    for (int j = 0; j < (int)(sizeof(JumpKey) / sizeof(float)); ++j)
        pr[j] = h0 * pa[j] + h1 * pb[j] + m0 * (pb[j] - pp[j]) + m1 * (pn[j] - pa[j]);
    return r;
}

/* Hip-to-sole height of a leg, metres (thigh and knee angles in degrees). */
static float leg_reach(float th, float sh)
{
    return ANIM_SK_THIGH_M * cosf(th * DEG) + ANIM_SK_SHIN_M * cosf((th + sh) * DEG);
}

static void jump_pose(const AnimState *s, float a, int armed, float (*r)[3], AnimPose *o)
{
    const JumpKey st = jump_key(k_jump_stand, s->jump_u), ru = jump_key(k_jump_run, s->jump_u);
    JumpKey k;
    const float *ps = &st.u, *pr = &ru.u;
    float *pk = &k.u;
    for (int j = 0; j < (int)(sizeof(JumpKey) / sizeof(float)); ++j) pk[j] = lerpf(ps[j], pr[j], s->jump_m);
    const int R = s->lead_r;
    const int thL = R ? ACT_THIGH_R : ACT_THIGH_L, thT = R ? ACT_THIGH_L : ACT_THIGH_R;
    const int shL = R ? ACT_SHIN_R : ACT_SHIN_L, shT = R ? ACT_SHIN_L : ACT_SHIN_R;
    r[thL][1] = lerpf(r[thL][1], k.thL, a); r[shL][1] = lerpf(r[shL][1], k.shL, a);
    r[thT][1] = lerpf(r[thT][1], k.thT, a); r[shT][1] = lerpf(r[shT][1], k.shT, a);
    r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], k.chest, a);
    if (armed) {                                          /* both hands stay on the rifle */
        r[ACT_UARM_L][1] += k.gun * a;
        r[ACT_UARM_R][1] += k.gun * a;
    } else {
        const int uL = R ? ACT_UARM_R : ACT_UARM_L, uT = R ? ACT_UARM_L : ACT_UARM_R;
        const int fL = R ? ACT_FARM_R : ACT_FARM_L, fT = R ? ACT_FARM_L : ACT_FARM_R;
        r[uL][1] = lerpf(r[uL][1], k.uaL, a); r[fL][1] = lerpf(r[fL][1], k.faL, a);
        r[uT][1] = lerpf(r[uT][1], k.uaT, a); r[fT][1] = lerpf(r[fT][1], k.faT, a);
        r[ACT_UARM_L][2] = lerpf(r[ACT_UARM_L][2], -k.roll, a);
        r[ACT_UARM_R][2] = lerpf(r[ACT_UARM_R][2], k.roll, a);
    }
    /* Coming down, the lower foot meets the feet point: it touches the ground on the landing step. */
    const float eL = leg_reach(k.thL, k.shL), eT = leg_reach(k.thT, k.shT);
    o->root_y += ((eL > eT ? eL : eT) - ANIM_SK_HIP_Y) * smooth01((s->jump_u - 0.6f) / 0.4f) * a;
}

/* Landing: the knees give and push back up, the feet stay on the ground. */
static void land_pose(const AnimState *s, int armed, float (*r)[3], AnimPose *o)
{
    const float x = 1.0f - s->land;
    const float k = s->land_k * (x < 0.25f ? smooth01(x / 0.25f) : 1.0f - smooth01((x - 0.25f) / 0.75f)) * (1.0f - 0.6f * s->crouch);
    const float th = 46.0f * k, sh = -88.0f * k;
    r[ACT_THIGH_L][1] += th; r[ACT_THIGH_R][1] += th;
    r[ACT_SHIN_L][1] += sh; r[ACT_SHIN_R][1] += sh;
    r[ACT_CHEST][1] -= 18.0f * k;
    r[ACT_UARM_L][1] -= (armed ? 8.0f : 16.0f) * k;      /* the arms sink with the weight */
    r[ACT_UARM_R][1] -= (armed ? 8.0f : 16.0f) * k;
    o->root_y += leg_reach(th, sh) - ANIM_SK_HIP_Y;
}

void anim_pose(const AnimState *s, float aim_pitch, float ground_dy, int armed, AnimPose *o)
{
    const float air = smooth01(s->air);
    memset(o, 0, sizeof *o);
    float (*r)[3] = o->rot;                      /* [part][0 yaw, 1 pitch, 2 roll] */
    const float amp = clamp01(s->speed / 1.0f) * (1.0f - air);
    const float breath = sinf(s->t * 6.2831853f / 3.6f);

    /* Gait (walk/run blend), scaled in by speed. */
    const GaitKey w = gait(k_walk, s->phase), ru = gait(k_run, s->phase);
    const GaitKey g = key_lerp(&w, &ru, s->run);
    const float leg_amp = amp * (1.0f - 0.4f * s->crouch);
    r[ACT_THIGH_L][1] = g.thA * leg_amp; r[ACT_SHIN_L][1] = g.shA * leg_amp;
    r[ACT_THIGH_R][1] = g.thB * leg_amp; r[ACT_SHIN_R][1] = g.shB * leg_amp;
    o->root_y = g.bob * amp + 0.004f * breath * (1.0f - amp);
    /* Part yaw is about +Y (counter-clockwise from above); game yaw turns clockwise. */
    /* Legs follow the travel direction: hips, chest and head turn after them (run_turn_step), the
     * thighs turn at the hips for what is left. The lean goes where the chest points: into the run. */
    r[ACT_PELVIS][0] = g.pelv_yaw * amp - s->hip_y;
    r[ACT_CHEST][0] = g.chest_yaw * amp + s->hip_y - s->tor_y;
    r[ACT_THIGH_L][0] = r[ACT_THIGH_R][0] = -(s->leg_yaw - s->hip_y);
    r[ACT_HEAD][0] = s->tor_y - s->hea_y;
    r[ACT_CHEST][1] = lerpf(0.8f * breath, g.chest_pitch, amp) - ANIM_RUN_LEAN_DEG * clamp01(fabsf(s->tor_y) / 45.0f) * amp;

    if (armed) {
        /* Arms: rifle held at low ready, a little swing from the gait. */
        const float sw = 0.35f * amp;
        /* Low ready (angles fitted so the rifle crosses the body, left hand near the fore-end). */
        r[ACT_UARM_L][0] = -5.0f; r[ACT_UARM_L][1] = 40.0f + g.uaA * sw; r[ACT_UARM_L][2] = 15.0f;
        r[ACT_FARM_L][0] = -45.0f; r[ACT_FARM_L][1] = 4.0f + (g.faA - 12.0f) * 0.2f * amp;
        r[ACT_UARM_R][0] = 0.0f; r[ACT_UARM_R][1] = 5.0f + g.uaB * sw; r[ACT_UARM_R][2] = 5.0f;
        r[ACT_FARM_R][0] = 35.0f; r[ACT_FARM_R][1] = 60.0f + (g.faB - 12.0f) * 0.2f * amp;
    } else {
        /* Empty hands: arms hang a little away from the body and swing with the gait. */
        o->hidden |= 1u << ACT_RIFLE;
        r[ACT_UARM_L][1] = g.uaA * amp + 2.0f * breath; r[ACT_UARM_L][2] = -7.0f;
        r[ACT_UARM_R][1] = g.uaB * amp - 2.0f * breath; r[ACT_UARM_R][2] = 7.0f;
        const float open = ANIM_RUN_ELBOW_DEG * s->run;    /* swinging back the elbow opens (reference video) */
        r[ACT_FARM_L][1] = 10.0f + (g.faA - 10.0f - open * clamp01(-g.uaA / 38.0f)) * amp;
        r[ACT_FARM_R][1] = 10.0f + (g.faB - 10.0f - open * clamp01(-g.uaB / 38.0f)) * amp;
    }

    /* Crouch: hips drop, knees fold, chest leans. */
    if (s->crouch > 0.0f) {
        const float c = s->crouch;
        r[ACT_THIGH_L][1] += 75.0f * c; r[ACT_THIGH_R][1] += 70.0f * c;
        r[ACT_SHIN_L][1] -= 110.0f * c; r[ACT_SHIN_R][1] -= 105.0f * c;
        r[ACT_CHEST][1] -= 14.0f * c;
        o->root_y -= 0.40f * c;
    }
    if (air > 0.0f) jump_pose(s, air, armed, r, o);
    if (s->land > 0.0f) land_pose(s, armed, r, o);
    /* Aim: rifle to the shoulder, arms and head follow the camera pitch. */
    if (armed && s->aim > 0.0f) {
        const float a = s->aim, pitch = aim_pitch * 0.85f;
        /* Fitted: right wrist at the chest, rifle level and straight ahead. */
        r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], 0.0f, a);
        r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], 60.0f + pitch, a);
        r[ACT_UARM_R][2] = lerpf(r[ACT_UARM_R][2], -10.0f, a);
        r[ACT_FARM_R][0] = lerpf(r[ACT_FARM_R][0], -10.0f, a);
        r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], 35.0f, a);
        r[ACT_UARM_L][0] = lerpf(r[ACT_UARM_L][0], 10.0f, a);
        r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], 80.0f + pitch, a);
        r[ACT_UARM_L][2] = lerpf(r[ACT_UARM_L][2], 35.0f, a);
        r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], -50.0f, a);
        r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], 0.0f, a);
        r[ACT_CHEST][0] += 6.0f * a;
    }
    r[ACT_HEAD][1] = aim_pitch * 0.5f * s->aim - r[ACT_CHEST][1] * 0.5f;
    if (armed && s->reload > 0.0f) reload_pose(s, r);
    if (s->swap > 0.0f) swap_pose(s, r);
    if (!armed && s->melee > 0.0f) melee_pose(s, r);
    if (s->hl > 0.0f) heal_pose(s, r, o);
    if (s->vw > 0.0f) vault_pose(s, armed, r, o);
    /* Freefall (reference video): belly to earth, upper arms out at shoulder height with the
     * hands up (a W), long legs apart. The root tilt (descent_root) lays the body down. Stick
     * forward dives: arms swept back along the body, legs together. Sideways (or turning) opens
     * the arms straight out, drooping to the belly, and the legs wide, the inner knee bent; it
     * wins over the dive's tuck. Stick back sits up: arms high in a V, knees wide and forward.
     * The arms lead and the legs trail (drop_step); after the jump the right arm comes up first. */
    if (s->ff > 0.0f) {
        const float a = s->ff, as = clampf(s->ars, -1.1f, 1.1f), ls = clampf(s->lgs, -1.2f, 1.2f);
        const float aw = clamp01(s->arw), lw = clamp01(s->lgw);                                 /* opened by the turn */
        const float af = clampf(s->arf, 0.0f, 1.1f) * (1.0f - aw), ab = clamp01(-s->arf) * (1.0f - aw);
        const float lf = clampf(s->lgf, 0.0f, 1.15f) * (1.0f - lw), lb = clamp01(-s->lgf) * (1.0f - lw);
        const float inL = clamp01(-ls), inR = clamp01(ls);                                      /* which knee is inside */
        const float w1 = sinf(s->t * 2.7f), w2 = sinf(s->t * 4.1f + 1.3f), w3 = sinf(s->t * 8.3f + 0.6f);
        const float slow = 1.6f * w1 + 1.1f * w3, slow2 = 1.6f * w2 - 1.1f * w3;                /* arms riding the air */
        const float fl = FALL_FLUTTER_DEG * s->wind * sinf(s->t * 17.0f), fl2 = FALL_FLUTTER_DEG * s->wind * sinf(s->t * 14.3f + 1.3f);
        const float exR = 1.0f - smooth01((s->ff_t - 0.05f) / 0.45f), exL = 1.0f - smooth01((s->ff_t - 0.15f) / 0.55f);
        float ua = 95.0f, uy = 10.0f, up = 0.0f, fa = 46.0f, fp = 10.0f;
        ua = lerpf(ua, 27.0f, af); uy = lerpf(uy, 0.0f, af); up = lerpf(up, -10.0f, af); fa = lerpf(fa, 10.0f, af); fp = lerpf(fp, 8.0f, af);
        ua = lerpf(ua, 128.0f, ab); uy = lerpf(uy, 20.0f, ab); fa = lerpf(fa, 12.0f, ab); fp = lerpf(fp, 16.0f, ab);
        ua = lerpf(ua, 88.0f, aw); uy = lerpf(uy, 28.0f, aw); fa = lerpf(fa, 8.0f, aw); fp = lerpf(fp, 6.0f, aw);
        const float uaR = lerpf(ua, 48.0f, exR) + slow, uaL = lerpf(ua, 40.0f, exL) + slow2;
        const float faR = lerpf(fa, 10.0f, exR) - 0.6f * slow2 + fl, faL = lerpf(fa, 10.0f, exL) - 0.6f * slow + fl2;
        float tr = 14.0f, tp = -2.0f, sp = -32.0f;
        tr = lerpf(tr, 5.0f, lf); tp = lerpf(tp, -4.0f, lf); sp = lerpf(sp, -18.0f, lf);
        tr = lerpf(tr, 30.0f, lb); tp = lerpf(tp, 40.0f, lb); sp = lerpf(sp, -72.0f, lb);
        tr = lerpf(tr, 20.0f, lw);
        const float swing = 16.0f * (s->ars - s->lgs);                                          /* legs left behind by a turn */
        const float tpL = tp + 10.0f * inL - 8.0f * inR + 0.8f * w2, tpR = tp + 10.0f * inR - 8.0f * inL - 0.8f * w1;
        const float spL = sp - 16.0f * inL + 10.0f * inR + w1 + fl2, spR = sp - 16.0f * inR + 10.0f * inL - w2 - fl;
        const float hd = lerpf(lerpf(34.0f, 22.0f, af), 42.0f, ab), cp = lerpf(8.0f, 2.0f, lb);
        const float set[8][3] = {
            { -uy, up, -uaL }, { 0.0f, fp, -faL }, { uy, up, uaR }, { 0.0f, fp, faR },
            { 0.0f, tpL, -tr - swing }, { 0.0f, spL, 0.0f }, { 0.0f, tpR, tr - swing }, { 0.0f, spR, 0.0f },
        };
        for (int i = 0; i < 8; ++i)                            /* ACT_UARM_L .. ACT_SHIN_R */
            for (int k = 0; k < 3; ++k) r[ACT_UARM_L + i][k] = lerpf(r[ACT_UARM_L + i][k], set[i][k], a);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], cp, a);       /* arched back */
        r[ACT_PELVIS][0] *= 1.0f - a;                          /* no walking leg turn (leg_yaw) when drifting sideways */
        r[ACT_CHEST][0] *= 1.0f - a;
        r[ACT_HEAD][0] = lerpf(r[ACT_HEAD][0], -12.0f * as, a);    /* looks into the turn */
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], hd, a);         /* looking ahead, not at the ground */
        o->root_y *= 1.0f - a;
    }
    /* Parachute (reference video): hanging with the hands up on the toggles, elbows out and low,
     * legs dangling behind the body's swing. Forward trails the legs with the knees bent;
     * sideways pulls that hand down its riser and the feet go out; back, and the last metres
     * by themselves, pull both hands down to the hips and lift the legs; then the feet reach
     * for the ground. The opening flings the arms out while the feet lag behind and kick
     * through to the front; the right hand finds its toggle first, then the left. */
    if (s->ch > 0.0f) {
        const float a = s->ch, c = s->calm, t = s->ch_t;
        const float fwd = (s->sf > 0.0f ? s->sf : 0.0f) * c * (1.0f - s->flare), side = s->ss * c * (1.0f - s->flare);
        const float back = (s->sf < 0.0f ? -s->sf : 0.0f) * c * (1.0f - s->flare);
        const float legs = s->flare * s->flare, sit = 0.55f * back > legs ? 0.55f * back : legs;      /* the arms go first */
        const float early = clamp01(t / 0.12f);              /* 0 again once landed: ch_t is reset */
        const float lag = early * (1.0f - smooth01((t - 0.48f) / 0.28f));
        const float kick = smooth01((t - 0.70f) / 0.30f) * (1.0f - smooth01((t - 1.40f) / 0.60f));
        const float grab = early * (1.0f - smooth01((t - 0.14f) / 0.30f));
        const float dangle = clampf(s->sw - s->lg, -25.0f, 25.0f) * c, dangle_s = clampf(s->bb - s->lb, -20.0f, 20.0f) * c;
        const float al = s->on_ground ? lerpf(a * a, a, clamp01(s->speed)) : a;    /* touchdown: the knees give at once (land_pose) */
        for (int i = 0; i < 2; ++i) {                        /* 0 left, 1 right */
            const float sg = i ? 1.0f : -1.0f;
            const int ua = i ? ACT_UARM_R : ACT_UARM_L, fa = i ? ACT_FARM_R : ACT_FARM_L;
            const int th = i ? ACT_THIGH_R : ACT_THIGH_L, sh = i ? ACT_SHIN_R : ACT_SHIN_L;
            const float pull = clamp01(sg * side + back), out = early * (1.0f - smooth01((t - (i ? 0.88f : 1.28f)) / 0.44f));
            float m[4], l[2];
            for (int k = 0; k < 4; ++k) {
                m[k] = lerpf(k_ch_arm[CH_ARM_UP][k], k_ch_arm[CH_ARM_FWD][k], fwd);
                m[k] = lerpf(m[k], k_ch_arm[CH_ARM_PULL][k], pull);
                m[k] = lerpf(m[k], k_ch_arm[CH_ARM_FLARE][k], smooth01(1.3f * s->flare));
                m[k] = lerpf(m[k], k_ch_arm[CH_ARM_OUT][k], out);
                if (i) m[k] = lerpf(m[k], k_ch_arm[CH_ARM_GRAB][k], grab);
            }
            for (int k = 0; k < 2; ++k) {
                l[k] = lerpf(k_ch_leg[CH_LEG_HANG][i][k], k_ch_leg[CH_LEG_FWD][i][k], fwd);
                l[k] = lerpf(l[k], k_ch_leg[CH_LEG_SIT][i][k], sit);
                l[k] = lerpf(l[k], k_ch_leg[CH_LEG_LAG][i][k], lag);
                l[k] = lerpf(l[k], k_ch_leg[CH_LEG_KICK][i][k], kick);
                l[k] = lerpf(l[k], k_ch_leg[CH_LEG_LAND][i][k], s->reach);
            }
            l[0] += dangle + 2.5f * c * sinf(s->t * 1.9f + 1.7f * (float)i);
            l[1] += 0.5f * dangle;
            const float spread = sg * (4.0f + 14.0f * kick + 4.0f * sit * (1.0f - s->reach)) - 7.0f * side + dangle_s;
            r[ua][0] = lerpf(r[ua][0], 0.0f, a); r[ua][1] = lerpf(r[ua][1], m[1], a); r[ua][2] = lerpf(r[ua][2], sg * m[0], a);
            r[fa][0] = lerpf(r[fa][0], 0.0f, a); r[fa][1] = lerpf(r[fa][1], m[3], a); r[fa][2] = lerpf(r[fa][2], sg * m[2], a);
            r[th][0] = lerpf(r[th][0], 0.0f, al); r[th][1] = lerpf(r[th][1], l[0], al); r[th][2] = lerpf(r[th][2], spread, al);
            r[sh][1] = lerpf(r[sh][1], l[1] > 0.0f ? 0.0f : l[1], al);
        }
        r[ACT_PELVIS][0] = lerpf(r[ACT_PELVIS][0], 0.0f, a);                   /* no walking leg turn in the air */
        r[ACT_CHEST][0] = lerpf(r[ACT_CHEST][0], 0.0f, a);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], -4.0f * sit, a);
        r[ACT_HEAD][0] = lerpf(r[ACT_HEAD][0], -12.0f * side, a);              /* looks where it is going */
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], -8.0f - 8.0f * sit + 0.6f * s->sw * c, a);
        /* Reaching for the ground and just after: the lower sole (its toe when the shin leans back)
         * stays on the feet point, then the landing pose takes over. */
        const float *tL = r[ACT_THIGH_L], *tR = r[ACT_THIGH_R], nL = tL[1] + r[ACT_SHIN_L][1], nR = tR[1] + r[ACT_SHIN_R][1];
        const float eL = leg_reach(tL[1], r[ACT_SHIN_L][1]) + CHUTE_TOE_M * sinf(clampf(-nL, 0.0f, 60.0f) * DEG);
        const float eR = leg_reach(tR[1], r[ACT_SHIN_R][1]) + CHUTE_TOE_M * sinf(clampf(-nR, 0.0f, 60.0f) * DEG);
        o->root_y = lerpf(o->root_y * (s->on_ground ? 1.0f : 1.0f - a), (eL > eR ? eL : eR) - ANIM_SK_HIP_Y, s->reach * smooth01(2.5f * a));
    }
    if (s->ff > 0.0f || s->ch > 0.0f) {
        o->has_root = 1;
        descent_root(s, o->root);
    }
    o->shadow_y = ground_dy;
}

/* ---- matrices ---- */

typedef float M34[12];                                 /* row-major 3x4 */

static void m34_mul(const float *a, const float *b, float *o)
{
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j)
            o[i * 4 + j] = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] + a[i * 4 + 2] * b[2 * 4 + j];
        o[i * 4 + 3] += a[i * 4 + 3];
    }
}

/* T(pivot) * Ry * Rx * Rz * T(-pivot) */
static void local_m34(const float rot[3], const float pv[3], float *o)
{
    const float cy = cosf(rot[0] * DEG), sy = sinf(rot[0] * DEG);
    const float cx = cosf(rot[1] * DEG), sx = sinf(rot[1] * DEG);
    const float cz = cosf(rot[2] * DEG), sz = sinf(rot[2] * DEG);
    /* Ry * Rx */
    const float a[3][3] = {
        { cy, sy * sx, sy * cx },
        { 0.0f, cx, -sx },
        { -sy, cy * sx, cy * cx },
    };
    /* (Ry Rx) * Rz */
    float R[3][3];
    for (int i = 0; i < 3; ++i) {
        R[i][0] = a[i][0] * cz + a[i][1] * sz;
        R[i][1] = -a[i][0] * sz + a[i][1] * cz;
        R[i][2] = a[i][2];
    }
    for (int i = 0; i < 3; ++i) {
        o[i * 4 + 0] = R[i][0]; o[i * 4 + 1] = R[i][1]; o[i * 4 + 2] = R[i][2];
        o[i * 4 + 3] = pv[i] - (R[i][0] * pv[0] + R[i][1] * pv[1] + R[i][2] * pv[2]);
    }
}

void anim_part_m34(const float rot[3], const float pivot[3], float out[12]) { local_m34(rot, pivot, out); }

/* Descent geometry (metres, rest pose; the canopy centre matches tools/baker/actors.c). */
#define DROP_TILT_PIV_M   1.0f     /* freefall: the body tilts about its middle, hanging about the shoulders */
#define DROP_PITCH_PIV_M  2.0f     /* the rig pitches about a point just above the soldier: the canopy moves ahead */
#define DROP_BANK_PIV_M   3.2f     /* ... and banks about a point between soldier and canopy */
#define DROP_CANOPY_Y_M   5.4f     /* canopy centre */

/* Canopy and lines as one rig: bank into a drift or turn * pitch ahead of the body. */
static void rig_m34(const AnimState *s, float m[12])
{
    const float U = ACTORS_MESH_UNITS, k = s->ch * s->calm;
    const float r_bank[3] = { 0.0f, 0.0f, -(s->rol + 0.8f * sinf(s->t * 1.6f + 1.0f)) * k };
    const float r_pit[3] = { 0.0f, -(s->pit + 1.0f * sinf(s->t * 1.1f)) * k, 0.0f };
    const float pb[3] = { 0.0f, DROP_BANK_PIV_M * U, 0.0f }, pp[3] = { 0.0f, DROP_PITCH_PIV_M * U, 0.0f };
    M34 a, b;
    local_m34(r_bank, pb, a);
    local_m34(r_pit, pp, b);
    m34_mul(a, b, m);
}

/* What hangs from the rig: carried by it at the shoulders, with its own pitch and roll. */
static void hang_m34(const AnimState *s, const float rig[12], float m[12])
{
    const float k = s->ch * s->calm, ph[3] = { 0.0f, ACT_CHUTE_ANCHOR_Y * ACTORS_MESH_UNITS, 0.0f };
    const float r[3] = { 0.0f, -(s->sw + 1.2f * sinf(s->t * 1.1f - 0.7f)) * k, -s->bb * k };
    local_m34(r, ph, m);
    for (int i = 0; i < 3; ++i) m[i * 4 + 3] += rig[i * 4 + 1] * ph[1] + rig[i * 4 + 3] - ph[i];
}

/* The whole body in the descent: it hangs from the rig (hang_m34)
 * * tilt (belly down) * twist (freefall roll about the body's long axis). Identity once landed. */
static void descent_root(const AnimState *s, float m[12])
{
    const float U = ACTORS_MESH_UNITS, c = s->calm, wob = s->ff * (1.0f - s->ch);
    const float w1 = sinf(s->t * 2.6f), w2 = sinf(s->t * 3.9f + 0.7f), w3 = sinf(s->t * 7.9f);    /* floating on the air */
    const float tilt = (s->tilt + FALL_WOBBLE_DEG * (w1 + 0.4f * w3) * wob) * c;
    const float twist = (s->bank + FALL_WOBBLE_DEG * (1.2f * w2 - 0.5f * w3)) * wob * c;
    const float pt[3] = { 0.0f, lerpf(DROP_TILT_PIV_M, ACT_CHUTE_ANCHOR_Y, s->ch) * U, 0.0f };
    const float r_tilt[3] = { 0.0f, -tilt, 0.0f }, r_twist[3] = { twist, 0.0f, 0.0f };
    M34 a, b, t0;
    local_m34(r_tilt, pt, a);
    local_m34(r_twist, pt, b);
    m34_mul(a, b, t0);
    rig_m34(s, b);
    hang_m34(s, b, a);
    m34_mul(a, t0, m);
    m[7] += FALL_BOB_M * U * (0.7f * w1 + 0.3f * w3) * wob * c;
}

void anim_chute_bones(const AnimState *s, float out[ACT_PART_COUNT * 12])
{
    const float U = ACTORS_MESH_UNITS, c = s->calm, o = s->open;
    memset(out, 0, ACT_PART_COUNT * 12 * sizeof(float));
    M34 body, rot, m, rig, hang;
    descent_root(s, body);
    rig_m34(s, rig);
    hang_m34(s, rig, hang);
    /* Canopy (part 0): a small bundle streams off the pack, runs out the lines and snaps open -
     * height and chord first, the span last with a little overshoot - while it swings from
     * trailing behind to overhead. Risers and lower line ends (part 1) start gathered at the
     * pack and come out with the bundle; they hang on the shoulders in line with the rig, not
     * with the body, which may still be head down. Fully open and calm both are the identity,
     * where the landing collapse starts. */
    const float e = smooth01((o - 0.08f) / (CHUTE_LINE_STRETCH - 0.08f)), trail = 1.0f - smooth01((o - CHUTE_BUNDLE) / 0.55f);
    const float chord = smooth01((o - CHUTE_BUNDLE) / (0.84f * CHUTE_FILL - CHUTE_BUNDLE)), g = lerpf(0.05f, 1.0f, e);
    const float ring = 0.18f * (1.0f - o) * clamp01((o - CHUTE_FILL) / 0.04f) * sinf((o - CHUTE_FILL) * 20.0f);
    const float scale[3] = {
        lerpf(0.045f, 1.0f, smooth01((o - CHUTE_BUNDLE) / (CHUTE_FILL - CHUTE_BUNDLE))) * (1.0f + ring + 0.010f * sinf(s->t * 3.7f) * c * o),
        lerpf(0.09f, 1.0f, chord), lerpf(0.12f, 1.0f, chord) * (1.0f - ring),
    };
    /* The wing dips or lifts its nose a little ahead of the rig. */
    const float pitch = -clampf(0.08f * s->pit_v, -6.0f, 6.0f) * c * o + 34.0f * trail;
    const float r[3] = { 10.0f * trail, pitch, -6.0f * trail }, zero[3] = { 0.0f, 0.0f, 0.0f };
    const float cc[3] = { 0.0f, DROP_CANOPY_Y_M * U, 0.0f }, pack[3] = { 0.0f, 1.25f * U, 0.20f * U };
    local_m34(r, zero, rot);
    for (int i = 0; i < 3; ++i) {
        const float from = body[i * 4] * pack[0] + body[i * 4 + 1] * pack[1] + body[i * 4 + 2] * pack[2] + body[i * 4 + 3];
        const float neck = body[i * 4 + 1] * ACT_CHUTE_ANCHOR_Y * U + body[i * 4 + 3];
        for (int j = 0; j < 3; ++j) {
            m[i * 4 + j] = rot[i * 4 + j] * scale[j];
            out[12 + i * 4 + j] = hang[i * 4 + j] * g;
        }
        out[12 + i * 4 + 3] = lerpf(from, neck, g) - out[12 + i * 4 + 1] * ACT_CHUTE_ANCHOR_Y * U;
        m[i * 4 + 3] = lerpf(from, cc[i] + (i == 2 ? 1.3f * trail * U : 0.0f), e) - (m[i * 4] * cc[0] + m[i * 4 + 1] * cc[1] + m[i * 4 + 2] * cc[2]);
    }
    m34_mul(rig, m, out);
}

void anim_bones(const AnimPose *p, const AnimSkeleton *sk, float out[ACT_PART_COUNT * 12])
{
    M34 world[ACT_PART_COUNT];
    for (int i = 0; i < ACT_PART_COUNT; ++i) {
        float *w = world[i];
        if (i == ACT_SHADOW) {
            memset(w, 0, sizeof(M34));
            w[0] = w[5] = w[10] = 1.0f;
            w[7] = p->shadow_y * ACTORS_MESH_UNITS;
        } else {
            M34 local;
            local_m34(p->rot[i], sk->pivot[i], local);
            if (sk->parent[i] >= ACT_PART_COUNT) {          /* root: the pelvis, lifted by root_y */
                local[7] += p->root_y * ACTORS_MESH_UNITS;
                if (p->has_root) m34_mul(p->root, local, w);    /* descent: tilt / swing / bank */
                else memcpy(w, local, sizeof(M34));
            } else {
                m34_mul(world[sk->parent[i]], local, w);
            }
        }
        if (p->hidden & (1u << i)) memset(out + i * 12, 0, sizeof(M34));
        else memcpy(out + i * 12, w, sizeof(M34));
    }
}
