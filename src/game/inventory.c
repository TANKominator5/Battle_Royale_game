/* Survive Royale - the player's inventory (see inventory.h). */
#include "game/inventory.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "game/damage.h"

void inv_reset(Inventory *v)
{
    memset(v, 0, sizeof *v);
    v->active = INV_NO_SLOT;
}

int inv_level(int item) { return item ? k_items[item].level : 0; }

static LootItem *drop_item(LootState *l, int item, int count, const float pos[3], float yaw_deg, int k);

float inv_weight(const Inventory *v)
{
    float w = 0.0f;
    for (int i = 0; i < ITEM_COUNT; ++i) w += (float)v->count[i] * k_items[i].weight;
    return w;
}

float inv_capacity(const Inventory *v)
{
    static const float k_cap[4] = { INV_CAP_NONE, INV_CAP_L1, INV_CAP_L2, INV_CAP_L3 };
    return k_cap[inv_level(v->pack)] + inv_vest_room(v->vest);
}

float inv_vest_room(int vest_item)
{
    static const float k_room[4] = { 0.0f, INV_VEST_L1, INV_VEST_L2, INV_VEST_L3 };
    return k_room[inv_level(vest_item) & 3];
}

/* A gun leaving the hands (dropped, swapped): its loaded rounds and its sight go back into the bag as far as they
 * fit (user after milestone 3); what does not fit stays with the gun. */
static void unload_into_bag(Inventory *v, int s)
{
    if (!v->weapon[s]) return;
    const int ammo = k_items[v->weapon[s]].ammo;
    if (ammo && v->mag[s]) {
        const int n = inv_room_for(v, ammo, v->mag[s]);
        v->count[ammo] = (uint16_t)(v->count[ammo] + n);
        v->mag[s] = (uint8_t)(v->mag[s] - n);
    }
    if (v->scope[s] && inv_room_for(v, v->scope[s], 1) >= 1) {
        v->count[v->scope[s]]++;
        v->scope[s] = 0;
    }
}

int inv_detach_scope(Inventory *v, LootState *l, int s, const float pos[3], float yaw_deg)
{
    if (s < 0 || s > 1 || !v->weapon[s] || !v->scope[s]) return 0;
    if (inv_room_for(v, v->scope[s], 1) >= 1) v->count[v->scope[s]]++;
    else drop_item(l, v->scope[s], 1, pos, yaw_deg, 1);             /* no room: it goes on the ground */
    v->scope[s] = 0;
    return 1;
}

int inv_room_for(const Inventory *v, int item, int count)
{
    const ItemDef *d = &k_items[item];
    if (d->kind != IK_AMMO && d->kind != IK_MED && d->kind != IK_SCOPE) return count;   /* worn / held: no weight */
    if (d->weight <= 0.0f) return count;
    const int fit = (int)floorf((inv_capacity(v) - inv_weight(v)) / d->weight + 1e-4f);
    return fit < 0 ? 0 : (fit < count ? fit : count);
}

/* Puts an item on the ground at pos (reuses a picked-up slot when the pool is full). */
static LootItem *drop_item(LootState *l, int item, int count, const float pos[3], float yaw_deg, int k)
{
    int slot = -1;
    if (l->n < GAME_MAX_LOOT) slot = l->n++;
    else
        for (int i = 0; i < l->n; ++i) if (l->items[i].flags & LOOT_TAKEN) { slot = i; break; }
    if (slot < 0) return NULL;                                     /* pool exhausted: item is lost */
    LootItem *it = &l->items[slot];
    const float a = (yaw_deg + 90.0f * (float)k) * 0.017453293f;
    it->x = pos[0] + sinf(a) * 0.45f;                              /* a step in front, fanned out */
    it->z = pos[2] - cosf(a) * 0.45f;
    it->y = pos[1];
    it->yaw_deg = yaw_deg + 30.0f * (float)k;
    it->item = (uint8_t)item;
    it->count = (uint8_t)(count > 255 ? 255 : count);
    it->flags = 0;
    it->spot = 0xFF;
    it->rounds = 0;
    it->scope = 0;
    it->crate = l->drop_crate;
    if (it->crate) {                                               /* into the death crate: all at its spot */
        LootCrate *c = &l->crates[it->crate - 1];
        it->x = c->x; it->z = c->z; it->y = c->y;
        c->items++;
        l->crate_seq++;
    }
    l->version++;                                                  /* renderer rebuilds its buffer */
    return it;
}

