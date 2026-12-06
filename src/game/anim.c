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

void anim_init(AnimState *s, float yaw_deg)
{
    memset(s, 0, sizeof *s);
    s->body_yaw = yaw_deg;
    s->dir = 1.0f;
    s->on_ground = 1;
}

void anim_step(AnimState *s, const AnimInput *in, float dt)
{
    s->t += dt;
    if (s->t > 1000.0f) s->t -= 1000.0f;
    const float sp = sqrtf(in->vx * in->vx + in->vz * in->vz);
    s->speed += (sp - s->speed) * clamp01(dt * 12.0f);
    s->run = approach(s->run, clamp01((s->speed - ANIM_WALK_MAX_MPS) / (ANIM_RUN_MIN_MPS - ANIM_WALK_MAX_MPS)), 4.0f, dt);

    /* Facing: the camera (player, or anyone aiming), else the direction of travel. */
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
    if (rel > 70.0f) rel = 70.0f;
    if (rel < -70.0f) rel = -70.0f;
    s->leg_yaw = approach(s->leg_yaw, rel, 360.0f, dt);
    s->dir = dir;

    /* Gait phase from distance travelled: the stride matches the speed. */
    float cycle = lerpf(ANIM_WALK_CYCLE_M, ANIM_RUN_CYCLE_M, s->run);
    cycle = lerpf(cycle, ANIM_CROUCH_CYCLE_M, s->crouch);
    if (in->on_ground) {
        s->phase += dir * sp * dt / cycle;
        s->phase -= floorf(s->phase);
    }

    if (in->on_ground && !s->on_ground && s->air > 0.3f) s->land = 1.0f;
    s->on_ground = in->on_ground;
    s->air = approach(s->air, in->on_ground ? 0.0f : 1.0f, in->on_ground ? 12.0f : 6.0f, dt);
    s->land = approach(s->land, 0.0f, 4.0f, dt);
    s->crouch = approach(s->crouch, in->crouch ? 1.0f : 0.0f, 6.0f, dt);
    s->aim = approach(s->aim, in->aim ? 1.0f : 0.0f, 8.0f, dt);
    s->ff = approach(s->ff, in->freefall ? 1.0f : 0.0f, 3.0f, dt);
    s->ch = approach(s->ch, in->chute ? 1.0f : 0.0f, 3.0f, dt);
    /* Healing (user after M31): the pose of the item in use; the weapon goes away meanwhile. */
    if (in->heal && in->heal != s->heal_kind) { s->heal_kind = in->heal; s->heal_t = 0.0f; }
    if (in->heal) s->heal_t += dt;
    s->hl = approach(s->hl, in->heal ? 1.0f : 0.0f, 6.0f, dt);
    if (s->hl <= 0.0f) s->heal_kind = ANIM_HEAL_NONE;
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
    }
#undef SET
    for (int p = 0; p < ACT_PART_COUNT; ++p)
        if (use[p]) for (int k = 0; k < 3; ++k) r[p][k] = lerpf(r[p][k], set[p][k], a);
    if (a > 0.5f) o->hidden |= 1u << ACT_RIFLE;              /* the gun is put away while healing */
}

