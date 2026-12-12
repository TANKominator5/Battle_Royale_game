/*
 * Survive Royale - item table and per-match loot roll (M16, PLAN.md section 7).
 * 31 item types: 11 weapons (own invented names), 3 ammo, helmet / vest /
 * backpack L1-L3, 4 meds (bandage, first-aid kit, health shot, electrolyte drink), 3 sights (red dot, 2x, 4x;
 * M22) and a knife (melee). Pure data + a deterministic roll; no allocation.
 */
#ifndef SR_ITEMS_H
#define SR_ITEMS_H

#include <stdint.h>

typedef enum ItemId {
    ITEM_NONE = 0,
    /* weapons, in shared/weapon_shapes.h order */
    ITEM_PISTOL, ITEM_REVOLVER, ITEM_SMG, ITEM_MACHINE_PISTOL, ITEM_RIFLE, ITEM_BULLPUP, ITEM_DMR, ITEM_LMG,
    ITEM_SHOTGUN, ITEM_DOUBLE_BARREL, ITEM_SNIPER,
    ITEM_AMMO_LIGHT, ITEM_AMMO_MEDIUM, ITEM_AMMO_SHELL,
    ITEM_HELMET1, ITEM_HELMET2, ITEM_HELMET3,
    ITEM_VEST1, ITEM_VEST2, ITEM_VEST3,
    ITEM_PACK1, ITEM_PACK2, ITEM_PACK3,
    ITEM_BANDAGE, ITEM_FIRSTAID, ITEM_HEALTHSHOT,
    ITEM_SCOPE_RD, ITEM_SCOPE_2X, ITEM_SCOPE_4X,         /* M22: sights (user); every gun has iron sights */
    ITEM_ELECTROLYTE,                                    /* user: a drink that tops up the last bit of health */
    ITEM_KNIFE,                                          /* user: melee weapon (fists when nothing is in hand) */
    ITEM_COUNT
} ItemId;

typedef enum ItemKind { IK_NONE = 0, IK_WEAPON, IK_AMMO, IK_HELMET, IK_VEST, IK_PACK, IK_MED, IK_SCOPE, IK_MELEE } ItemKind;

typedef struct ItemDef {
    const char *name;
    uint8_t     kind;          /* ItemKind */
    uint8_t     level;         /* armour / backpack 1..3 */
    uint8_t     ammo;          /* weapons: the ammo item they use */
    uint8_t     stack;         /* max per inventory stack */
    uint8_t     spawn_min, spawn_max;   /* count when found on the ground */
    float       weight;        /* per unit (backpack capacity, M17) */
} ItemDef;

extern const ItemDef k_items[ITEM_COUNT];

#define ITEM_WEAPON_FIRST  ITEM_PISTOL
#define ITEM_WEAPON_COUNT  (ITEM_SNIPER - ITEM_PISTOL + 1)
/* Weapon silhouette / ground-shape index (0..ITEM_WEAPON_COUNT-1), or -1. */
static inline int item_weapon_index(int item)
{
    return item >= ITEM_WEAPON_FIRST && item <= ITEM_SNIPER ? item - ITEM_WEAPON_FIRST : -1;
}

/* The four meds in the order of the med list (bottom to top). */
#define MED_KINDS 4
extern const uint8_t k_med_items[MED_KINDS];

/* Upper-case label for buttons (the UI font), at most 13 characters. */
const char *item_label(int item);

/* Rolls the item for one loot point. rng: per-match state (xorshift32).
 * tier 1..3, cat MAP_LOOT_CAT_*. Returns the item; *count its stack size. */
int item_roll(uint32_t *rng, int tier, int cat, uint8_t *count);

#endif /* SR_ITEMS_H */
