/* Survive Royale - item table and loot roll (see items.h). */
#include "game/items.h"

#include "config.h"
#include "mapfile.h"

/*                                   name             kind       lvl ammo              stack min max weight */
const ItemDef k_items[ITEM_COUNT] = {
    [ITEM_NONE]        = { "",               IK_NONE,   0, 0,                 0,   0,  0,  0.0f },
    [ITEM_PISTOL]         = { "Viper 9 pistol",          IK_WEAPON, 0, ITEM_AMMO_LIGHT,  1, 1, 1, 0.0f },
    [ITEM_REVOLVER]       = { "Cobra revolver",          IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_SMG]            = { "Hornet SMG",              IK_WEAPON, 0, ITEM_AMMO_LIGHT,  1, 1, 1, 0.0f },
    [ITEM_MACHINE_PISTOL] = { "Mamba machine pistol",    IK_WEAPON, 0, ITEM_AMMO_LIGHT,  1, 1, 1, 0.0f },
    [ITEM_RIFLE]          = { "Raptor assault rifle",    IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_BULLPUP]        = { "Falcon bullpup rifle",    IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_DMR]            = { "Hawk marksman rifle",     IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_LMG]            = { "Grizzly machine gun",     IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_SHOTGUN]        = { "Bulldog pump shotgun",    IK_WEAPON, 0, ITEM_AMMO_SHELL,  1, 1, 1, 0.0f },
    [ITEM_DOUBLE_BARREL]  = { "Jackal double-barrel",    IK_WEAPON, 0, ITEM_AMMO_SHELL,  1, 1, 1, 0.0f },
    [ITEM_SNIPER]         = { "Longbow sniper rifle",    IK_WEAPON, 0, ITEM_AMMO_MEDIUM, 1, 1, 1, 0.0f },
    [ITEM_AMMO_LIGHT]  = { "Light ammo",     IK_AMMO,   0, 0,                 30,  30, 30, 0.4f },
    [ITEM_AMMO_MEDIUM] = { "Medium ammo",    IK_AMMO,   0, 0,                 30,  30, 30, 0.5f },
    [ITEM_AMMO_SHELL]  = { "Shells",         IK_AMMO,   0, 0,                 10,  5,  10, 1.0f },
    [ITEM_HELMET1]     = { "Helmet L1",      IK_HELMET, 1, 0,                 1,   1,  1,  0.0f },
    [ITEM_HELMET2]     = { "Helmet L2",      IK_HELMET, 2, 0,                 1,   1,  1,  0.0f },
    [ITEM_HELMET3]     = { "Helmet L3",      IK_HELMET, 3, 0,                 1,   1,  1,  0.0f },
    [ITEM_VEST1]       = { "Vest L1",        IK_VEST,   1, 0,                 1,   1,  1,  0.0f },
    [ITEM_VEST2]       = { "Vest L2",        IK_VEST,   2, 0,                 1,   1,  1,  0.0f },
    [ITEM_VEST3]       = { "Vest L3",        IK_VEST,   3, 0,                 1,   1,  1,  0.0f },
    [ITEM_PACK1]       = { "Backpack L1",    IK_PACK,   1, 0,                 1,   1,  1,  0.0f },
    [ITEM_PACK2]       = { "Backpack L2",    IK_PACK,   2, 0,                 1,   1,  1,  0.0f },
    [ITEM_PACK3]       = { "Backpack L3",    IK_PACK,   3, 0,                 1,   1,  1,  0.0f },
    [ITEM_BANDAGE]     = { "Bandage",        IK_MED,    0, 0,                 20,  3,  5,  2.0f },
    [ITEM_FIRSTAID]    = { "First-aid kit",  IK_MED,    0, 0,                 5,   1,  1,  10.0f },
    [ITEM_HEALTHSHOT]  = { "Health shot",    IK_MED,    0, 0,                 5,   1,  1,  6.0f },
    [ITEM_SCOPE_RD]    = { "Red dot sight",  IK_SCOPE,  1, 0,                 5,   1,  1,  1.0f },
    [ITEM_SCOPE_2X]    = { "2x scope",       IK_SCOPE,  2, 0,                 5,   1,  1,  1.0f },
    [ITEM_SCOPE_4X]    = { "4x scope",       IK_SCOPE,  3, 0,                 5,   1,  1,  1.0f },
    [ITEM_ELECTROLYTE] = { "Electrolyte drink", IK_MED, 0, 0,                 10,  1,  2,  4.0f },
    [ITEM_KNIFE]       = { "Knife",          IK_MELEE,  0, 0,                 1,   1,  1,  0.0f },
};

const uint8_t k_med_items[MED_KINDS] = { ITEM_BANDAGE, ITEM_FIRSTAID, ITEM_ELECTROLYTE, ITEM_HEALTHSHOT };