int inv_scope_fits(int weapon_item, int scope_item)
{
    const int w = item_weapon_index(weapon_item);
    if (w < 0 || scope_item < ITEM_SCOPE_RD || scope_item > ITEM_SCOPE_4X) return 0;
    /* pistols, machine pistol and shotguns: red dot only; SMG: up to 2x; rifles, LMG, marksman, sniper: all */
    static const uint8_t k_max[ITEM_WEAPON_COUNT] = { 1, 1, 2, 1, 3, 3, 3, 3, 1, 1, 3 };
    return scope_item - ITEM_SCOPE_RD + 1 <= k_max[w];
}

/* The best sight in the bag that fits weapon w (4x > 2x > red dot), or 0. */
static int best_bag_scope(const Inventory *v, int w)
{
    for (int s = ITEM_SCOPE_4X; s >= ITEM_SCOPE_RD; --s)
        if (v->count[s] && inv_scope_fits(w, s)) return s;
    return 0;
}

int inv_fit_scope(Inventory *v, int scope_item)
{
    if (v->active == INV_NO_SLOT || !v->count[scope_item]) return 0;
    const int s = v->active;
    if (!inv_scope_fits(v->weapon[s], scope_item)) return 0;
    v->count[scope_item]--;
    if (v->scope[s]) v->count[v->scope[s]]++;                     /* the old one back into the bag */
    v->scope[s] = (uint8_t)scope_item;
    return 1;
}

static void take(LootState *l, int idx)
{
    l->items[idx].flags |= LOOT_TAKEN;
    l->take_q[l->take_seq % LOOT_TAKE_Q] = (uint16_t)idx;         /* renderer hides just this item */
    l->take_seq++;
    if (l->items[idx].crate) {                                     /* out of a death crate */
        LootCrate *c = &l->crates[l->items[idx].crate - 1];
        if (c->items) c->items--;
        l->crate_seq++;
    }
}

PickResult inv_pickup(Inventory *v, LootState *l, int idx, const float pos[3], float yaw_deg)
{
    if (idx < 0 || idx >= l->n || (l->items[idx].flags & LOOT_TAKEN)) return PICK_NONE;
    LootItem *it = &l->items[idx];
    const int item = it->item;
    const ItemDef *d = &k_items[item];
    switch (d->kind) {
    case IK_WEAPON: {
        int s = v->weapon[0] == ITEM_NONE ? 0 : (v->weapon[1] == ITEM_NONE ? 1 : -1);
        const uint8_t rounds = it->rounds, scope = it->scope;
        if (s < 0) {                                               /* both full: swap the one in hand */
            s = v->active != INV_NO_SLOT ? v->active : 0;
            unload_into_bag(v, s);
            take(l, idx);
            LootItem *o = drop_item(l, v->weapon[s], 1, pos, yaw_deg, 0);
            if (o) { o->rounds = v->mag[s]; o->scope = v->scope[s]; }   /* what did not fit in the bag stays with the gun */
        } else {
            take(l, idx);
        }
        v->weapon[s] = (uint8_t)item;
        v->mag[s] = rounds;
        v->scope[s] = scope;
        if (!scope) {                                              /* fit the best sight from the bag */
            const int b = best_bag_scope(v, item);
            if (b) { v->count[b]--; v->scope[s] = (uint8_t)b; }
        }
        if (v->active == INV_NO_SLOT) v->active = (uint8_t)s;     /* empty hands: take it in hand */
        return PICK_ALL;
    }
    case IK_MELEE:                                                 /* one knife: in hand whenever no gun is */
        if (v->melee) return PICK_FULL;
        take(l, idx);
        v->melee = (uint8_t)item;
        return PICK_ALL;
    case IK_SCOPE: {                                               /* onto a gun without one, else into the bag */
        const int a0 = v->active != INV_NO_SLOT ? v->active : 0;
        for (int k = 0; k < 2; ++k) {
            const int s = k ? a0 ^ 1 : a0;
            if (v->weapon[s] && !v->scope[s] && inv_scope_fits(v->weapon[s], item)) {
                take(l, idx);
                v->scope[s] = (uint8_t)item;
                return PICK_ALL;
            }
        }
        if (inv_room_for(v, item, 1) < 1) return PICK_FULL;
        take(l, idx);
        v->count[item]++;
        return PICK_ALL;
    }
    case IK_HELMET: case IK_VEST: case IK_PACK: {
        uint8_t *worn = d->kind == IK_HELMET ? &v->helmet : (d->kind == IK_VEST ? &v->vest : &v->pack);
        uint16_t *dur = d->kind == IK_HELMET ? &v->helmet_dur : (d->kind == IK_VEST ? &v->vest_dur : NULL);
        const int old = *worn;
        const uint16_t old_dur = dur ? *dur : 0;
        const uint8_t new_dur = it->rounds;                       /* armour on the ground: durability (0 = new) */
        take(l, idx);
        *worn = (uint8_t)item;
        if (dur) *dur = (uint16_t)(new_dur ? new_dur : armour_max(item));
        if (old) {
            LootItem *o = drop_item(l, old, 1, pos, yaw_deg, 1);
            if (o && dur) o->rounds = (uint8_t)(old_dur > 255 ? 255 : old_dur);
        }
        return PICK_ALL;
    }
    default: {                                                     /* ammo, meds: as much as fits */
        const int n = inv_room_for(v, item, it->count);
        if (n <= 0) return PICK_FULL;
        v->count[item] = (uint16_t)(v->count[item] + n);
        if (n >= it->count) { take(l, idx); return PICK_ALL; }
        it->count = (uint8_t)(it->count - n);
        return PICK_PART;
    }
    }
}

