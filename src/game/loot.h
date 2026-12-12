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

typedef struct LootItem {
    float   x, y, z;            /* resting point, metres */
    float   yaw_deg;            /* how it lies on the floor */
    uint8_t item, count, flags, spot;
    uint8_t rounds, scope;      /* weapons (M22): rounds in the magazine, fitted sight (ITEM_SCOPE_* or 0) */
} LootItem;

typedef struct LootState {
    int      n;
    uint32_t seed;
    uint32_t version;           /* bumped when items are added (the renderer rebuilds its buffer) */
    uint32_t take_seq;          /* pickups so far; the last LOOT_TAKE_Q indices are in take_q */
    uint16_t take_q[LOOT_TAKE_Q];
    int      per_kind[IK_SCOPE + 1];
    LootItem items[GAME_MAX_LOOT];
} LootState;

void loot_spawn(LootState *l, const World *w, uint32_t match_seed);

#endif /* SR_LOOT_H */
