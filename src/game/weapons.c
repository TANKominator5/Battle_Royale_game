/* Survive Royale - weapons (see weapons.h). */
#include "game/weapons.h"

#include <math.h>
#include <string.h>

#include "config.h"

/* Each gun has its own recoil (user after M21d): kick / climb / side / drift / recover / punch.
 *            dmg   rpm  mag mode     pel reload full  zero  floor hip   aim   iron  kick climb side  drift  rec   rdps punch draw */
const WeaponDef k_weapons[ITEM_WEAPON_COUNT] = {
    /* VIPER 9    */ { 22, 400, 15, WM_SEMI, 1, 1.6f,  20,  50, 0.60f, 3.0f, 1.0f,  52, 1.2f, 0.00f, 0.40f,  0.00f, 0.80f, 14, 1.6f, 0.30f },
    /* COBRA      */ { 45, 150,  6, WM_SEMI, 1, 2.4f,  25,  60, 0.60f, 3.0f, 0.8f,  52, 3.2f, 0.00f, 0.70f,  0.15f, 0.75f, 10, 4.0f, 0.35f },
    /* HORNET     */ { 18, 750, 30, WM_AUTO, 1, 2.2f,  25,  60, 0.50f, 4.0f, 1.5f,  50, 0.42f, 0.03f, 0.35f, 0.10f, 0.65f, 12, 0.8f, 0.40f },
    /* MAMBA      */ { 15,1000, 25, WM_AUTO, 1, 1.9f,  15,  40, 0.50f, 5.0f, 2.0f,  52, 0.48f, 0.04f, 0.60f, -0.18f, 0.60f, 13, 0.9f, 0.35f },
    /* RAPTOR     */ { 30, 600, 30, WM_AUTO, 1, 2.6f,  60, 150, 0.50f, 3.5f, 0.8f,  46, 0.68f, 0.035f, 0.45f, 0.16f, 0.60f, 10, 1.1f, 0.55f },
    /* FALCON     */ { 28, 700, 30, WM_AUTO, 1, 2.8f,  55, 140, 0.50f, 3.2f, 0.7f,  46, 0.60f, 0.03f, 0.32f, -0.10f, 0.65f, 11, 1.0f, 0.55f },
    /* HAWK       */ { 50, 180, 10, WM_SEMI, 1, 3.0f, 120, 220, 0.60f, 4.0f, 0.3f,  44, 2.1f, 0.00f, 0.50f,  0.00f, 0.80f,  9, 2.6f, 0.60f },
    /* GRIZZLY    */ { 28, 650, 60, WM_AUTO, 1, 5.0f,  60, 150, 0.50f, 4.5f, 1.2f,  46, 0.75f, 0.02f, 0.70f, 0.24f, 0.55f,  9, 1.3f, 0.75f },
    /* BULLDOG    */ {  9,  70,  5, WM_PUMP,12, 3.5f,   8,  25, 0.20f, 5.0f, 4.0f,  55, 3.0f, 0.00f, 0.90f,  0.00f, 0.85f,  9, 4.0f, 0.55f },
    /* JACKAL     */ {  9, 300,  2, WM_SEMI,12, 2.8f,   6,  20, 0.20f, 5.5f, 4.5f,  55, 3.6f, 0.00f, 1.00f,  0.00f, 0.85f,  9, 4.5f, 0.50f },
    /* LONGBOW    */ { 80,  40,  5, WM_PUMP, 1, 3.5f, 250, 250, 1.00f, 6.0f, 0.05f, 42, 4.2f, 0.00f, 0.60f,  0.00f, 0.85f,  6, 5.5f, 0.70f },
};

float weapon_scope_fov(int weapon_item, int scope_item)
{
    const int w = item_weapon_index(weapon_item);
    const float iron = w >= 0 ? k_weapons[w].iron_fov : VIEW_FOV_DEG;
    switch (scope_item) {
    case ITEM_SCOPE_RD: return iron - SCOPE_RD_FOV_LESS;
    case ITEM_SCOPE_2X: return VIEW_FOV_DEG / 2.0f;
    case ITEM_SCOPE_4X: return VIEW_FOV_DEG / 4.0f;
    default:            return iron;
    }
}

void weapon_reset(WeaponCtl *c)
{
    const uint32_t rng = c->rng ? c->rng : 0x2545F491u;
    memset(c, 0, sizeof *c);
    c->rng = rng;
    c->slot_seen = INV_NO_SLOT;
}

