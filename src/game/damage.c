/* Survive Royale - damage, armour, healing (see damage.h). */
#include "game/damage.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "game/weapons.h"

void health_reset(Health *h)
{
    memset(h, 0, sizeof *h);
    h->hp = 100.0f;
}

int armour_max(int item)
{
    switch (item) {
    case ITEM_HELMET1: return 80;  case ITEM_HELMET2: return 150; case ITEM_HELMET3: return 230;
    case ITEM_VEST1:   return 200; case ITEM_VEST2:   return 220; case ITEM_VEST3:   return 250;
    default:           return 0;
    }
}

static float armour_reduction(int item)
{
    const int lv = item ? k_items[item].level : 0;
    return lv == 1 ? 0.30f : (lv == 2 ? 0.40f : (lv == 3 ? 0.55f : 0.0f));
}

int soldier_ray(const float o[3], const float d[3], const float feet[3], float crouch, float max_t, float *t, int *zone)
{
    const float r = SOLDIER_HIT_R, h = SOLDIER_HIT_H - (SOLDIER_HIT_H - SOLDIER_HIT_CROUCH_H) * crouch;
    const float ox = o[0] - feet[0], oz = o[2] - feet[2];
    const float a = d[0] * d[0] + d[2] * d[2];
    float tt = -1.0f;
    if (a > 1e-9f) {
        const float b = ox * d[0] + oz * d[2], c = ox * ox + oz * oz - r * r, disc = b * b - a * c;
        if (disc < 0.0f) return 0;
        const float t0 = (-b - sqrtf(disc)) / a, t1 = (-b + sqrtf(disc)) / a;
        for (int k = 0; k < 2 && tt < 0.0f; ++k) {        /* the first entry inside the height range */
            const float tc = k ? t1 : t0;
            if (tc < 0.0f) continue;
            const float y = o[1] + d[1] * tc - feet[1];
            if (y >= 0.0f && y <= h) tt = tc;
            else if (!k) {                                  /* entering through the top or bottom cap */
                const float yc = y > h ? h : 0.0f;
                if (fabsf(d[1]) > 1e-6f) {
                    const float tcap = (feet[1] + yc - o[1]) / d[1];
                    if (tcap >= tc && tcap <= t1) tt = tcap;
                }
            }
        }
    }
    if (tt < 0.0f || tt > max_t) return 0;
    const float y = (o[1] + d[1] * tt - feet[1]) / h * SOLDIER_HIT_H;   /* as if standing */
    *zone = y > 1.5f ? ZONE_HEAD : (y < 0.9f ? ZONE_LEGS : ZONE_TORSO);
    *t = tt;
    return 1;
}

float damage_base(int w, float dist, int zone)
{
    if (w < 0 || w >= ITEM_WEAPON_COUNT) return 0.0f;
    const WeaponDef *d = &k_weapons[w];
    float fall = 1.0f;
    if (dist > d->range_full) {
        const float k = d->range_zero > d->range_full ? (dist - d->range_full) / (d->range_zero - d->range_full) : 1.0f;
        fall = 1.0f - (1.0f - d->floor) * (k > 1.0f ? 1.0f : k);
    }
    const float z = zone == ZONE_HEAD ? (w == ITEM_SNIPER - ITEM_WEAPON_FIRST ? 2.5f : 2.0f)
                                      : (zone == ZONE_LEGS ? 0.8f : 1.0f);
    return d->dmg * fall * z;
}

