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

#define GAME_MAX_LOOT   ((int)(MAP_MAX_LOOT * 2u))
#define LOOT_TAKEN      1u

typedef struct LootItem {
    float   x, y, z;            /* resting point, metres */
    float   yaw_deg;            /* how it lies on the floor */
    uint8_t item, count, flags, spot;
} LootItem;

typedef struct LootState {
    int      n;
    uint32_t seed;
    uint32_t version;           /* bumped on every change (the renderer rebuilds its buffer) */
    int      per_kind[IK_MED + 1];
    LootItem items[GAME_MAX_LOOT];
} LootState;

void loot_spawn(LootState *l, const World *w, uint32_t match_seed);

#endif /* SR_LOOT_H */
