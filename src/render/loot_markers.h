/*
 * Survive Royale - loot on the ground (M16). Loot does not move, so all items
 * are built ONCE per change (match roll, pickup) into one static VBO of float
 * world positions, sorted into LOOT_CELLS x LOOT_CELLS map cells. Each frame
 * draws the cells within LOOT_DRAW_DIST_M of the camera (adjacent cells merge
 * into one range) with the terrain's world program: no per-frame vertex work.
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
#define LOOT_CELLS        8              /* 125 m cells */

typedef struct LootGL {
    int      ready;
    GLuint   vbo, ibo;
    int      built;                      /* VBO matches loot version below */
    uint32_t version;
    uint16_t cell_first[LOOT_CELLS * LOOT_CELLS], cell_count[LOOT_CELLS * LOOT_CELLS];   /* in boxes */
    uint16_t item_box[GAME_MAX_LOOT];    /* first box of each item in the VBO */
    uint8_t  item_nbox[GAME_MAX_LOOT];
    uint32_t take_seen;                  /* pickups already hidden */
    int      last_drawn;                 /* boxes drawn last frame */
    int      last_ranges;
} LootGL;

int  loot_gl_init(LootGL *g);
void loot_gl_lost(LootGL *g);
void loot_gl_shutdown(LootGL *g);

void loot_render(LootGL *g, const TerrainGL *t, const LootState *l, const Mat4 *vp, const float cam[3],
                 RenderCounters *rc);

#endif /* SR_LOOT_MARKERS_H */