float damage_take(Health *h, Inventory *v, float dmg, int zone, float src_bearing)
{
    if (h->hp <= 0.0f || dmg <= 0.0f) return 0.0f;
    uint8_t *item = zone == ZONE_HEAD ? &v->helmet : (zone == ZONE_TORSO ? &v->vest : NULL);
    uint16_t *dur = zone == ZONE_HEAD ? &v->helmet_dur : &v->vest_dur;
    float taken = dmg;
    if (item && *item) {
        taken = dmg * (1.0f - armour_reduction(*item));
        const float left = (float)*dur - dmg;              /* wears by the damage before reduction */
        if (left <= 0.0f) { *item = ITEM_NONE; *dur = 0; }
        else *dur = (uint16_t)left;
    }
    h->hp -= taken;
    if (h->hp < 0.0f) h->hp = 0.0f;
    if (h->med) health_cancel(h);                          /* being hit interrupts healing */
    if (src_bearing > -999.0f) {
        h->hurt_dir[h->hurt_next] = src_bearing;
        h->hurt_t[h->hurt_next] = HURT_SHOW_S;
        h->hurt_next = (h->hurt_next + 1) & 3;
    }
    return taken;
}

static void med_start(Health *h, int m)
{
    h->med = m;
    h->use_t = 0.0f;
    h->use_len = m == ITEM_FIRSTAID ? MED_FIRSTAID_S : (m == ITEM_BANDAGE ? MED_BANDAGE_S : (m == ITEM_ELECTROLYTE ? MED_DRINK_S : MED_SHOT_S));
}

int health_use(Health *h, const Inventory *v)
{
    if (h->med || h->hp <= 0.0f || h->hp >= 100.0f) return 0;
    int m = 0;
    if (h->hp < MED_CAP_SMALL) {
        if (h->hp <= 45.0f && v->count[ITEM_FIRSTAID]) m = ITEM_FIRSTAID;
        else if (v->count[ITEM_BANDAGE]) m = ITEM_BANDAGE;
        else if (v->count[ITEM_FIRSTAID]) m = ITEM_FIRSTAID;
    }
    if (!m && v->count[ITEM_HEALTHSHOT] && h->boost <= 0.0f && h->hp < 70.0f) m = ITEM_HEALTHSHOT;
    if (!m && v->count[ITEM_ELECTROLYTE] && h->boost <= 0.0f) m = ITEM_ELECTROLYTE;
    if (!m && v->count[ITEM_HEALTHSHOT] && h->boost <= 0.0f) m = ITEM_HEALTHSHOT;
    if (!m) return 0;
    med_start(h, m);
    return m;
}

int health_can_use(const Health *h, const Inventory *v, int item)
{
    if (h->med || h->hp <= 0.0f) return 0;
    if (item != ITEM_BANDAGE && item != ITEM_FIRSTAID && item != ITEM_HEALTHSHOT && item != ITEM_ELECTROLYTE) return 0;
    if (!v->count[item]) return 0;
    if (item == ITEM_HEALTHSHOT || item == ITEM_ELECTROLYTE) return h->hp < 100.0f && h->boost <= 0.0f;
    return h->hp < MED_CAP_SMALL;                          /* bandage, first-aid kit */
}

int health_use_item(Health *h, const Inventory *v, int item)
{
    if (!health_can_use(h, v, item)) return 0;
    med_start(h, item);
    return 1;
}

void health_cancel(Health *h) { h->med = 0; h->use_t = 0.0f; }

void health_step(Health *h, Inventory *v, float dt)
{
    for (int i = 0; i < 4; ++i) if (h->hurt_t[i] > 0.0f) h->hurt_t[i] -= dt;
    if (h->hp <= 0.0f) { h->med = 0; h->boost = 0.0f; return; }
    if (h->boost > 0.0f) {                                 /* health shot: +40 over 20 s; electrolyte +25 over 15 s */
        float add = (h->boost_rate > 0.0f ? h->boost_rate : MED_SHOT_HP / MED_SHOT_OVER_S) * dt;
        if (add > h->boost) add = h->boost;
        h->boost -= add;
        h->hp += add;
        if (h->hp > 100.0f) h->hp = 100.0f;
    }
    if (!h->med) return;
    if (!v->count[h->med]) { health_cancel(h); return; }   /* dropped meanwhile */
    h->use_t += dt;
    if (h->use_t < h->use_len) return;
    v->count[h->med]--;
    if (h->med == ITEM_BANDAGE) {
        if (h->hp < MED_CAP_SMALL) h->hp = h->hp + MED_BANDAGE_HP > MED_CAP_SMALL ? MED_CAP_SMALL : h->hp + MED_BANDAGE_HP;
    } else if (h->med == ITEM_FIRSTAID) {
        if (h->hp < MED_CAP_SMALL) h->hp = MED_CAP_SMALL;
    } else if (h->med == ITEM_ELECTROLYTE) {
        h->boost = MED_DRINK_HP;
        h->boost_rate = MED_DRINK_HP / MED_DRINK_OVER_S;
    } else {
        h->boost = MED_SHOT_HP;
        h->boost_rate = MED_SHOT_HP / MED_SHOT_OVER_S;
    }
    health_cancel(h);
}

