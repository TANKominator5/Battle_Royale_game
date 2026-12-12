/*
 * Survive Royale - loot on the ground for one match (M16). Every baked loot
 * point gets an item rolled from a per-match seed; a weapon also drops one
 * stack of its ammo beside it. Fixed pool, no allocation.
 */
#ifndef SR_LOOT_H
#define SR_LOOT_H

#include <stdint.h>

#include "game/items.h"
#include "world/map.h"

#define GAME_MAX_LOOT   1280        /* items per match: 2-4 per baked point (240) + ammo (~950) + drops (milestone 3) */
#define LOOT_TAKEN      1u
#define LOOT_TAKE_Q     16          /* recent pickups the renderer hides without a rebuild */
#define LOOT_MAX_CRATES 32          /* death crates per match (user after milestone 3) */

typedef struct LootItem {
    float   x, y, z;            /* resting point, metres */
    float   yaw_deg;            /* how it lies on the floor */
    uint8_t item, count, flags, spot;
    uint8_t rounds, scope;      /* weapons (M22): rounds in the magazine, fitted sight (ITEM_SCOPE_* or 0) */
    uint8_t crate;              /* in death crate crate - 1 (0 = lying on the ground) */
} LootItem;

/* A death crate (user after milestone 3): what a soldier carried, in one box where it fell. */
typedef struct LootCrate {
    float    x, y, z, yaw_deg;
    uint16_t items;             /* items still in it (0 = gone) */
} LootCrate;

typedef struct LootState {
    int      n;
    uint32_t seed;
    uint32_t version;           /* bumped when items are added (the renderer rebuilds its buffer) */
    uint32_t take_seq;          /* pickups so far; the last LOOT_TAKE_Q indices are in take_q */
    uint16_t take_q[LOOT_TAKE_Q];
    int      per_kind[IK_MELEE + 1];
    uint8_t  drop_crate;        /* drops go into this crate (crate + 1) while a soldier's gear is dropped */
    uint32_t crate_seq;         /* bumped when a crate gains or loses an item (the renderer redraws crates) */
    int      ncrates;
    LootCrate crates[LOOT_MAX_CRATES];
    LootItem items[GAME_MAX_LOOT];
} LootState;

void loot_spawn(LootState *l, const World *w, uint32_t match_seed);

/* A new death crate at pos (-1 if the pool is full: the gear then drops on the ground). */
int  loot_crate_new(LootState *l, const float pos[3], float yaw_deg);
/* The nearest crate with items within reach on this floor, or -1. */
int  loot_crate_nearest(const LootState *l, float x, float y, float z, float reach);
/* Item indices still in crate c (up to cap). */
int  loot_crate_items(const LootState *l, int c, int *out, int cap);

#endif /* SR_LOOT_H */
