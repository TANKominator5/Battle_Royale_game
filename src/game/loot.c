/* Survive Royale - loot for one match (see loot.h). */
#include "game/loot.h"

#include <math.h>
#include <string.h>

void loot_spawn(LootState *l, const World *w, uint32_t match_seed)
{
    const uint32_t ver = l->version;
    memset(l, 0, sizeof *l);
    l->version = ver + 1;
    l->seed = match_seed;
    for (int i = 0; i < w->nloot && l->n < GAME_MAX_LOOT; ++i) {
        const MapLoot *p = &w->loot[i];
        /* Independent stream per point: the roll of one spot never shifts another. */
        uint32_t rng = match_seed ^ ((uint32_t)i * 0x9E3779B9u) ^ 0xA5A5F00Du;
        for (int k = 0; k < 3; ++k) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; }
        uint8_t count = 1;
        const int item = item_roll(&rng, p->tier, p->cat, &count);
        LootItem *it = &l->items[l->n++];
        it->x = p->x; it->y = p->y; it->z = p->z;
        it->yaw_deg = (float)(rng % 360u);
        it->item = (uint8_t)item;
        it->count = count;
        it->spot = (uint8_t)i;
        it->flags = 0;
        it->rounds = 0;                                  /* guns are found empty (M22) */
        it->scope = 0;
        l->per_kind[k_items[item].kind]++;
        /* A weapon comes with one stack of its ammo lying next to it. */
        if (k_items[item].kind == IK_WEAPON && l->n < GAME_MAX_LOOT) {
            const float a = it->yaw_deg * 0.017453293f;
            LootItem *am = &l->items[l->n++];
            *am = *it;
            am->x = it->x - sinf(a) * 0.20f;                 /* beside the weapon, not along it */
            am->z = it->z + cosf(a) * 0.20f;
            am->item = k_items[item].ammo;
            am->count = k_items[am->item].spawn_max;
            am->yaw_deg = it->yaw_deg + 90.0f;
            l->per_kind[IK_AMMO]++;
        }
    }
}