void anim_pose(const AnimState *s, float aim_pitch, float ground_dy, int armed, AnimPose *o)
{
    memset(o, 0, sizeof *o);
    float (*r)[3] = o->rot;                      /* [part][0 yaw, 1 pitch, 2 roll] */
    const float amp = clamp01(s->speed / 1.0f) * (1.0f - s->air);
    const float breath = sinf(s->t * 6.2831853f / 3.6f);

    /* Gait (walk/run blend), scaled in by speed. */
    const GaitKey w = gait(k_walk, s->phase), ru = gait(k_run, s->phase);
    const GaitKey g = key_lerp(&w, &ru, s->run);
    const float leg_amp = amp * (1.0f - 0.4f * s->crouch);
    r[ACT_THIGH_L][1] = g.thA * leg_amp; r[ACT_SHIN_L][1] = g.shA * leg_amp;
    r[ACT_THIGH_R][1] = g.thB * leg_amp; r[ACT_SHIN_R][1] = g.shB * leg_amp;
    o->root_y = g.bob * amp + 0.004f * breath * (1.0f - amp);
    /* Part yaw is about +Y (counter-clockwise from above); game yaw turns clockwise. */
    r[ACT_PELVIS][0] = g.pelv_yaw * amp - s->leg_yaw;
    r[ACT_CHEST][0] = g.chest_yaw * amp + s->leg_yaw;               /* upper body keeps the facing */
    r[ACT_CHEST][1] = lerpf(0.8f * breath, g.chest_pitch, amp);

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
        r[ACT_FARM_L][1] = 10.0f + (g.faA - 10.0f) * amp;
        r[ACT_FARM_R][1] = 10.0f + (g.faB - 10.0f) * amp;
    }

    /* Crouch: hips drop, knees fold, chest leans. */
    if (s->crouch > 0.0f) {
        const float c = s->crouch;
        r[ACT_THIGH_L][1] += 75.0f * c; r[ACT_THIGH_R][1] += 70.0f * c;
        r[ACT_SHIN_L][1] -= 110.0f * c; r[ACT_SHIN_R][1] -= 105.0f * c;
        r[ACT_CHEST][1] -= 14.0f * c;
        o->root_y -= 0.40f * c;
    }
    /* In the air: one knee up, legs tucked. */
    if (s->air > 0.0f) {
        const float a = s->air;
        r[ACT_THIGH_L][1] = lerpf(r[ACT_THIGH_L][1], 34.0f, a); r[ACT_SHIN_L][1] = lerpf(r[ACT_SHIN_L][1], -52.0f, a);
        r[ACT_THIGH_R][1] = lerpf(r[ACT_THIGH_R][1], 6.0f, a);  r[ACT_SHIN_R][1] = lerpf(r[ACT_SHIN_R][1], -24.0f, a);
        r[ACT_UARM_L][2] -= 10.0f * a;
    }
    /* Landing: absorb with the knees. */
    if (s->land > 0.0f) {
        const float l = s->land * s->land;
        r[ACT_THIGH_L][1] += 26.0f * l; r[ACT_THIGH_R][1] += 26.0f * l;
        r[ACT_SHIN_L][1] -= 48.0f * l; r[ACT_SHIN_R][1] -= 48.0f * l;
        r[ACT_CHEST][1] -= 8.0f * l;
        o->root_y -= 0.10f * l;
    }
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
    if (s->hl > 0.0f) heal_pose(s, r, o);
    /* M21 freefall: belly down (the renderer tilts the body), arms and legs spread, head up. */
    if (s->ff > 0.0f) {
        const float a = s->ff;
        r[ACT_UARM_L][0] = lerpf(r[ACT_UARM_L][0], 0.0f, a); r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], 15.0f, a);
        r[ACT_UARM_L][2] = lerpf(r[ACT_UARM_L][2], -80.0f, a); r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], 40.0f, a);
        r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], 0.0f, a); r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], 15.0f, a);
        r[ACT_UARM_R][2] = lerpf(r[ACT_UARM_R][2], 80.0f, a); r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], 40.0f, a);
        r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], 0.0f, a); r[ACT_FARM_R][0] = lerpf(r[ACT_FARM_R][0], 0.0f, a);
        r[ACT_THIGH_L][1] = lerpf(r[ACT_THIGH_L][1], -12.0f, a); r[ACT_THIGH_L][2] = lerpf(r[ACT_THIGH_L][2], -14.0f, a);
        r[ACT_THIGH_R][1] = lerpf(r[ACT_THIGH_R][1], -12.0f, a); r[ACT_THIGH_R][2] = lerpf(r[ACT_THIGH_R][2], 14.0f, a);
        r[ACT_SHIN_L][1] = lerpf(r[ACT_SHIN_L][1], -55.0f, a); r[ACT_SHIN_R][1] = lerpf(r[ACT_SHIN_R][1], -45.0f, a);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], 8.0f, a);   /* arched back */
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], 38.0f, a);    /* looking ahead, not at the ground */
        o->root_y *= 1.0f - a;
    }
    /* M21 parachute: hanging, hands up on the risers, legs relaxed. */
    if (s->ch > 0.0f) {
        const float a = s->ch;
        r[ACT_UARM_L][0] = lerpf(r[ACT_UARM_L][0], 0.0f, a); r[ACT_UARM_L][1] = lerpf(r[ACT_UARM_L][1], 10.0f, a);
        r[ACT_UARM_L][2] = lerpf(r[ACT_UARM_L][2], -150.0f, a); r[ACT_FARM_L][1] = lerpf(r[ACT_FARM_L][1], 25.0f, a);
        r[ACT_UARM_R][0] = lerpf(r[ACT_UARM_R][0], 0.0f, a); r[ACT_UARM_R][1] = lerpf(r[ACT_UARM_R][1], 10.0f, a);
        r[ACT_UARM_R][2] = lerpf(r[ACT_UARM_R][2], 150.0f, a); r[ACT_FARM_R][1] = lerpf(r[ACT_FARM_R][1], 25.0f, a);
        r[ACT_FARM_L][0] = lerpf(r[ACT_FARM_L][0], 0.0f, a); r[ACT_FARM_R][0] = lerpf(r[ACT_FARM_R][0], 0.0f, a);
        r[ACT_THIGH_L][1] = lerpf(r[ACT_THIGH_L][1], 14.0f, a); r[ACT_THIGH_R][1] = lerpf(r[ACT_THIGH_R][1], 4.0f, a);
        r[ACT_THIGH_L][2] = lerpf(r[ACT_THIGH_L][2], 0.0f, a); r[ACT_THIGH_R][2] = lerpf(r[ACT_THIGH_R][2], 0.0f, a);
        r[ACT_SHIN_L][1] = lerpf(r[ACT_SHIN_L][1], -22.0f, a); r[ACT_SHIN_R][1] = lerpf(r[ACT_SHIN_R][1], -10.0f, a);
        r[ACT_CHEST][1] = lerpf(r[ACT_CHEST][1], 0.0f, a);
        r[ACT_HEAD][1] = lerpf(r[ACT_HEAD][1], -10.0f, a);
        o->root_y *= 1.0f - a;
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
                memcpy(w, local, sizeof(M34));
                w[7] += p->root_y * ACTORS_MESH_UNITS;
            } else {
                m34_mul(world[sk->parent[i]], local, w);
            }
        }
        if (p->hidden & (1u << i)) memset(out + i * 12, 0, sizeof(M34));
        else memcpy(out + i * 12, w, sizeof(M34));
    }
}