float weapon_rand(WeaponCtl *c)
{
    uint32_t x = c->rng ? c->rng : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    c->rng = x;
    return (float)(x >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

static const WeaponDef *in_hand(const Inventory *v, int *slot)
{
    if (v->active == INV_NO_SLOT || !v->weapon[v->active]) return NULL;
    *slot = v->active;
    return &k_weapons[item_weapon_index(v->weapon[v->active])];
}

float weapon_spread(const WeaponCtl *c, const Inventory *v, const WeaponInput *in)
{
    int s;
    const WeaponDef *d = in_hand(v, &s);
    if (!d) return 0.0f;
    float sp = d->spread_hip + (d->spread_aim - d->spread_hip) * c->scope_k;
    if (in->moving) sp *= SPREAD_MOVING_MUL;
    if (in->in_air) sp *= SPREAD_AIR_MUL;
    if (in->crouched) sp *= SPREAD_CROUCH_MUL;
    return sp + c->bloom * (1.0f - 0.6f * c->scope_k);
}

static void start_reload(WeaponCtl *c, Inventory *v, int s, const WeaponDef *d)
{
    const int ammo = k_items[v->weapon[s]].ammo;
    if (c->reloading || v->mag[s] >= d->mag || !v->count[ammo]) return;
    c->reloading = 1;
    c->reload_t = d->reload_s;
    c->scoped = 0;                                        /* the sight comes down to reload */
}

void weapon_step(WeaponCtl *c, Inventory *v, const WeaponInput *in, float dt, float *pitch, float *yaw, ShotOut *out)
{
    memset(out, 0, sizeof *out);
    int s = INV_NO_SLOT;
    const WeaponDef *d = in_hand(v, &s);
    const uint8_t witem = d ? v->weapon[s] : 0;
    if ((uint8_t)s != c->slot_seen || witem != c->weapon_seen) {   /* switched, picked up or dropped */
        c->slot_seen = (uint8_t)s;
        c->weapon_seen = witem;
        c->reloading = 0;
        c->scoped = 0;
        c->burst = 0;
        c->bloom = 0.0f;
        c->cooldown = d ? d->draw_s : 0.0f;
    }
    c->punch *= expf(-PUNCH_DECAY * dt);
    c->since_shot += dt;
    c->bloom *= expf(-BLOOM_DECAY * dt);
    if (c->cooldown > 0.0f) c->cooldown -= dt;
    /* Recovery: after a burst part of the climb comes back down (the rest stays: pull down to control it). */
    if (c->since_shot > RECOIL_RECOVER_DELAY && (c->rec_pitch > 0.0f || c->rec_yaw != 0.0f)) {
        const float rate = d ? d->recover_dps : 10.0f;
        const float rp = c->rec_pitch < rate * dt ? c->rec_pitch : rate * dt;
        *pitch -= rp;
        c->rec_pitch -= rp;
        const float ry = fabsf(c->rec_yaw) < rate * 0.5f * dt ? c->rec_yaw : (c->rec_yaw > 0.0f ? 1.0f : -1.0f) * rate * 0.5f * dt;
        *yaw -= ry;
        c->rec_yaw -= ry;
    }
    if (c->since_shot > BURST_RESET_S) c->burst = 0;
    const float want = (c->scoped && d) ? 1.0f : 0.0f;    /* ease the sight in and out */
    const float st = dt / SCOPE_IN_S;
    c->scope_k = c->scope_k < want ? (c->scope_k + st > want ? want : c->scope_k + st)
                                   : (c->scope_k - st < want ? want : c->scope_k - st);
    if (!d) { c->scoped = 0; return; }

    if (in->scope_pressed && in->can_fire) {
        c->scoped ^= 1;
        if (c->scoped && c->reloading) c->scoped = 0;     /* not while reloading */
    }
    if (!in->can_fire) c->scoped = 0;
    if (c->reloading) {
        c->reload_t -= dt;
        if (c->reload_t <= 0.0f) {
            const int ammo = k_items[witem].ammo;
            int n = d->mag - v->mag[s];
            if (n > v->count[ammo]) n = v->count[ammo];
            v->mag[s] = (uint8_t)(v->mag[s] + n);
            v->count[ammo] = (uint16_t)(v->count[ammo] - n);
            c->reloading = 0;
        }
        return;
    }
    if (in->reload_pressed && in->can_fire) { start_reload(c, v, s, d); return; }
    const int trigger = d->mode == WM_AUTO ? in->fire_held : in->fire_pressed;
    if (!trigger || !in->can_fire || c->cooldown > 0.0f) return;
    if (!v->mag[s]) {                                     /* empty: reload if there is ammo */
        start_reload(c, v, s, d);
        return;
    }
    /* Fire. */
    v->mag[s]--;
    c->cooldown += 60.0f / d->rpm;
    if (c->cooldown < 0.0f) c->cooldown = 0.0f;
    WeaponInput si = *in;
    out->fired = d->pellets;
    out->spread_deg = weapon_spread(c, v, &si);
    c->bloom += d->spread_hip * BLOOM_PER_SHOT;
    if (c->bloom > d->spread_hip * BLOOM_MAX) c->bloom = d->spread_hip * BLOOM_MAX;
    const float grow = 1.0f + d->climb * (float)(c->burst < 12 ? c->burst : 12);
    float k = d->kick * grow * (1.0f + 0.12f * weapon_rand(c));
    if (in->crouched) k *= RECOIL_CROUCH_MUL;
    const float side = d->side * weapon_rand(c) + d->drift * (c->burst < 8 ? (float)c->burst / 8.0f : 1.0f);
    out->kick_pitch = k;
    out->kick_yaw = side;
    c->rec_pitch += k * d->recover;
    c->rec_yaw += side * d->recover;
    c->punch = d->punch;
    c->since_shot = 0.0f;
    if (c->burst < 255) c->burst++;
    c->shots++;
}

#if SR_DEV_TOOLS
#include "platform/log.h"

static int wexpect(int ok, const char *what)
{
    LOGI("weapons selftest  %-48s -> %s", what, ok ? "PASS" : "FAIL");
    return !ok;
}

int weapons_selftest(void)
{
    int f = 0;
    Inventory v;
    WeaponCtl c;
    WeaponInput in;
    ShotOut so;
    float pitch = 0.0f, yaw = 0.0f;
    inv_reset(&v);
    memset(&c, 0, sizeof c);
    weapon_reset(&c);
    memset(&in, 0, sizeof in);
    v.weapon[0] = ITEM_RIFLE; v.active = 0; v.mag[0] = 30; v.count[ITEM_AMMO_MEDIUM] = 45;
    in.can_fire = 1;
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < 60; ++i) weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);   /* draw time */
    in.fire_held = 1;
    int shots = 0;
    float p0 = pitch;
    for (int i = 0; i < 60; ++i) { weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so); if (so.fired) { ++shots; pitch += so.kick_pitch; } }
    f += wexpect(shots >= 9 && shots <= 11, "RAPTOR full auto: about 10 shots in 1 s (600 rpm)");
    f += wexpect(pitch - p0 > 5.0f, "recoil climbs during the burst");
    const float p1 = pitch;
    in.fire_held = 0;
    for (int i = 0; i < 90; ++i) weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    f += wexpect(pitch < p1 - 1.0f && pitch > p0, "part of the climb recovers after the burst");
    in.reload_pressed = 1;
    weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    in.reload_pressed = 0;
    for (int i = 0; i < 200; ++i) weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    f += wexpect(v.mag[0] == 30 && v.count[ITEM_AMMO_MEDIUM] == 45 - shots, "reload fills the magazine from the bag");
    /* semi: one shot per press */
    v.weapon[0] = ITEM_PISTOL; v.mag[0] = 15;
    for (int i = 0; i < 60; ++i) weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    in.fire_held = 1;
    shots = 0;
    for (int i = 0; i < 60; ++i) { in.fire_pressed = i == 0; weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so); shots += so.fired != 0; }
    f += wexpect(shots == 1, "VIPER 9 semi-auto: one shot per press");
    in.fire_held = 0; in.fire_pressed = 0;
    in.scope_pressed = 1;
    weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    in.scope_pressed = 0;
    for (int i = 0; i < 30; ++i) weapon_step(&c, &v, &in, dt, &pitch, &yaw, &so);
    f += wexpect(c.scoped && c.scope_k > 0.99f, "SCOPE raises the sight");
    f += wexpect(weapon_scope_fov(ITEM_RIFLE, ITEM_SCOPE_4X) < weapon_scope_fov(ITEM_RIFLE, ITEM_SCOPE_2X) &&
                 weapon_scope_fov(ITEM_RIFLE, ITEM_SCOPE_2X) < weapon_scope_fov(ITEM_RIFLE, 0), "4x < 2x < iron sight FOV");
    LOGI("weapons selftest: %d failure(s)", f);
    return f;
}
#else
int weapons_selftest(void) { return 0; }
#endif