const char *item_label(int item)
{
    static const char *const k_label[ITEM_COUNT] = {
        "", "VIPER 9", "COBRA", "HORNET", "MAMBA", "RAPTOR", "FALCON", "HAWK", "GRIZZLY", "BULLDOG", "JACKAL", "LONGBOW",
        "LIGHT AMMO", "MEDIUM AMMO", "SHELLS",
        "HELMET L1", "HELMET L2", "HELMET L3", "VEST L1", "VEST L2", "VEST L3",
        "BACKPACK L1", "BACKPACK L2", "BACKPACK L3",
        "BANDAGE", "FIRST AID", "HEALTH SHOT",
        "RED DOT", "2X SCOPE", "4X SCOPE", "ELECTROLYTE", "KNIFE",
    };
    return item > 0 && item < ITEM_COUNT ? k_label[item] : "";
}

static uint32_t next(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return x;
}

/* Weighted pick: w[] sums to 100. */
static int pick(uint32_t *rng, const uint8_t *w, int n)
{
    int r = (int)(next(rng) % 100u);
    for (int i = 0; i < n; ++i) {
        if (r < w[i]) return i;
        r -= w[i];
    }
    return n - 1;
}

int item_roll(uint32_t *rng, int tier, int cat, uint8_t *count)
{
    const int t = tier < 1 ? 0 : (tier > 3 ? 2 : tier - 1);
    if (cat == MAP_LOOT_CAT_ANY) {                        /* weapon 30, ammo 25, armour 25, med 20 */
        static const uint8_t w[4] = { 30, 25, 25, 20 };
        static const int c[4] = { MAP_LOOT_CAT_WEAPON, MAP_LOOT_CAT_AMMO, MAP_LOOT_CAT_ARMOUR, MAP_LOOT_CAT_MED };
        cat = c[pick(rng, w, 4)];
    }
    int item = ITEM_BANDAGE;
    switch (cat) {
    case MAP_LOOT_CAT_WEAPON: {
        /*                 VIPER COBRA HORNET MAMBA RAPTOR FALCON HAWK GRIZZLY BULLDOG JACKAL LONGBOW */
        static const uint8_t w[3][ITEM_WEAPON_COUNT] = {
            { 20, 10, 15, 15,  5,  0,  0,  0, 15, 20,  0 },     /* tier 1: sidearms, SMGs, shotguns */
            {  5,  5, 15, 10, 20, 15,  5,  5, 10, 10,  0 },     /* tier 2: rifles appear */
            {  0,  0,  5,  5, 20, 15, 15, 10,  5,  0, 25 },     /* tier 3: marksman, machine gun, sniper */
        };
        item = ITEM_WEAPON_FIRST + pick(rng, w[t], ITEM_WEAPON_COUNT);
        if ((int)(next(rng) % 100u) < LOOT_KNIFE_PCT) { item = ITEM_KNIFE; break; }   /* user: melee */
        if ((int)(next(rng) % 100u) < LOOT_SCOPE_PCT) {   /* M22: some weapon spots hold a sight instead */
            static const uint8_t ws[3][3] = { { 75, 25, 0 }, { 45, 40, 15 }, { 25, 40, 35 } };   /* red dot, 2x, 4x */
            item = ITEM_SCOPE_RD + pick(rng, ws[t], 3);
        }
        break;
    }
    case MAP_LOOT_CAT_ARMOUR: {                           /* helmet / vest / backpack, level by tier */
        static const uint8_t wl[3][3] = { { 75, 25, 0 }, { 35, 55, 10 }, { 0, 50, 50 } };
        const int kind = (int)(next(rng) % 3u), lv = pick(rng, wl[t], 3);
        item = (kind == 0 ? ITEM_HELMET1 : (kind == 1 ? ITEM_VEST1 : ITEM_PACK1)) + lv;
        break;
    }
    case MAP_LOOT_CAT_MED: {                              /* bandage, first-aid kit, health shot, electrolyte */
        static const uint8_t w[3][4] = { { 50, 25, 5, 20 }, { 40, 30, 10, 20 }, { 25, 35, 20, 20 } };
        static const uint8_t m[4] = { ITEM_BANDAGE, ITEM_FIRSTAID, ITEM_HEALTHSHOT, ITEM_ELECTROLYTE };
        item = m[pick(rng, w[t], 4)];
        break;
    }
    default: {                                            /* ammo: light, medium, shells */
        static const uint8_t w[3] = { 40, 45, 15 };
        item = ITEM_AMMO_LIGHT + pick(rng, w, 3);
        break;
    }
    }
    const ItemDef *d = &k_items[item];
    *count = (uint8_t)(d->spawn_min + (d->spawn_max > d->spawn_min ? next(rng) % (uint32_t)(d->spawn_max - d->spawn_min + 1) : 0));
    return item;
}