void inv_drop_weapon(Inventory *v, LootState *l, int s, const float pos[3], float yaw_deg)
{
    if (s < 0 || s > 1 || v->weapon[s] == ITEM_NONE) return;
    unload_into_bag(v, s);
    LootItem *o = drop_item(l, v->weapon[s], 1, pos, yaw_deg, 0);
    if (o) { o->rounds = v->mag[s]; o->scope = v->scope[s]; }       /* what did not fit in the bag stays with the gun */
    v->weapon[s] = ITEM_NONE;
    v->mag[s] = 0;
    v->scope[s] = 0;
    if (v->active == s) v->active = v->weapon[s ^ 1] ? (uint8_t)(s ^ 1) : INV_NO_SLOT;
}

int inv_drop_gear(Inventory *v, LootState *l, int kind, const float pos[3], float yaw_deg)
{
    uint8_t *worn = kind == IK_HELMET ? &v->helmet : (kind == IK_VEST ? &v->vest : (kind == IK_PACK ? &v->pack : NULL));
    if (!worn || !*worn) return 0;
    if (kind == IK_PACK && inv_weight(v) > INV_CAP_NONE + inv_vest_room(v->vest) + 1e-3f) return 0;   /* load would not fit */
    if (kind == IK_VEST && inv_weight(v) > inv_capacity(v) - inv_vest_room(v->vest) + 1e-3f) return 0;
    LootItem *o = drop_item(l, *worn, 1, pos, yaw_deg, 2);
    if (o && kind != IK_PACK) {
        const uint16_t d = kind == IK_HELMET ? v->helmet_dur : v->vest_dur;
        o->rounds = (uint8_t)(d > 255 ? 255 : (d ? d : 1));
    }
    *worn = ITEM_NONE;
    return 1;
}

int inv_drop_stack(Inventory *v, LootState *l, int item, const float pos[3], float yaw_deg)
{
    if (item <= 0 || item >= ITEM_COUNT || !v->count[item]) return 0;
    int k = 3;
    while (v->count[item]) {                                   /* ground stacks hold at most 255 */
        const int n = v->count[item] > 255 ? 255 : v->count[item];
        drop_item(l, item, n, pos, yaw_deg, k++);
        v->count[item] = (uint16_t)(v->count[item] - n);
    }
    return 1;
}

int loot_nearest(const LootState *l, float x, float y, float z, float fx, float fz, float reach)
{
    int best = -1;
    float best_s = 1e9f;
    for (int i = 0; i < l->n; ++i) {
        const LootItem *it = &l->items[i];
        if ((it->flags & LOOT_TAKEN) || it->crate) continue;      /* crate contents: through the crate */
        if (it->y < y - 0.6f || it->y > y + 1.2f) continue;        /* same floor */
        const float dx = it->x - x, dz = it->z - z, d2 = dx * dx + dz * dz;
        if (d2 > reach * reach) continue;
        const float d = sqrtf(d2), front = d > 1e-4f ? (dx * fx + dz * fz) / d : 1.0f;
        const float s = d - 0.6f * front;                          /* in front wins over beside / behind */
        if (s < best_s) { best_s = s; best = i; }
    }
    return best;
}

#if SR_DEV_TOOLS
#include "platform/log.h"

static LootState s_test_loot;

static int put(LootState *l, int item, int count)
{
    LootItem *it = &l->items[l->n];
    memset(it, 0, sizeof *it);
    it->x = 500.0f + (float)l->n * 0.1f; it->z = 500.0f; it->y = 20.0f;
    it->item = (uint8_t)item; it->count = (uint8_t)count;
    return l->n++;
}

static int expect(int ok, const char *what)
{
    LOGI("inventory selftest  %-44s -> %s", what, ok ? "PASS" : "FAIL");
    return !ok;
}

