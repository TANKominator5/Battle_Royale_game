/* Survive Royale - loot for one match (see loot.h). */
#include "game/loot.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "game/weapons.h"
#include "world/collide.h"

void loot_spawn(LootState *l, const World *w, uint32_t match_seed)
{
    const uint32_t ver = l->version;
    memset(l, 0, sizeof *l);
    l->version = ver + 1;
    l->seed = match_seed;
    /* Each baked point holds a small cluster (user after M25: loot was scarce): 2 items, 3 at
     * tier 2-3, sometimes one more, laid out at fixed spots round the point (the point itself
     * first); an offset that would sit in a wall falls back to the point. */
    static const float k_off[LOOT_PER_POINT_MAX][2] = { { 0.0f, 0.0f }, { 0.55f, 0.0f }, { -0.55f, 0.1f }, { 0.05f, 0.6f } };
    for (int i = 0; i < w->nloot && l->n < GAME_MAX_LOOT - 2; ++i) {
        const MapLoot *p = &w->loot[i];
        /* Independent stream per point: the roll of one spot never shifts another. */
        uint32_t rng = match_seed ^ ((uint32_t)i * 0x9E3779B9u) ^ 0xA5A5F00Du;
        for (int k = 0; k < 3; ++k) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; }
        int items = LOOT_PER_POINT + (p->tier >= 2 ? 1 : 0) + ((rng >> 9) % 100u < LOOT_EXTRA_PCT ? 1 : 0);
        if (items > LOOT_PER_POINT_MAX) items = LOOT_PER_POINT_MAX;
        const float spin = (float)(rng % 360u) * 0.017453293f, cs = cosf(spin), sn = sinf(spin);
        for (int j = 0; j < items && l->n < GAME_MAX_LOOT - 2; ++j) {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            uint8_t count = 1;
            const int item = item_roll(&rng, p->tier, j == 0 ? p->cat : MAP_LOOT_CAT_ANY, &count);
            float x = p->x + k_off[j][0] * cs - k_off[j][1] * sn, z = p->z + k_off[j][0] * sn + k_off[j][1] * cs;
            if (j) {
                float cx = x, cz = z;
                if (collide_resolve(w, &cx, &cz, p->y + 0.1f, 1.0f, 0.22f)) { x = p->x; z = p->z; }
            }
            LootItem *it = &l->items[l->n++];
            it->x = x; it->y = p->y; it->z = z;
            it->yaw_deg = (float)(rng % 360u);
            it->item = (uint8_t)item;
            it->count = count;
            it->spot = (uint8_t)i;
            it->flags = 0;
            it->rounds = item_weapon_index(item) >= 0 ? k_weapons[item_weapon_index(item)].mag : 0;   /* found loaded (user) */
            it->scope = 0;
            l->per_kind[k_items[item].kind]++;
            /* A weapon comes with one stack of its ammo lying next to it. */
            if (k_items[item].kind == IK_WEAPON && l->n < GAME_MAX_LOOT) {
                const float an = it->yaw_deg * 0.017453293f;
                LootItem *am = &l->items[l->n++];
                *am = *it;
                am->x = it->x - sinf(an) * 0.20f;
                am->z = it->z + cosf(an) * 0.20f;
                am->item = k_items[item].ammo;
                am->count = k_items[am->item].spawn_max;
                am->yaw_deg = it->yaw_deg + 90.0f;
                l->per_kind[IK_AMMO]++;
            }
        }
    }
}

int loot_crate_new(LootState *l, const float pos[3], float yaw_deg)
{
    int c = -1;
    for (int i = 0; i < l->ncrates; ++i) if (!l->crates[i].items) { c = i; break; }     /* an emptied one */
    if (c < 0) {
        if (l->ncrates >= LOOT_MAX_CRATES) return -1;
        c = l->ncrates++;
    }
    LootCrate *k = &l->crates[c];
    k->x = pos[0]; k->y = pos[1]; k->z = pos[2]; k->yaw_deg = yaw_deg;
    k->items = 0;
    return c;
}

int loot_crate_nearest(const LootState *l, float x, float y, float z, float reach)
{
    int best = -1;
    float bd = reach * reach;
    for (int i = 0; i < l->ncrates; ++i) {
        const LootCrate *k = &l->crates[i];
        if (!k->items || k->y < y - 0.6f || k->y > y + 1.2f) continue;
        const float dx = k->x - x, dz = k->z - z, d2 = dx * dx + dz * dz;
        if (d2 < bd) { bd = d2; best = i; }
    }
    return best;
}

int loot_crate_items(const LootState *l, int c, int *out, int cap)
{
    int n = 0;
    for (int i = 0; i < l->n && n < cap; ++i)
        if (l->items[i].crate == c + 1 && !(l->items[i].flags & LOOT_TAKEN)) out[n++] = i;
    return n;
}
