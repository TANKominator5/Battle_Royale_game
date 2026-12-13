/*
 * Survive Royale - loot on the ground (M16, cells M31). Loot does not move:
 * each 40 m map cell keeps a static VBO of its items (float world positions):
 * the full models, then one plain box per item. A cell is rebuilt only when
 * items are added to it (a drop), within a per-frame time budget; a pickup
 * just collapses that item's boxes. Each frame draws the cells within
 * LOOT_DRAW_DIST_M with the terrain's world program: the full models for
 * cells within LOOT_DETAIL_M, the plain boxes beyond (an item is a few pixels).
 * Shapes: 1-2 coloured boxes per item (long dark weapons, small ammo boxes,
 * level-coloured armour, white meds), scaled by LOOT_MARKER_SCALE.
 */
#ifndef SR_LOOT_MARKERS_H
#define SR_LOOT_MARKERS_H

#include <GLES2/gl2.h>

#include "core/mat4.h"
#include "game/loot.h"
#include "render/gl_util.h"
#include "render/terrain.h"

#define LOOT_DRAW_DIST_M  60.0f
#define LOOT_DETAIL_M     10.0f          /* M31: items this close (in cells this close) draw the full models; the rest one box each */
#define LOOT_DETAIL_MAX   12             /* at most this many full models per near cell */
#define LOOT_CELLS        25             /* 40 m cells, one VBO each (M31) */
#define LOOT_REBUILD_NS   700000         /* M31: per-frame time for rebuilding changed cells */

typedef struct LootGL {
    int      ready;
    GLuint   ibo;
    GLuint   vbo[LOOT_CELLS * LOOT_CELLS];          /* per cell: [detailed boxes][one box per item] */
    uint16_t nd[LOOT_CELLS * LOOT_CELLS], ns[LOOT_CELLS * LOOT_CELLS];   /* boxes of each part */
    uint8_t  dirty[LOOT_CELLS * LOOT_CELLS];
    int      built;                      /* cells laid out for this loot roll (seed) */
    uint32_t seed, version;
    int      built_n;                    /* items already assigned to cells */
    uint16_t item_box[GAME_MAX_LOOT];    /* each item's first detailed box and its simple box, in its cell */
    uint16_t item_sbox[GAME_MAX_LOOT];
    uint8_t  item_nbox[GAME_MAX_LOOT];
    uint32_t take_seen;                  /* pickups already hidden */
    uint32_t crate_seen;                 /* LootState.crate_seq drawn (user after milestone 3) */
    int      last_drawn;                 /* boxes drawn last frame */
    int      last_ranges;                /* draws */
    int      last_rebuilt;               /* cells rebuilt last frame */
} LootGL;

int  loot_gl_init(LootGL *g);
void loot_gl_lost(LootGL *g);
void loot_gl_shutdown(LootGL *g);

/* detail: full models per near cell (LOOT_DETAIL_MAX; fewer in heavy views); 0 = plain boxes only (from the air, M31). */
void loot_render(LootGL *g, const TerrainGL *t, const LootState *l, const Mat4 *vp, const float cam[3], int detail,
                 RenderCounters *rc);

#endif /* SR_LOOT_MARKERS_H */