#if SR_DEV_TOOLS
#include "platform/log.h"

static int dexpect(int ok, const char *what)
{
    LOGI("damage selftest  %-50s -> %s", what, ok ? "PASS" : "FAIL");
    return !ok;
}

int damage_selftest(void)
{
    int f = 0;
    Health h;
    Inventory v;
    health_reset(&h);
    inv_reset(&v);
    const int rifle = ITEM_RIFLE - ITEM_WEAPON_FIRST;
    f += dexpect(fabsf(damage_base(rifle, 30.0f, ZONE_TORSO) - 30.0f) < 0.01f, "RAPTOR 30 at 30 m to the torso");
    f += dexpect(fabsf(damage_base(rifle, 30.0f, ZONE_HEAD) - 60.0f) < 0.01f, "headshot x2");
    f += dexpect(damage_base(rifle, 200.0f, ZONE_TORSO) < 16.0f, "falls off past full range (floor 50%)");
    f += dexpect(damage_base(ITEM_SNIPER - ITEM_WEAPON_FIRST, 100.0f, ZONE_HEAD) == 200.0f, "LONGBOW headshot x2.5");
    v.vest = ITEM_VEST2; v.vest_dur = (uint16_t)armour_max(ITEM_VEST2);
    damage_take(&h, &v, 30.0f, ZONE_TORSO, 90.0f);
    f += dexpect(fabsf(h.hp - 82.0f) < 0.01f && v.vest_dur == 190, "vest L2 takes 40%, wears by 30");
    v.vest_dur = 10;
    damage_take(&h, &v, 30.0f, ZONE_TORSO, -1000.0f);
    f += dexpect(v.vest == ITEM_NONE, "a worn-out vest breaks");
    /* healing */
    health_reset(&h);
    h.hp = 70.0f;
    v.count[ITEM_BANDAGE] = 2;
    health_use(&h, &v);
    for (int i = 0; i < 300; ++i) health_step(&h, &v, 1.0f / 60.0f);
    f += dexpect(fabsf(h.hp - 75.0f) < 0.01f && v.count[ITEM_BANDAGE] == 1, "bandage +10, capped at 75");
    f += dexpect(health_use(&h, &v) == 0, "no bandage at 75 HP");
    h.hp = 30.0f;
    v.count[ITEM_FIRSTAID] = 1;
    f += dexpect(health_use(&h, &v) == ITEM_FIRSTAID, "first-aid kit chosen at low HP");
    for (int i = 0; i < 400; ++i) health_step(&h, &v, 1.0f / 60.0f);
    f += dexpect(fabsf(h.hp - 75.0f) < 0.01f, "first-aid kit -> 75");
    v.count[ITEM_HEALTHSHOT] = 1;
    health_use(&h, &v);
    for (int i = 0; i < 60 * 25; ++i) health_step(&h, &v, 1.0f / 60.0f);
    f += dexpect(fabsf(h.hp - 100.0f) < 0.05f, "health shot +40 over 20 s, cap 100");
    /* the med picker: the player chooses (health_use_item) */
    health_reset(&h);
    inv_reset(&v);
    v.count[ITEM_BANDAGE] = 2; v.count[ITEM_FIRSTAID] = 1; v.count[ITEM_HEALTHSHOT] = 1;
    h.hp = 40.0f;
    f += dexpect(health_use_item(&h, &v, ITEM_BANDAGE) == 1 && h.med == ITEM_BANDAGE, "pick: bandage at 40 HP (kit not forced)");
    f += dexpect(health_use_item(&h, &v, ITEM_FIRSTAID) == 0 && h.med == ITEM_BANDAGE, "pick: nothing else while one is in use");
    for (int i = 0; i < 300; ++i) health_step(&h, &v, 1.0f / 60.0f);
    f += dexpect(fabsf(h.hp - 50.0f) < 0.01f && v.count[ITEM_BANDAGE] == 1 && v.count[ITEM_FIRSTAID] == 1,
                 "pick: the chosen bandage is the one used");
    f += dexpect(health_use_item(&h, &v, ITEM_HEALTHSHOT) == 1, "pick: health shot at 50 HP");
    health_cancel(&h);
    f += dexpect(h.med == 0 && v.count[ITEM_HEALTHSHOT] == 1, "pick: cancel keeps the item");
    h.hp = 75.0f;
    f += dexpect(!health_can_use(&h, &v, ITEM_BANDAGE) && health_use_item(&h, &v, ITEM_BANDAGE) == 0, "pick: no bandage at 75 HP");
    f += dexpect(health_use_item(&h, &v, ITEM_FIRSTAID) == 0, "pick: no first-aid kit at 75 HP");
    h.hp = 74.0f;
    f += dexpect(health_use_item(&h, &v, ITEM_FIRSTAID) == 1, "pick: first-aid kit at 74 HP");
    health_cancel(&h);
    h.hp = 99.0f;
    f += dexpect(health_can_use(&h, &v, ITEM_HEALTHSHOT) && !health_can_use(&h, &v, ITEM_BANDAGE), "pick: at 99 HP only the health shot");
    h.hp = 100.0f;
    f += dexpect(health_use_item(&h, &v, ITEM_HEALTHSHOT) == 0, "pick: no health shot at 100 HP");
    h.hp = 60.0f; h.boost = 10.0f;
    f += dexpect(health_use_item(&h, &v, ITEM_HEALTHSHOT) == 0, "pick: no second health shot while one works");
    h.boost = 0.0f;
    v.count[ITEM_FIRSTAID] = 0;
    f += dexpect(health_use_item(&h, &v, ITEM_FIRSTAID) == 0, "pick: none in the bag");
    v.count[ITEM_RIFLE] = 1;
    f += dexpect(health_use_item(&h, &v, ITEM_RIFLE) == 0 && health_use_item(&h, &v, ITEM_NONE) == 0, "pick: not a med");
    h.hp = 0.0f;
    f += dexpect(health_use_item(&h, &v, ITEM_BANDAGE) == 0, "pick: not when dead");
    /* hit zones */
    const float feet[3] = { 0.0f, 0.0f, 10.0f }, o[3] = { 0.0f, 1.7f, 0.0f }, dz[3] = { 0.0f, 0.0f, 1.0f };
    float t;
    int z;
    f += dexpect(soldier_ray(o, dz, feet, 0.0f, 50.0f, &t, &z) && z == ZONE_HEAD && fabsf(t - (10.0f - SOLDIER_HIT_R)) < 0.01f,
                 "a ray at 1.7 m hits the head");
    const float o2[3] = { 0.0f, 0.5f, 0.0f };
    f += dexpect(soldier_ray(o2, dz, feet, 0.0f, 50.0f, &t, &z) && z == ZONE_LEGS, "a ray at 0.5 m hits the legs");
    f += dexpect(!soldier_ray(o, dz, feet, 1.0f, 50.0f, &t, &z), "over a crouched soldier: miss");
    LOGI("damage selftest: %d failure(s)", f);
    return f;
}
#else
int damage_selftest(void) { return 0; }
#endif