/* M17: pickup rules on a synthetic loot pool (no world needed). */
int inventory_selftest(void)
{
    LootState *l = &s_test_loot;
    memset(l, 0, sizeof *l);
    Inventory v;
    inv_reset(&v);
    const float pos[3] = { 500.0f, 20.0f, 500.0f };
    int f = 0;
    const int a = put(l, ITEM_PISTOL, 1), b = put(l, ITEM_RIFLE, 1), c = put(l, ITEM_SHOTGUN, 1);
    inv_pickup(&v, l, a, pos, 0.0f);
    f += expect(v.weapon[0] == ITEM_PISTOL && v.active == 0, "first weapon goes to slot 1, in hand");
    inv_pickup(&v, l, b, pos, 0.0f);
    f += expect(v.weapon[1] == ITEM_RIFLE && v.active == 0, "second weapon fills slot 2");
    const int n0 = l->n;
    inv_pickup(&v, l, c, pos, 0.0f);
    f += expect(v.weapon[0] == ITEM_SHOTGUN && l->n == n0 + 1 && l->items[n0].item == ITEM_PISTOL,
                "third weapon swaps the one in hand (pistol dropped)");
    const int h1 = put(l, ITEM_HELMET1, 1), h3 = put(l, ITEM_HELMET3, 1);
    inv_pickup(&v, l, h1, pos, 0.0f);
    const int n1 = l->n;
    inv_pickup(&v, l, h3, pos, 0.0f);
    f += expect(v.helmet == ITEM_HELMET3 && l->n == n1 + 1 && l->items[n1].item == ITEM_HELMET1,
                "helmet swap drops the old helmet");
    /* No backpack: 50 units -> 100 light rounds (0.4 each) = 40; then 30 medium (0.5) = 15 > 10 left. */
    int am = put(l, ITEM_AMMO_LIGHT, 100);
    inv_pickup(&v, l, am, pos, 0.0f);
    f += expect(v.count[ITEM_AMMO_LIGHT] == 100 && (l->items[am].flags & LOOT_TAKEN), "100 light rounds fit (40 of 50)");
    am = put(l, ITEM_AMMO_MEDIUM, 30);
    const PickResult r = inv_pickup(&v, l, am, pos, 0.0f);
    f += expect(r == PICK_PART && v.count[ITEM_AMMO_MEDIUM] == 20 && l->items[am].count == 10,
                "30 medium rounds: 20 fit, 10 stay on the floor");
    f += expect(inv_room_for(&v, ITEM_BANDAGE, 1) == 0, "full backpack: no room for a bandage");
    const int pk = put(l, ITEM_PACK2, 1);
    inv_pickup(&v, l, pk, pos, 0.0f);
    f += expect(inv_capacity(&v) == INV_CAP_L2 && inv_room_for(&v, ITEM_BANDAGE, 5) == 5, "backpack L2: capacity 200");
    inv_drop_weapon(&v, l, 0, pos, 0.0f);
    f += expect(v.weapon[0] == ITEM_NONE && v.active == 1, "dropping the weapon in hand switches to the other");
    /* M22: sights and magazines travel with the gun; a sight goes onto a gun without one. */
    {
        Inventory wv;
        inv_reset(&wv);
        const int ri = put(l, ITEM_RIFLE, 1), sci = put(l, ITEM_SCOPE_4X, 1), sgi = put(l, ITEM_SCOPE_2X, 1);
        inv_pickup(&wv, l, ri, pos, 0.0f);
        inv_pickup(&wv, l, sci, pos, 0.0f);
        f += expect(wv.scope[0] == ITEM_SCOPE_4X, "4x scope fits onto the rifle in hand");
        inv_pickup(&wv, l, sgi, pos, 0.0f);
        f += expect(wv.count[ITEM_SCOPE_2X] == 1, "second sight goes into the bag");
        f += expect(inv_fit_scope(&wv, ITEM_SCOPE_2X) && wv.scope[0] == ITEM_SCOPE_2X && wv.count[ITEM_SCOPE_4X] == 1,
                    "FIT swaps the sight on the gun (old one into the bag)");
        f += expect(!inv_scope_fits(ITEM_SHOTGUN, ITEM_SCOPE_4X) && inv_scope_fits(ITEM_SHOTGUN, ITEM_SCOPE_RD),
                    "shotguns take a red dot only");
        wv.mag[0] = 17;
        const int before = l->n, ammo0 = wv.count[ITEM_AMMO_MEDIUM], sc0 = wv.count[ITEM_SCOPE_2X];
        inv_drop_weapon(&wv, l, 0, pos, 0.0f);
        f += expect(l->n == before + 1 && l->items[before].rounds == 0 && l->items[before].scope == 0 &&
                    wv.count[ITEM_AMMO_MEDIUM] == ammo0 + 17 && wv.count[ITEM_SCOPE_2X] == sc0 + 1,
                    "a dropped gun's rounds and sight go into the bag (user)");
    }
    LOGI("inventory selftest: %d failure(s)", f);
    return f;
}
#endif
