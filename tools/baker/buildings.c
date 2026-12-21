/* Survive Royale baker - buildings (M13b): types, town clusters, farms,
 * meshes, colliders, doors, reachability.
 *
 * Six original building types are declared as data (footprint, storeys, roof,
 * material, openings per wall per storey). Mesh, colliders, door records and
 * walkable floors are all derived from that one description:
 *   0 cottage        6 x 7  1 storey  gable      plaster
 *   1 family house   9 x 8  1 storey  gable      plaster, interior wall with a doorway
 *   2 two-storey     8 x 8  2 storeys gable      plaster, stairs + upper floor
 *   3 flat block    10 x 8  2 storeys flat+parapet concrete, stairs + upper floor
 *   4 barn           8 x 14 1 storey (4.5 m) gable along z, wood, wide opening
 *   5 shed           4 x 5  1 storey (2.6 m) gable, metal
 * Towns: 9..14 buildings lined along the roads inside the town (doors facing
 * the road) and around the square (doors facing the centre). Farms: 5..8 lone
 * farmyards (farmhouse + barn + shed) near roads, away from towns.
 * Doors: hinged leaves (drawn by the game, which opens and closes them); the
 * doorway holds a MAP_COLL_DOOR blocker while the door is closed.
 * Exact ops only (sqrt, + - * /). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

#define W_(f)       { f, 1.0, 1.0, 2.0, OPEN_WINDOW }
#define WH_(f)      { f, 1.2, 2.4, 3.4, OPEN_WINDOW }
#define D_(f)       { f, 1.1, 0.0, 2.1, OPEN_DOOR }
#define DS_(f)      { f, 1.0, 0.0, 2.0, OPEN_DOOR }
#define G_(f, w, h) { f, w, 0.0, h, OPEN_GAP }
#define SL_(f)      { f, 1.2, 1.3, 1.6, OPEN_WINDOW }          /* bunker firing slit */
#define NONE_       { 0, 0, 0, 0, 0 }
#define LW_(f)      { f, 1.8, 0.8, 2.3, OPEN_WINDOW }          /* big picture window (resort) */
#define HW_(f)      { f, 2.0, 4.2, 5.3, OPEN_WINDOW }          /* high window (hangar, warehouse) */
#define FW_(f)      { f, 2.0, 1.2, 3.6, OPEN_WINDOW }          /* tall factory window (5 m storeys) */
#define B_(f)       { f, 1.6, 1.0, 2.4, OPEN_WINDOW }          /* window band (command centre) */
#define GW_(f)      { f, 2.4, 1.0, 2.3, OPEN_WINDOW }          /* guard post: wide window */
#define PS_(f)      { f, 1.6, 0.0, 2.4, OPEN_GAP }             /* passage into a joined building */
#define NOWALL_     { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } }

const BType k_btypes[MAP_HOUSE_TYPES] = {
    { "cottage", 6.0, 7.0, 3.0, 1, ROOF_GABLE_X, MAT_PLASTER, 0, 0.0,
      { { 1, 1, 1, 0 }, { 0, 0, 0, 0 } },
      { { { D_(0.25) }, { W_(0.5) }, { W_(0.5) }, { NONE_ } }, { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    { "family", 9.0, 8.0, 3.0, 1, ROOF_GABLE_X, MAT_PLASTER, 0, 0.5,
      { { 2, 2, 1, 1 }, { 0, 0, 0, 0 } },
      { { { D_(0.28), W_(0.75) }, { W_(0.25), W_(0.75) }, { W_(0.5) }, { W_(0.5) } },
        { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    { "two-storey", 8.0, 8.0, 3.0, 2, ROOF_GABLE_X, MAT_PLASTER, 1, 0.0,
      { { 2, 1, 1, 1 }, { 2, 1, 1, 1 } },
      { { { D_(0.6), W_(0.85) }, { W_(0.5) }, { W_(0.2) }, { W_(0.5) } },
        { { W_(0.3), W_(0.7) }, { W_(0.5) }, { W_(0.17) }, { W_(0.5) } } } },   /* left upper window clear of the stairs */
    { "flat block", 10.0, 8.0, 3.0, 2, ROOF_FLAT, MAT_CONCRETE, 1, 0.0,
      { { 3, 2, 1, 1 }, { 3, 2, 1, 1 } },
      { { { W_(0.15), D_(0.5), W_(0.85) }, { W_(0.3), W_(0.7) }, { W_(0.2) }, { W_(0.5) } },
        { { W_(0.15), W_(0.5), W_(0.85) }, { W_(0.3), W_(0.7) }, { W_(0.17) }, { W_(0.5) } } } },
    { "barn", 8.0, 14.0, 4.5, 1, ROOF_GABLE_Z, MAT_WOOD, 0, 0.0,
      { { 1, 0, 2, 2 }, { 0, 0, 0, 0 } },
      { { { G_(0.5, 3.0, 3.4) }, { NONE_ }, { WH_(0.3), WH_(0.7) }, { WH_(0.3), WH_(0.7) } },
        { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    { "shed", 4.0, 5.0, 2.6, 1, ROOF_GABLE_X, MAT_METAL, 0, 0.0,
      { { 1, 0, 0, 0 }, { 0, 0, 0, 0 } },
      { { { DS_(0.5) }, { NONE_ }, { NONE_ }, { NONE_ } }, { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    { "bunker", 8.0, 6.0, 2.6, 1, ROOF_FLAT, MAT_BUNKER, 0, 0.0,
      { { 1, 2, 1, 1 }, { 0, 0, 0, 0 } },
      { { { G_(0.5, 1.2, 2.0) }, { SL_(0.3), SL_(0.7) }, { SL_(0.5) }, { SL_(0.5) } },
        { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    { "watchtower", 4.0, 5.0, 3.0, 2, ROOF_FLAT, MAT_BUNKER, 1, 0.0,
      { { 1, 0, 0, 0 }, { 1, 1, 1, 1 } },
      { { { D_(0.6) }, { NONE_ }, { NONE_ }, { NONE_ } },
        { { W_(0.5) }, { W_(0.5) }, { W_(0.75) }, { W_(0.5) } } },
      0, 0.0, 0.0, 0.0, 12, 0.0 },
    { "lodge", 14.0, 10.0, 3.2, 2, ROOF_FLAT, MAT_PLASTER, 1, 2.0,
      { { 3, 3, 2, 2 }, { 3, 3, 2, 2 } },
      { { { LW_(0.2), D_(0.5), LW_(0.8) }, { LW_(0.2), LW_(0.5), LW_(0.8) }, { LW_(0.3), LW_(0.7) }, { LW_(0.3), LW_(0.7) } },
        { { LW_(0.2), LW_(0.5), LW_(0.8) }, { LW_(0.2), LW_(0.5), LW_(0.8) }, { LW_(0.3), LW_(0.7) }, { LW_(0.3), LW_(0.7) } } } },
    { "cabin", 5.0, 6.0, 2.8, 1, ROOF_GABLE_X, MAT_WOOD, 0, 0.0,
      { { 1, 1, 1, 1 }, { 0, 0, 0, 0 } },
      { { { D_(0.5) }, { W_(0.5) }, { W_(0.5) }, { W_(0.5) } }, { { NONE_ }, { NONE_ }, { NONE_ }, { NONE_ } } } },
    /* Grand hotel: 36 m, three storeys, flat roof reached up a central grand staircase (two 2 m flights
     * switching back), an arched entrance, and passages on every storey into the wings at both front corners. */
    { "grand hotel", 36.0, 12.0, 3.4, 3, ROOF_FLAT, MAT_PLASTER, 1, 0.0,
      { { 7, 7, 2, 2 }, { 7, 8, 2, 2 }, { 7, 8, 2, 2 } },
      { { { G_(0.111, 1.6, 2.4), LW_(0.28), LW_(0.39), G_(0.5, 2.6, 3.0), LW_(0.61), LW_(0.72), G_(0.889, 1.6, 2.4) },
          { LW_(0.07), LW_(0.2), LW_(0.33), D_(0.5), LW_(0.67), LW_(0.8), LW_(0.93) },
          { LW_(0.3), LW_(0.7) }, { LW_(0.3), LW_(0.7) } },
        { { G_(0.111, 1.6, 2.4), LW_(0.28), LW_(0.39), LW_(0.5), LW_(0.61), LW_(0.72), G_(0.889, 1.6, 2.4) },
          { LW_(0.0625), LW_(0.1875), LW_(0.3125), LW_(0.4375), LW_(0.5625), LW_(0.6875), LW_(0.8125), LW_(0.9375) },
          { LW_(0.3), LW_(0.7) }, { LW_(0.3), LW_(0.7) } },
        { { G_(0.111, 1.6, 2.4), LW_(0.28), LW_(0.39), LW_(0.5), LW_(0.61), LW_(0.72), G_(0.889, 1.6, 2.4) },
          { LW_(0.0625), LW_(0.1875), LW_(0.3125), LW_(0.4375), LW_(0.5625), LW_(0.6875), LW_(0.8125), LW_(0.9375) },
          { LW_(0.3), LW_(0.7) }, { LW_(0.3), LW_(0.7) } } },
      1, -17.75, 2.0, 2.6, 17, 0.28 },    /* stairs along the left wall, not in the middle of the lobby */
    /* Hotel wings: three storeys, joined to the hotel by a passage on every storey (11: on the left wall, 12: right). */
    { "hotel wing L", 14.0, 8.0, 3.4, 3, ROOF_FLAT, MAT_PLASTER, 0, 0.0,
      { { 5, 4, 1, 1 }, { 5, 4, 1, 1 }, { 5, 4, 1, 1 } },
      { { { LW_(0.12), LW_(0.31), D_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { G_(0.5, 1.6, 2.4) }, { D_(0.5) } },
        { { LW_(0.12), LW_(0.31), LW_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { G_(0.5, 1.6, 2.4) }, { LW_(0.5) } },
        { { LW_(0.12), LW_(0.31), LW_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { G_(0.5, 1.6, 2.4) }, { LW_(0.5) } } } },
    { "hotel wing R", 14.0, 8.0, 3.4, 3, ROOF_FLAT, MAT_PLASTER, 0, 0.0,
      { { 5, 4, 1, 1 }, { 5, 4, 1, 1 }, { 5, 4, 1, 1 } },
      { { { LW_(0.12), LW_(0.31), D_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { D_(0.5) }, { G_(0.5, 1.6, 2.4) } },
        { { LW_(0.12), LW_(0.31), LW_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { LW_(0.5) }, { G_(0.5, 1.6, 2.4) } },
        { { LW_(0.12), LW_(0.31), LW_(0.5), LW_(0.69), LW_(0.88) }, { LW_(0.2), LW_(0.4), LW_(0.6), LW_(0.8) }, { LW_(0.5) }, { G_(0.5, 1.6, 2.4) } } } },
    /* ---- Milestone 2 landmarks (proportions from docs/BUILDING_STUDY.md) ---- */
    /* 13 Lighthouse: 6 x 6 m tower, white with a red middle storey, stairs to the roof (lantern + gallery are props). */
    { "lighthouse", 6.0, 6.0, 3.6, 3, ROOF_FLAT, MAT_PLASTER, 1, 0.0,
      { { 1, 1, 1, 1 }, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } },
      { { { D_(0.65) }, { W_(0.5) }, { W_(0.3) }, { W_(0.5) } },
        { { W_(0.6) }, { W_(0.5) }, { W_(0.5) }, { W_(0.5) } },
        { { W_(0.6) }, { W_(0.5) }, { W_(0.5) }, { W_(0.5) } } },
      1, 0.0, 0.0, 0.0, 14, 0.26,
      { 0xEE, 0xEC, 0xE4 }, { 0x4A, 0x4C, 0x4E }, 0, 1, 1, { 0xB8, 0x34, 0x2A } },
    /* 14 Hangar: 16 x 26 m, 7.5 m high, arched metal roof, a 10 m door at the front. */
    { "hangar", 16.0, 26.0, 7.5, 1, ROOF_ARCH_Z, MAT_METAL, 0, 0.0,
      { { 1, 3, 4, 4 }, { 0, 0, 0, 0 } },
      { { { G_(0.5, 10.0, 6.2) }, { HW_(0.2), D_(0.5), HW_(0.8) }, { HW_(0.2), HW_(0.4), HW_(0.6), HW_(0.8) },
          { HW_(0.2), HW_(0.4), HW_(0.6), HW_(0.8) } }, NOWALL_, NOWALL_ },
      0, 0.0, 0.0, 0.0, 0, 0.0,
      { 0x6C, 0x72, 0x5A }, { 0x5C, 0x60, 0x58 }, 0, 0, 0, { 0, 0, 0 } },
    /* 15 Warehouse: 20 x 12 m, 6 m, two roller-door openings, metal walls, gable roof. */
    { "warehouse", 20.0, 12.0, 6.0, 1, ROOF_GABLE_X, MAT_METAL, 0, 0.0,
      { { 3, 3, 1, 1 }, { 0, 0, 0, 0 } },
      { { { G_(0.22, 4.5, 4.4), D_(0.5), G_(0.78, 4.5, 4.4) }, { HW_(0.2), D_(0.5), HW_(0.8) }, { HW_(0.5) }, { HW_(0.5) } },
        NOWALL_, NOWALL_ },
      0, 0.0, 0.0, 0.0, 0, 0.0,
      { 0x8A, 0x98, 0xA0 }, { 0x6A, 0x70, 0x74 }, 0, 0, 0, { 0, 0, 0 } },
    /* 16 Factory hall: 36 x 18 m, two 5 m storeys, brick, loading bays, roof reached by the stairs (sawtooth roof props).
     * The office (17) joins its right wall: a passage at f 0.333 on the ground storey. */
    { "factory hall", 36.0, 18.0, 5.0, 2, ROOF_FLAT, MAT_CONCRETE, 1, 0.0,
      { { 6, 6, 2, 2 }, { 5, 5, 1, 0 }, { 0, 0, 0, 0 } },
      { { { G_(0.22, 5.0, 4.4), FW_(0.36), D_(0.47), FW_(0.6), G_(0.76, 5.0, 4.4), FW_(0.92) },
          { FW_(0.1), D_(0.25), FW_(0.4), FW_(0.6), D_(0.75), FW_(0.9) }, { FW_(0.3), FW_(0.7) }, { PS_(0.333), FW_(0.8) } },
        { { FW_(0.1), FW_(0.3), FW_(0.5), FW_(0.7), FW_(0.9) }, { FW_(0.1), FW_(0.3), FW_(0.5), FW_(0.7), FW_(0.9) },
          { FW_(0.5) }, { NONE_ } },
        NOWALL_ },
      1, -17.75, 2.0, 0.6, 25, 0.28,
      { 0x8A, 0x5C, 0x46 }, { 0x5A, 0x5A, 0x56 }, 1, 1, 0, { 0, 0, 0 } },
    /* 17 Factory office: 12 x 10 m, three storeys, joined to the hall (passage on its left wall). */
    { "factory office", 12.0, 10.0, 3.5, 3, ROOF_FLAT, MAT_CONCRETE, 1, 0.0,
      { { 2, 2, 1, 1 }, { 3, 2, 0, 2 }, { 3, 2, 0, 2 } },
      { { { W_(0.3), D_(0.75) }, { W_(0.3), W_(0.7) }, { PS_(0.4) }, { W_(0.5) } },
        { { W_(0.2), W_(0.5), W_(0.8) }, { W_(0.3), W_(0.7) }, { NONE_ }, { W_(0.3), W_(0.7) } },
        { { W_(0.2), W_(0.5), W_(0.8) }, { W_(0.3), W_(0.7) }, { NONE_ }, { W_(0.3), W_(0.7) } } },
      1, 0.0, 0.0, 0.0, 16, 0.27,
      { 0xB4, 0xB0, 0xA6 }, { 0x56, 0x58, 0x58 }, 1, 1, 0, { 0, 0, 0 } },
    /* 18 Command tower: 14 x 14 m, three storeys, a raised helipad deck on the roof; joined to the hall (19) on its left wall. */
    { "command tower", 14.0, 14.0, 3.6, 3, ROOF_FLAT, MAT_CONCRETE, 1, 0.0,
      { { 5, 3, 1, 2 }, { 5, 3, 1, 2 }, { 5, 3, 2, 2 } },
      { { { B_(0.15), B_(0.32), D_(0.5), B_(0.68), B_(0.85) }, { B_(0.25), B_(0.5), B_(0.75) }, { PS_(0.786) }, { B_(0.3), B_(0.7) } },
        { { B_(0.1), B_(0.3), B_(0.5), B_(0.7), B_(0.9) }, { B_(0.25), B_(0.5), B_(0.75) }, { PS_(0.786) }, { B_(0.3), B_(0.7) } },
        { { B_(0.1), B_(0.3), B_(0.5), B_(0.7), B_(0.9) }, { B_(0.25), B_(0.5), B_(0.75) }, { B_(0.3), B_(0.7) }, { B_(0.3), B_(0.7) } } },
      1, 3.55, 1.6, 0.6, 18, 0.28,
      { 0x96, 0x99, 0x95 }, { 0x52, 0x55, 0x57 }, 1, 1, 0, { 0, 0, 0 } },
    /* 19 Command hall: 30 x 16 m, two storeys, sloped roof panels and a catwalk (props); the tower joins its right wall. */
    { "command hall", 30.0, 16.0, 3.6, 2, ROOF_FLAT, MAT_CONCRETE, 1, 0.0,
      { { 7, 5, 2, 1 }, { 7, 4, 2, 1 }, { 0, 0, 0, 0 } },
      { { { B_(0.1), D_(0.22), B_(0.36), G_(0.5, 3.0, 3.0), B_(0.64), D_(0.78), B_(0.9) },
          { B_(0.12), B_(0.31), D_(0.5), B_(0.69), B_(0.88) }, { B_(0.3), B_(0.7) }, { PS_(0.25) } },
        { { B_(0.07), B_(0.21), B_(0.36), B_(0.5), B_(0.64), B_(0.79), B_(0.93) },
          { B_(0.15), B_(0.38), B_(0.62), B_(0.85) }, { B_(0.3), B_(0.7) }, { PS_(0.25) } },
        NOWALL_ },
      1, -14.75, 1.6, 0.6, 18, 0.28,
      { 0xA6, 0xA7, 0xA1 }, { 0x52, 0x55, 0x57 }, 1, 1, 0, { 0, 0, 0 } },
    /* 20 Barracks: 22 x 8 m, one storey, long row of windows, green roof. */
    { "barracks", 22.0, 8.0, 3.2, 1, ROOF_GABLE_X, MAT_CONCRETE, 0, 0.0,
      { { 7, 6, 1, 1 }, { 0, 0, 0, 0 } },
      { { { W_(0.1), D_(0.22), W_(0.36), W_(0.5), W_(0.64), D_(0.78), W_(0.9) },
          { W_(0.1), W_(0.26), W_(0.42), W_(0.58), W_(0.74), W_(0.9) }, { D_(0.5) }, { W_(0.5) } },
        NOWALL_, NOWALL_ },
      0, 0.0, 0.0, 0.0, 0, 0.0,
      { 0x8C, 0x8F, 0x76 }, { 0x4C, 0x58, 0x42 }, 1, 0, 0, { 0, 0, 0 } },
    /* 21 Guard post: 4 x 4 m, wide windows on three sides. */
    { "guard post", 4.0, 4.0, 3.0, 1, ROOF_FLAT, MAT_CONCRETE, 0, 0.0,
      { { 1, 1, 1, 1 }, { 0, 0, 0, 0 } },
      { { { GW_(0.5) }, { D_(0.5) }, { GW_(0.5) }, { GW_(0.5) } }, NOWALL_, NOWALL_ },
      0, 0.0, 0.0, 0.0, 0, 0.0,
      { 0xD6, 0xD2, 0xC4 }, { 0x4E, 0x50, 0x52 }, 0, 1, 0, { 0, 0, 0 } },
};

/* Town mix: cottage, family, two-storey, flat block, barn, shed (cumulative). */
static const double k_town_mix[MAP_HOUSE_TYPES] = { 0.22, 0.44, 0.64, 0.78, 0.86, 1.00, 1.00, 1.00, 1.00, 1.00,
                                                    1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00,
                                                    1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00, 1.00,
                                                    1.00, 1.00 };   /* no bunkers or landmarks in towns */

static const double k_wall_rgb[5][4][3] = {     /* [material][style] */
    { { 0xBE, 0xB3, 0x9A }, { 0xCB, 0xC4, 0xB2 }, { 0x7C, 0x88, 0x6E }, { 0x86, 0x92, 0x9C } },   /* plaster: beige, cream, sage green, blue-grey */
    { { 0x6B, 0x4E, 0x32 }, { 0x7A, 0x3B, 0x2C }, { 0x5E, 0x5A, 0x52 }, { 0x73, 0x55, 0x38 } },   /* wood */
    { { 0x8A, 0x8E, 0x8C }, { 0x7D, 0x8A, 0x80 }, { 0x9A, 0x8F, 0x80 }, { 0x84, 0x88, 0x90 } },   /* metal */
    { { 0xA5, 0xA2, 0x9A }, { 0x6E, 0x56, 0x46 }, { 0xB4, 0xB0, 0xA6 }, { 0x8C, 0x94, 0x8A } },   /* concrete: grey, dark brown, light, grey-green */
    { { 0x8E, 0x8B, 0x84 }, { 0x85, 0x82, 0x78 }, { 0x7E, 0x7C, 0x76 }, { 0x8A, 0x87, 0x7E } },   /* bunker */
};
static const double k_roof_rgb[4][3] = { { 0xA5, 0x53, 0x2F }, { 0x5C, 0x58, 0x52 }, { 0x7E, 0x4B, 0x33 }, { 0x8A, 0x3F, 0x2A } };

/* Milestone 2.5: the older types in the landmark style (docs/BUILDING_STUDY.md): two-tone base storey
 * (2 = brick), slab / eaves trim bands, a dark concrete base course, door canopies and window sills. */
typedef struct OldStyle { int two_tone, trim, base, details; } OldStyle;
static const OldStyle k_old_style[13] = {
    { 0, 1, 1, 1 },   /* cottage */
    { 0, 1, 1, 1 },   /* family */
    { 2, 1, 1, 1 },   /* two-storey: brick ground floor */
    { 1, 1, 1, 1 },   /* flat block */
    { 0, 1, 1, 0 },   /* barn */
    { 0, 0, 0, 0 },   /* shed */
    { 0, 0, 0, 0 },   /* bunker */
    { 1, 1, 0, 0 },   /* watchtower */
    { 0, 1, 1, 1 },   /* lodge */
    { 0, 0, 0, 0 },   /* cabin (resort area is at its cap) */
    { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 },   /* grand hotel + wings: unchanged */
};
static OldStyle style_of(const BType *bt, int type)
{
    OldStyle o = { bt->two_tone, bt->trim, 0, 0 };
    if (type < 13) o = k_old_style[type];
    return o;
}

/* ---- Walls -------------------------------------------------------------------- */

typedef struct WallSpec {
    double ax, az, bx, bz, nx, nz, len, t, vb, vt;
    int    partition;              /* both faces inside */
    int    n;
    double u0[8], u1[8], v0[8], v1[8];
    int    kind[8];
} WallSpec;

static double top_of(const BType *bt) { return bt->h * bt->storeys; }

/* Outer wall k (0 front, 1 back, 2 left, 3 right) of storey s. */
static void wall_spec(const House *h, int s, int k, WallSpec *w)
{
    const BType *bt = &k_btypes[h->type];
    const double W = h->w, D = h->d;
    memset(w, 0, sizeof *w);
    switch (k) {
    case 0:  w->ax = -W / 2; w->az = -D / 2; w->bx = W / 2;  w->bz = -D / 2; w->nx = 0;  w->nz = -1; w->len = W; break;
    case 1:  w->ax = W / 2;  w->az = D / 2;  w->bx = -W / 2; w->bz = D / 2;  w->nx = 0;  w->nz = 1;  w->len = W; break;
    case 2:  w->ax = -W / 2; w->az = D / 2;  w->bx = -W / 2; w->bz = -D / 2; w->nx = -1; w->nz = 0;  w->len = D; break;
    default: w->ax = W / 2;  w->az = -D / 2; w->bx = W / 2;  w->bz = D / 2;  w->nx = 1;  w->nz = 0;  w->len = D; break;
    }
    w->t = HOUSE_WALL_T;
    w->vb = s == 0 ? -HOUSE_SINK : s * bt->h;
    w->vt = (s + 1) * bt->h;
    w->n = bt->nopen[s][k];
    for (int i = 0; i < w->n; ++i) {
        const OpenDef *o = &bt->open[s][k][i];
        w->u0[i] = o->f * w->len - o->width * 0.5;
        w->u1[i] = o->f * w->len + o->width * 0.5;
        w->v0[i] = s * bt->h + o->v0;
        w->v1[i] = s * bt->h + o->v1;
        w->kind[i] = o->kind;
    }
}

/* Interior wall along z at partition_x, with a 1.0 x 2.1 m doorway in the middle. */
static int partition_spec(const House *h, WallSpec *w)
{
    const BType *bt = &k_btypes[h->type];
    if (bt->partition_x == 0.0) return 0;
    memset(w, 0, sizeof *w);
    const double D = h->d, T = HOUSE_WALL_T, x = bt->partition_x + HOUSE_PART_T * 0.5;
    w->ax = x; w->az = -D / 2 + T; w->bx = x; w->bz = D / 2 - T; w->nx = 1; w->nz = 0; w->len = D - 2 * T;
    w->t = HOUSE_PART_T; w->vb = 0.0; w->vt = bt->h; w->partition = 1;
    w->n = 1;
    w->u0[0] = w->len * 0.5 - 0.5; w->u1[0] = w->len * 0.5 + 0.5; w->v0[0] = 0.0; w->v1[0] = 2.1; w->kind[0] = OPEN_GAP;
    return 1;
}

/* Solid rectangles {u0, u1, v0, v1} of a wall with openings (sorted by u). */
static int wall_solids(const WallSpec *w, double out[32][4])
{
    int n = 0, order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    for (int i = 0; i < w->n; ++i)
        for (int j = i + 1; j < w->n; ++j)
            if (w->u0[order[j]] < w->u0[order[i]]) { const int t = order[i]; order[i] = order[j]; order[j] = t; }
    double cur = 0.0;
    for (int k = 0; k < w->n; ++k) {
        const int i = order[k];
        if (w->u0[i] > cur) { out[n][0] = cur; out[n][1] = w->u0[i]; out[n][2] = w->vb; out[n][3] = w->vt; ++n; }
        if (w->v0[i] > w->vb) { out[n][0] = w->u0[i]; out[n][1] = w->u1[i]; out[n][2] = w->vb; out[n][3] = w->v0[i]; ++n; }
        if (w->v1[i] < w->vt) { out[n][0] = w->u0[i]; out[n][1] = w->u1[i]; out[n][2] = w->v1[i]; out[n][3] = w->vt; ++n; }
        cur = w->u1[i];
    }
    if (cur < w->len) { out[n][0] = cur; out[n][1] = w->len; out[n][2] = w->vb; out[n][3] = w->vt; ++n; }
    return n;
}

static void wall_pt(const WallSpec *w, double u, double v, double depth, double out[3])
{
    const double tx = (w->bx - w->ax) / w->len, tz = (w->bz - w->az) / w->len;
    out[0] = w->ax + tx * u - w->nx * depth;
    out[1] = v;
    out[2] = w->az + tz * u - w->nz * depth;
}

/* Stair flights: flight k climbs from storey k (to storey k+1, or to the roof).
 * Flights alternate between two side-by-side lanes: lane 0 runs towards +z
 * from z0, lane 1 back towards -z, so each flight starts where the previous
 * one arrived (a switchback). Slab k has a hole over the lane of flight k-1. */
typedef struct StairGeo { double x0, w, z0, len, run; int steps; } StairGeo;
static void stair_geo(const House *h, StairGeo *g)
{
    const BType *bt = &k_btypes[h->type];
    g->w = bt->stair_w > 0.0 ? bt->stair_w : STAIR_W;
    g->x0 = bt->stair_w > 0.0 ? bt->stair_x : -h->w / 2 + HOUSE_WALL_T;
    g->z0 = -h->d / 2 + HOUSE_WALL_T + (bt->stair_z > 0.0 ? bt->stair_z : 0.6);
    g->steps = bt->stair_n > 0 ? bt->stair_n : STAIR_STEPS;
    g->run = bt->stair_run > 0.0 ? bt->stair_run : STAIR_RUN;
    g->len = g->steps * g->run;
}
static int flights(const BType *bt) { return bt->stairs ? bt->storeys - 1 + (bt->roof_access ? 1 : 0) : 0; }
static void lane_rect(const StairGeo *g, int lane, double *x0, double *x1)
{
    *x0 = g->x0 + lane * g->w;
    *x1 = *x0 + g->w;
}

/* Slab k (1 = first upper floor, storeys = the roof) minus its stair hole: up to 4 rects {x0, x1, z0, z1}. */
static int slab_rects_k(const House *h, int k, double out[4][4])
{
    const BType *bt = &k_btypes[h->type];
    const double T = HOUSE_WALL_T, ix0 = -h->w / 2 + T, ix1 = h->w / 2 - T, iz0 = -h->d / 2 + T, iz1 = h->d / 2 - T;
    if (k - 1 >= flights(bt)) { out[0][0] = ix0; out[0][1] = ix1; out[0][2] = iz0; out[0][3] = iz1; return 1; }
    StairGeo g;
    stair_geo(h, &g);
    double hx0, hx1;
    lane_rect(&g, (k - 1) & 1, &hx0, &hx1);
    const double hz0 = g.z0, hz1 = g.z0 + g.len;
    int n = 0;
    if (hx0 > ix0 + 0.01) { out[n][0] = ix0; out[n][1] = hx0; out[n][2] = iz0; out[n][3] = iz1; ++n; }
    if (hx1 < ix1 - 0.01) { out[n][0] = hx1; out[n][1] = ix1; out[n][2] = iz0; out[n][3] = iz1; ++n; }
    if (hz0 > iz0 + 0.01) { out[n][0] = hx0; out[n][1] = hx1; out[n][2] = iz0; out[n][3] = hz0; ++n; }
    if (hz1 < iz1 - 0.01) { out[n][0] = hx0; out[n][1] = hx1; out[n][2] = hz1; out[n][3] = iz1; ++n; }
    return n;
}

/* Step i of flight k: tread rect and its top height above the house floor. */
static void stair_step(const House *h, const StairGeo *g, int k, int i, double *x0, double *x1, double *z0, double *z1,
                       double *ybase, double *ytop)
{
    const BType *bt = &k_btypes[h->type];
    lane_rect(g, k & 1, x0, x1);
    if (k & 1) { *z1 = g->z0 + g->len - i * g->run; *z0 = *z1 - g->run; }
    else       { *z0 = g->z0 + i * g->run; *z1 = *z0 + g->run; }
    *ybase = k * bt->h;
    *ytop = k * bt->h + (i + 1) * bt->h / g->steps;
}

/* ---- Placement --------------------------------------------------------------- */

static int rects_overlap(double ax, double az, double ahx, double ahz, double bx, double bz, double bhx, double bhz, double gap)
{
    const double dx = ax > bx ? ax - bx : bx - ax, dz = az > bz ? az - bz : bz - az;
    return dx < ahx + bhx + gap && dz < ahz + bhz + gap;
}

static int near_road(const Map *m, double x, double z, double hx, double hz, double clear)
{
    for (int r = 0; r < m->nroads; ++r) {
        const Road *rd = &m->roads[r];
        for (int k = 0; k < rd->n; ++k) {
            const double ex = fabs(rd->x[k] - x) - hx, ez = fabs(rd->z[k] - z) - hz;
            const double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0;
            if (ox * ox + oz * oz < clear * clear) return 1;
        }
    }
    return 0;
}

static int rot_facing(double fx, double fz)          /* door (local -z) towards (fx, fz) */
{
    const double ax = fx < 0 ? -fx : fx, az = fz < 0 ? -fz : fz;
    return ax > az ? (fx > 0 ? 1 : 3) : (fz > 0 ? 2 : 0);
}

/* Main door / opening centre on the front of storey 0 -> waypoint 1.5 m outside. */
static void set_waypoint(House *h)
{
    const BType *bt = &k_btypes[h->type];
    double f = 0.5;
    for (int i = 0; i < bt->nopen[0][0]; ++i)
        if (bt->open[0][0][i].kind != OPEN_WINDOW) { f = bt->open[0][0][i].f; break; }
    house_to_world(h, -h->w / 2 + f * h->w, -h->d / 2 - 1.5, &h->door_x, &h->door_z);
}

static void compound_walls(Map *m, const Site *st);
/* Compound perimeter: the design rectangle, or the square of half side COMP_WALL_HALF round the site. */
static void comp_rect(const Map *m, const Site *st, double *cx, double *cz, double *hx, double *hz)
{
    if (m->wall_rect[2] > m->wall_rect[0]) {
        *cx = 0.5 * (m->wall_rect[0] + m->wall_rect[2]); *cz = 0.5 * (m->wall_rect[1] + m->wall_rect[3]);
        *hx = 0.5 * (m->wall_rect[2] - m->wall_rect[0]); *hz = 0.5 * (m->wall_rect[3] - m->wall_rect[1]);
    } else { *cx = st->x; *cz = st->z; *hx = *hz = COMP_WALL_HALF; }
}
static void init_house(House *h, int type, int site, double x, double z, int rot, double y, double ustyle);

/* Accepts the building if it fits the pad and clears others and the roads. */
static int try_add(Map *m, House *h, const Site *st, double pad_margin)
{
    if (m->nhouses >= (int)MAP_MAX_HOUSES) return 0;
    double hx, hz;
    house_half(h, 1, &hx, &hz);
    const double cx = fabs(h->x - st->x) + hx, cz = fabs(h->z - st->z) + hz;
    if (st->type == MAP_SITE_COMPOUND) {                     /* inside the perimeter walls */
        double ccx, ccz, chx, chz;
        comp_rect(m, st, &ccx, &ccz, &chx, &chz);
        if (fabs(h->x - ccx) + hx > chx - pad_margin || fabs(h->z - ccz) + hz > chz - pad_margin) return 0;
    } else if (cx * cx + cz * cz > (st->r - pad_margin) * (st->r - pad_margin)) {
        return 0;
    }
    set_waypoint(h);
    for (int i = 0; i < m->nhouses; ++i) {
        const House *o = &m->houses[i];
        double ohx, ohz;
        house_half(o, 1, &ohx, &ohz);
        if (rects_overlap(h->x, h->z, hx, hz, o->x, o->z, ohx, ohz, 2.5)) return 0;
        if (fabs(h->door_x - o->x) < ohx + 1.0 && fabs(h->door_z - o->z) < ohz + 1.0) return 0;   /* door blocked */
        if (fabs(o->door_x - h->x) < hx + 1.0 && fabs(o->door_z - h->z) < hz + 1.0) return 0;
    }
    if (near_road(m, h->x, h->z, hx, hz, 4.5)) return 0;
    if (m->design)                                           /* design maps: never in or at the water */
        for (int q = 0; q < 9; ++q) {
            const double px = h->x + (q % 3 - 1) * (hx + 2.0), pz = h->z + (q / 3 - 1) * (hz + 2.0);
            const int xi = (int)(px / HM_STEP_M + 0.5), zi = (int)(pz / HM_STEP_M + 0.5);
            if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N || m->wclass[zi * HM_N + xi]) return 0;
        }
    m->houses[m->nhouses++] = *h;
    return 1;
}

/* Design maps: a building placed by hand (no pad or road checks; overlaps refused). */
int house_add_explicit(Map *m, int type, int site, double x, double z, int rot, double y, double ustyle)
{
    if (m->nhouses >= (int)MAP_MAX_HOUSES) return 0;
    House h;
    init_house(&h, type, site, x, z, rot, y, ustyle);
    set_waypoint(&h);
    double hx, hz;
    house_half(&h, 0, &hx, &hz);
    for (int i = 0; i < m->nhouses; ++i) {                   /* walls may touch (joined buildings), never cross */
        const House *o = &m->houses[i];
        double ohx, ohz;
        house_half(o, 0, &ohx, &ohz);
        if (rects_overlap(h.x, h.z, hx, hz, o->x, o->z, ohx, ohz, -0.01)) return 0;
    }
    m->houses[m->nhouses++] = h;
    return 1;
}

static void init_house(House *h, int type, int site, double x, double z, int rot, double y, double ustyle)
{
    memset(h, 0, sizeof *h);
    h->type = type; h->site = site; h->x = x; h->z = z; h->rot = rot; h->y = y;
    h->w = k_btypes[type].w; h->d = k_btypes[type].d;
    const int s = (int)(ustyle * 16.0);
    h->wall_style = (type == 8 || (type >= 10 && type <= 12)) ? 1 : s & 3;   /* resort: always the light cream plaster */
    h->roof_style = (s >> 2) & 3;
    h->var = 0.94 + 0.12 * (ustyle * 16.0 - (double)s);
}

void settlements_place(Map *m)
{
    m->nhouses = 0;
    settlements_place_more(m);
}

/* Fills every town / compound / farm site (keeps the buildings already placed). */
void settlements_place_more(Map *m)
{
    const uint64_t base = baker_stream_seed(m->seed, FEAT_SETTLE);
    for (int s = 0; s < m->nsites; ++s) {
        const Site *st = &m->sites[s];
        uint64_t rs = base ^ (0xD1B54A32D192ED03ull * (uint64_t)(s + 1));
        if (st->type == MAP_SITE_TOWN) {
            /* Road points inside the town, for buildings lined along the streets. */
            static int pr[MAX_ROADS * MAX_ROAD_PTS], pk[MAX_ROADS * MAX_ROAD_PTS];
            int np = 0;
            for (int r = 0; r < m->nroads; ++r)
                for (int k = 0; k < m->roads[r].n; ++k) {
                    const double dx = m->roads[r].x[k] - st->x, dz = m->roads[r].z[k] - st->z, d2 = dx * dx + dz * dz;
                    if (d2 > 12.0 * 12.0 && d2 < (st->r - 6.0) * (st->r - 6.0)) { pr[np] = r; pk[np] = k; ++np; }
                }
            const int want = 9 + (int)(rng_next(&rs) % 6u);
            int placed = 0;
            for (int c = 0; c < 140; ++c) {
                /* Fixed 6 draws per candidate. */
                const double um = rng_unit(&rs), u1 = rng_unit(&rs), u2 = rng_unit(&rs), u3 = rng_unit(&rs);
                const double ut = rng_unit(&rs), us = rng_unit(&rs);
                if (placed >= want) continue;
                int type = 0;
                while (type < (int)MAP_HOUSE_TYPES - 1 && ut >= k_town_mix[type]) ++type;
                double x, z, fx, fz;
                if (um < 0.65 && np > 0) {                   /* along a street, door to the road */
                    int i = (int)(u1 * np);
                    if (i >= np) i = np - 1;
                    const Road *rd = &m->roads[pr[i]];
                    const int k = pk[i], k0 = k > 0 ? k - 1 : k, k1 = k + 1 < rd->n ? k + 1 : k;
                    double tx = rd->x[k1] - rd->x[k0], tz = rd->z[k1] - rd->z[k0];
                    const double tl = sqrt(tx * tx + tz * tz);
                    if (tl < 1e-6) continue;
                    tx /= tl; tz /= tl;
                    const double side = u2 < 0.5 ? -1.0 : 1.0, off = 9.0 + 5.0 * u3 + k_btypes[type].d * 0.5;
                    x = rd->x[k] - tz * side * off; z = rd->z[k] + tx * side * off;
                    fx = rd->x[k] - x; fz = rd->z[k] - z;
                } else {                                     /* around the square, door to the centre */
                    double dx = u1 * 2.0 - 1.0, dz = u2 * 2.0 - 1.0;
                    const double l = sqrt(dx * dx + dz * dz);
                    if (l < 1e-6) continue;
                    dx /= l; dz /= l;
                    const double rad = 14.0 + (st->r - 22.0) * u3;
                    x = st->x + dx * rad; z = st->z + dz * rad;
                    fx = st->x - x; fz = st->z - z;
                }
                House h;
                init_house(&h, type, s, x, z, rot_facing(fx, fz), st->y, us);
                placed += try_add(m, &h, st, 2.0);
            }
        } else if (st->type == MAP_SITE_COMPOUND) {
            compound_walls(m, st);
            double ccx, ccz, chx, chz;
            comp_rect(m, st, &ccx, &ccz, &chx, &chz);
            /* Packed-earth yard inside the walls (dirt tint; also keeps trees out). */
            for (int zi = (int)((ccz - chz) / HM_STEP_M); zi <= (int)((ccz + chz) / HM_STEP_M); ++zi)
                for (int xi = (int)((ccx - chx) / HM_STEP_M); xi <= (int)((ccx + chx) / HM_STEP_M); ++xi) {
                    if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) continue;
                    uint8_t *rm = &m->roadmask[zi * HM_N + xi];
                    if (*rm < 190) *rm = 190;
                }
            if (m->wall_rect[2] > m->wall_rect[0]) continue;       /* design: buildings are placed by hand */
            /* Bunkers on 8 slots around the yard (shuffled), doors to the centre; towers on a diagonal. */
            static const double slot[8][2] = { { -22, -22 }, { 0, -24 }, { 22, -22 }, { -24, 0 },
                                               { 24, 0 }, { -22, 22 }, { 0, 24 }, { 22, 22 } };
            double key[8];
            int order[8];
            for (int k = 0; k < 8; ++k) { key[k] = rng_unit(&rs); order[k] = k; }
            for (int a = 0; a < 8; ++a)
                for (int b = a + 1; b < 8; ++b)
                    if (key[order[b]] < key[order[a]]) { const int t = order[a]; order[a] = order[b]; order[b] = t; }
            const int want = 4 + (int)(rng_next(&rs) % 3u);
            const double us[8] = { rng_unit(&rs), rng_unit(&rs), rng_unit(&rs), rng_unit(&rs),
                                   rng_unit(&rs), rng_unit(&rs), rng_unit(&rs), rng_unit(&rs) };
            const int diag = (int)(rng_next(&rs) & 1u);
            int placed = 0;
            for (int k = 0; k < 8 && placed < want; ++k) {
                const double x = st->x + slot[order[k]][0], z = st->z + slot[order[k]][1];
                House b;
                init_house(&b, 6, s, x, z, rot_facing(st->x - x, st->z - z), st->y, us[k]);
                placed += try_add(m, &b, st, 1.5);
            }
            for (int t = 0; t < 2; ++t) {
                const double sx = (t == 0 ? -33.0 : 33.0), sz = (diag ? -sx : sx);
                House tw;
                init_house(&tw, 7, s, st->x + sx, st->z + sz, rot_facing(-sx, -sz), st->y, us[t]);
                try_add(m, &tw, st, 1.0);
            }
        } else if (st->type == MAP_SITE_FARM) {
            /* Farmhouse at the centre facing the nearest road, barn to its right, shed behind. */
            const double us0 = rng_unit(&rs), us1 = rng_unit(&rs), us2 = rng_unit(&rs), ut = rng_unit(&rs);
            double best = 1e30, rx = st->x, rz = st->z - 1.0;
            for (int r = 0; r < m->nroads; ++r)
                for (int k = 0; k < m->roads[r].n; ++k) {
                    const double dx = m->roads[r].x[k] - st->x, dz = m->roads[r].z[k] - st->z, d2 = dx * dx + dz * dz;
                    if (d2 < best) { best = d2; rx = m->roads[r].x[k]; rz = m->roads[r].z[k]; }
                }
            const int rot = rot_facing(rx - st->x, rz - st->z);
            House h;
            init_house(&h, ut < 0.5 ? 0 : 1, s, st->x, st->z, rot, st->y, us0);
            try_add(m, &h, st, 1.0);
            double bx, bz, sx, sz;
            house_to_world(&h, h.w * 0.5 + 9.0, 4.0, &bx, &bz);           /* barn: right side, set back */
            House b;
            init_house(&b, 4, s, bx, bz, rot, st->y, us1);
            try_add(m, &b, st, 1.0);
            house_to_world(&h, -h.w * 0.5 - 4.0, h.d * 0.5 + 5.0, &sx, &sz); /* shed: left, behind */
            House sh;
            init_house(&sh, 5, s, sx, sz, rot, st->y, us2);
            try_add(m, &sh, st, 1.0);
        }
    }
}

/* ---- Compound perimeter (stage 7) --------------------------------------------- */

static int16_t q16(double v);
static uint8_t c8(double v);
static int16_t cq(double v);

#define COMP_WALL_H     2.5
#define COMP_WALL_T     0.3
#define COMP_GATE_W     6.0
#define COMP_PIECE_MAX  16.0

/* Square wall at COMP_WALL_HALF around the compound with gates where roads cross
 * it (and opposite the first one if only one road enters). No RNG: follows the roads. */
static void compound_walls(Map *m, const Site *st)
{
    double gate_u[4][8];                                       /* per side: gate centres along the side */
    int ngate[4] = { 0, 0, 0, 0 };                             /* sides: 0 -z, 1 +x, 2 +z, 3 -x */
    double CX, CZ, HX, HZ;
    comp_rect(m, st, &CX, &CZ, &HX, &HZ);
    for (int r = 0; r < m->nroads; ++r) {
        const Road *rd = &m->roads[r];
        for (int k = 0; k + 1 < rd->n; ++k) {
            const double ax = rd->x[k] - CX, az = rd->z[k] - CZ, bx = rd->x[k + 1] - CX, bz = rd->z[k + 1] - CZ;
            const int ain = fabs(ax) < HX && fabs(az) < HZ, bin = fabs(bx) < HX && fabs(bz) < HZ;
            if (ain == bin) continue;
            const double ox = ain ? bx : ax, oz = ain ? bz : az;       /* the outside point */
            int side;
            double u, H;
            if (fabs(ox) - HX >= fabs(oz) - HZ) { side = ox > 0 ? 1 : 3; u = (az + bz) * 0.5; H = HZ; }
            else                                { side = oz > 0 ? 2 : 0; u = (ax + bx) * 0.5; H = HX; }
            if (u < -H + COMP_GATE_W) u = -H + COMP_GATE_W;
            if (u > H - COMP_GATE_W) u = H - COMP_GATE_W;
            int dup = 0;
            for (int g = 0; g < ngate[side]; ++g) if (fabs(gate_u[side][g] - u) < COMP_GATE_W) dup = 1;
            if (!dup && ngate[side] < 8) gate_u[side][ngate[side]++] = u;
        }
    }
    int total = ngate[0] + ngate[1] + ngate[2] + ngate[3];
    if (total == 0) { gate_u[0][ngate[0]++] = 0.0; total = 1; }
    if (total == 1) {                                          /* second gate opposite the first */
        for (int sd = 0; sd < 4; ++sd)
            if (ngate[sd]) { const int op = (sd + 2) % 4; gate_u[op][ngate[op]++] = -gate_u[sd][0]; break; }
        total = 2;
    }
    m->ngates = total;
    m->wall_y = st->y;
    m->nwalls = 0;
    for (int sd = 0; sd < 4; ++sd) {
        /* sort gates along the side, then emit the wall between them in pieces */
        for (int a = 0; a < ngate[sd]; ++a)
            for (int b = a + 1; b < ngate[sd]; ++b)
                if (gate_u[sd][b] < gate_u[sd][a]) { const double t = gate_u[sd][a]; gate_u[sd][a] = gate_u[sd][b]; gate_u[sd][b] = t; }
        const double H = (sd & 1) ? HZ : HX, N = (sd & 1) ? HX : HZ;      /* along the side / out to the side */
        double cur = -H - COMP_WALL_T * 0.5;
        for (int g = 0; g <= ngate[sd]; ++g) {
            const double end = g < ngate[sd] ? gate_u[sd][g] - COMP_GATE_W * 0.5 : H + COMP_WALL_T * 0.5;
            for (double u0 = cur; u0 < end - 0.01 && m->nwalls < 96; ) {
                double u1 = u0 + COMP_PIECE_MAX;
                if (u1 > end) u1 = end;
                double *w = m->walls[m->nwalls++];
                const double t = COMP_WALL_T * 0.5;
                switch (sd) {
                case 0:  w[0] = CX + u0; w[2] = CX + u1; w[1] = CZ - N - t; w[3] = CZ - N + t; break;
                case 2:  w[0] = CX + u0; w[2] = CX + u1; w[1] = CZ + N - t; w[3] = CZ + N + t; break;
                case 1:  w[1] = CZ + u0; w[3] = CZ + u1; w[0] = CX + N - t; w[2] = CX + N + t; break;
                default: w[1] = CZ + u0; w[3] = CZ + u1; w[0] = CX - N - t; w[2] = CX - N + t; break;
                }
                u0 = u1;
            }
            if (g < ngate[sd]) cur = gate_u[sd][g] + COMP_GATE_W * 0.5;
        }
    }
}

static void wall_quad(Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz, const double p[4][3], double nx, double ny,
                      double nz, double sun, double *ymin, double *ymax, uint32_t *tris)
{
    static const double alb[3] = { 0xA5, 0xA2, 0x9A }, sun_c[3] = { 1.00, 0.91, 0.78 }, amb_c[3] = { 0.663, 0.714, 0.753 };
    static const double bounce[3] = { 0.12, 0.10, 0.07 };
    double ndl = nx * MAP_SUN_X + ny * MAP_SUN_Y + nz * MAP_SUN_Z;
    if (ndl < 0.0) ndl = 0.0;
    const uint32_t base = vb->size / MAP_VERTEX_STRIDE - v0;
    for (int k = 0; k < 4; ++k) {
        const double ao = 0.62 + 0.38 * clampd((p[k][1] - (*ymin < 1e8 ? 0.0 : 0.0)) / 1.0, 0.0, 1.0);
        double o[3];
        for (int c = 0; c < 3; ++c) o[c] = alb[c] * (amb_c[c] * 0.85 * ao + bounce[c] + sun_c[c] * 1.05 * ndl * sun);
        const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
        uint8_t *v = bytes_grow(vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q16((p[k][0] - ox) * MAP_POS_UNITS));
        le_wr16(v + 2, (uint16_t)q16(p[k][1] * MAP_POS_UNITS));
        le_wr16(v + 4, (uint16_t)q16((p[k][2] - oz) * MAP_POS_UNITS));
        le_wr16(v + 6, 0);
        v[8] = c8(lum + (o[0] - lum) * 0.85); v[9] = c8(lum + (o[1] - lum) * 0.85); v[10] = c8(lum + (o[2] - lum) * 0.85);
        v[11] = (uint8_t)(ny > 0.5 ? 80 : 25);        /* xz-projected grain smears into stripes on vertical faces */
        if (p[k][1] < *ymin) *ymin = p[k][1];
        if (p[k][1] > *ymax) *ymax = p[k][1];
    }
    uint8_t *ix = bytes_grow(ib, 12);
    const uint16_t idx[6] = { (uint16_t)base, (uint16_t)(base + 1), (uint16_t)(base + 2),
                              (uint16_t)base, (uint16_t)(base + 2), (uint16_t)(base + 3) };
    for (int k = 0; k < 6; ++k) le_wr16(ix + k * 2, idx[k]);
    *tris += 2;
}

uint32_t compound_walls_emit(const Map *m, int cx, int cz, int lod, Bytes *vb, Bytes *ib, uint32_t v0,
                             double *ymin, double *ymax)
{
    uint32_t tris = 0;
    const double ox = cx * MAP_CHUNK_M, oz = cz * MAP_CHUNK_M;
    for (int i = 0; i < m->nwalls; ++i) {
        const double *w = m->walls[i];
        const double mx = 0.5 * (w[0] + w[2]), mz = 0.5 * (w[1] + w[3]);
        if ((int)(mx / MAP_CHUNK_M) != cx || (int)(mz / MAP_CHUNK_M) != cz) continue;
        int xi = (int)(mx / HM_STEP_M + 0.5), zi = (int)(mz / HM_STEP_M + 0.5);
        xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
        zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
        const double sun = m->shadow[zi * HM_N + xi] > 0.0f ? m->shadow[zi * HM_N + xi] : 0.35;
        const double y0 = m->wall_y - 0.3, y1 = m->wall_y + COMP_WALL_H;
        const double x0 = w[0], x1 = w[2], z0 = w[1], z1 = w[3];
        const int along_x = (x1 - x0) > (z1 - z0);
        if (along_x) {
            const double a[4][3] = { { x0, y0, z0 }, { x1, y0, z0 }, { x1, y1, z0 }, { x0, y1, z0 } };
            const double b[4][3] = { { x1, y0, z1 }, { x0, y0, z1 }, { x0, y1, z1 }, { x1, y1, z1 } };
            wall_quad(vb, ib, v0, ox, oz, a, 0, 0, -1, sun, ymin, ymax, &tris);
            wall_quad(vb, ib, v0, ox, oz, b, 0, 0, 1, sun, ymin, ymax, &tris);
        } else {
            const double a[4][3] = { { x0, y0, z1 }, { x0, y0, z0 }, { x0, y1, z0 }, { x0, y1, z1 } };
            const double b[4][3] = { { x1, y0, z0 }, { x1, y0, z1 }, { x1, y1, z1 }, { x1, y1, z0 } };
            wall_quad(vb, ib, v0, ox, oz, a, -1, 0, 0, sun, ymin, ymax, &tris);
            wall_quad(vb, ib, v0, ox, oz, b, 1, 0, 0, sun, ymin, ymax, &tris);
        }
        const double top[4][3] = { { x0, y1, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x0, y1, z1 } };
        wall_quad(vb, ib, v0, ox, oz, top, 0, 1, 0, sun, ymin, ymax, &tris);
        if (lod == 0) {                                        /* end caps */
            if (along_x) {
                const double e0[4][3] = { { x0, y0, z1 }, { x0, y0, z0 }, { x0, y1, z0 }, { x0, y1, z1 } };
                const double e1[4][3] = { { x1, y0, z0 }, { x1, y0, z1 }, { x1, y1, z1 }, { x1, y1, z0 } };
                wall_quad(vb, ib, v0, ox, oz, e0, -1, 0, 0, sun, ymin, ymax, &tris);
                wall_quad(vb, ib, v0, ox, oz, e1, 1, 0, 0, sun, ymin, ymax, &tris);
            } else {
                const double e0[4][3] = { { x0, y0, z0 }, { x1, y0, z0 }, { x1, y1, z0 }, { x0, y1, z0 } };
                const double e1[4][3] = { { x1, y0, z1 }, { x0, y0, z1 }, { x0, y1, z1 }, { x1, y1, z1 } };
                wall_quad(vb, ib, v0, ox, oz, e0, 0, 0, -1, sun, ymin, ymax, &tris);
                wall_quad(vb, ib, v0, ox, oz, e1, 0, 0, 1, sun, ymin, ymax, &tris);
            }
        }
    }
    return tris;
}

/* ---- Farms (after roads; own stream FEAT_FARMS) ------------------------------ */

#define FARM_PAD_R   26.0
#define FARM_BLEND   18.0

static void farm_flatten(Map *m, double x, double z, double r, double y)
{
    const double reach = r + FARM_BLEND;
    const int i0 = (int)((x - reach) / HM_STEP_M) - 1, i1 = (int)((x + reach) / HM_STEP_M) + 1;
    const int j0 = (int)((z - reach) / HM_STEP_M) - 1, j1 = (int)((z + reach) / HM_STEP_M) + 1;
    for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
        for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
            const double dx = xi * HM_STEP_M - x, dz = zi * HM_STEP_M - z, d = sqrt(dx * dx + dz * dz);
            if (d >= reach) continue;
            const double w = d <= r ? 1.0 : smooth01((reach - d) / FARM_BLEND);
            double *hv = &m->h[zi * HM_N + xi];
            *hv += (y - *hv) * w;
        }
}

void farms_place(Map *m)
{
    uint64_t rs = baker_stream_seed(m->seed, FEAT_FARMS);
    const int want = 5 + (int)(rng_next(&rs) % 4u);
    int placed = 0;
    for (int c = 0; c < 600; ++c) {
        /* Fixed 4 draws per candidate. */
        const double ur = rng_unit(&rs), up = rng_unit(&rs), us = rng_unit(&rs), uo = rng_unit(&rs);
        if (placed >= want || m->nsites >= (int)MAP_MAX_SITES || m->nroads == 0) continue;
        int r = (int)(ur * m->nroads);
        if (r >= m->nroads) r = m->nroads - 1;
        const Road *rd = &m->roads[r];
        int k = (int)(up * rd->n);
        if (k >= rd->n) k = rd->n - 1;
        const int k0 = k > 0 ? k - 1 : k, k1 = k + 1 < rd->n ? k + 1 : k;
        double tx = rd->x[k1] - rd->x[k0], tz = rd->z[k1] - rd->z[k0];
        const double tl = sqrt(tx * tx + tz * tz);
        if (tl < 1e-6) continue;
        tx /= tl; tz /= tl;
        const double side = us < 0.5 ? -1.0 : 1.0, off = 48.0 + 20.0 * uo;   /* pad + blend clear of the road */
        const double x = rd->x[k] - tz * side * off, z = rd->z[k] + tx * side * off;
        if (x < 60.0 || z < 60.0 || x > 940.0 || z > 940.0) continue;
        int ok = 1;
        for (int i = 0; i < m->nsites && ok; ++i) {
            const double dx = x - m->sites[i].x, dz = z - m->sites[i].z;
            const double need = m->sites[i].type == MAP_SITE_FARM ? 120.0 : m->sites[i].r + FARM_PAD_R + 40.0;
            if (dx * dx + dz * dz < need * need) ok = 0;
        }
        if (!ok || near_road(m, x, z, 0.0, 0.0, FARM_PAD_R + FARM_BLEND + 2.0)) continue;
        /* Dry and gentle: sample the pad disc. */
        double lo = 1e9, hi = -1e9, sum = 0.0;
        int n = 0;
        for (double dz = -FARM_PAD_R; dz <= FARM_PAD_R; dz += 4.0)
            for (double dx = -FARM_PAD_R; dx <= FARM_PAD_R; dx += 4.0) {
                if (dx * dx + dz * dz > FARM_PAD_R * FARM_PAD_R) continue;
                const double hv = h_bilinear(m, x + dx, z + dz);
                if (hv < lo) lo = hv;
                if (hv > hi) hi = hv;
                sum += hv;
                ++n;
            }
        const double slope = (hi - lo) / (2.0 * FARM_PAD_R);
        if (lo < MAP_SEA_LEVEL_M + 2.5 || slope > 0.14) continue;
        Site *st = &m->sites[m->nsites++];
        memset(st, 0, sizeof *st);
        st->x = x; st->z = z; st->r = FARM_PAD_R; st->y = sum / n; st->type = MAP_SITE_FARM; st->slope = slope;
        farm_flatten(m, x, z, FARM_PAD_R, st->y);
        ++placed;
    }
}

void house_pads(Map *m)
{
    for (int i = 0; i < m->nhouses; ++i) {
        const House *h = &m->houses[i];
        double hx, hz;
        house_half(h, 1, &hx, &hz);
        const double flat = 1.5, blend = 4.0;
        const int i0 = (int)((h->x - hx - flat - blend) / HM_STEP_M) - 1, i1 = (int)((h->x + hx + flat + blend) / HM_STEP_M) + 1;
        const int j0 = (int)((h->z - hz - flat - blend) / HM_STEP_M) - 1, j1 = (int)((h->z + hz + flat + blend) / HM_STEP_M) + 1;
        for (int zi = j0 < 0 ? 0 : j0; zi <= j1 && zi < HM_N; ++zi)
            for (int xi = i0 < 0 ? 0 : i0; xi <= i1 && xi < HM_N; ++xi) {
                const double ex = fabs(xi * HM_STEP_M - h->x) - hx - flat, ez = fabs(zi * HM_STEP_M - h->z) - hz - flat;
                const double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0, d = sqrt(ox * ox + oz * oz);
                if (d >= blend) continue;
                const double w = d <= 0.0 ? 1.0 : smooth01((blend - d) / blend);
                double *hv = &m->h[zi * HM_N + xi];
                *hv += (h->y - h->lift - 0.02 - *hv) * w;   /* on a podium: the ground stays at its foot */
            }
    }
}

/* ---- Reachability ---------------------------------------------------------------- */

static uint8_t s_reach_seen[HM_N * HM_N];

int reach_ok(double px, double pz)
{
    const int tx = (int)(px / HM_STEP_M + 0.5), tz = (int)(pz / HM_STEP_M + 0.5);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = tx + dx, z = tz + dz;
            if (x >= 0 && z >= 0 && x < HM_N && z < HM_N && s_reach_seen[z * HM_N + x]) return 1;
        }
    return 0;
}

void reach_check(const Map *m, MapStats *s)
{
    static uint8_t blocked[HM_N * HM_N];
    uint8_t *seen = s_reach_seen;
    static int32_t queue[HM_N * HM_N];
    memset(blocked, 0, sizeof blocked);
    memset(seen, 0, sizeof s_reach_seen);
    for (int i = 0; i < HM_N * HM_N; ++i)
        if (MAP_SEA_LEVEL_M - hq_m(m, i % HM_N, i / HM_N) > 1.2) blocked[i] = 1;
    for (int i = 0; i < m->nhouses; ++i) {
        const House *h = &m->houses[i];
        double hx, hz;
        house_half(h, 0, &hx, &hz);
        for (int zi = (int)((h->z - hz) / HM_STEP_M); zi <= (int)((h->z + hz) / HM_STEP_M) + 1; ++zi)
            for (int xi = (int)((h->x - hx) / HM_STEP_M); xi <= (int)((h->x + hx) / HM_STEP_M) + 1; ++xi)
                if (xi >= 0 && zi >= 0 && xi < HM_N && zi < HM_N &&
                    fabs(xi * HM_STEP_M - h->x) <= hx + 0.35 && fabs(zi * HM_STEP_M - h->z) <= hz + 0.35)
                    blocked[zi * HM_N + xi] = 1;
    }
    for (int i = 0; i < m->nbridges; ++i) {                    /* design maps: decks cross deep water */
        const Bridge *b = &m->bridges[i];
        const double dx = b->x1 - b->x0, dz = b->z1 - b->z0, l = sqrt(dx * dx + dz * dz);
        for (double t = -1.0; t <= l + 1.0; t += 0.5)
            for (double o = -b->half_w + 0.3; o <= b->half_w - 0.3; o += 0.5) {
                const double x = b->x0 + dx / l * t - dz / l * o, z = b->z0 + dz / l * t + dx / l * o;
                const int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
                if (xi >= 0 && zi >= 0 && xi < HM_N && zi < HM_N) blocked[zi * HM_N + xi] = 0;
            }
    }
    for (int i = 0; i < m->nwalls; ++i) {                      /* compound perimeter */
        const double *w = m->walls[i];
        for (int zi = (int)((w[1] - 0.4) / HM_STEP_M); zi <= (int)((w[3] + 0.4) / HM_STEP_M) + 1; ++zi)
            for (int xi = (int)((w[0] - 0.4) / HM_STEP_M); xi <= (int)((w[2] + 0.4) / HM_STEP_M) + 1; ++xi) {
                if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) continue;
                const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
                if (x >= w[0] - 0.4 && x <= w[2] + 0.4 && z >= w[1] - 0.4 && z <= w[3] + 0.4) blocked[zi * HM_N + xi] = 1;
            }
    }
    s->unreachable_sites = s->unreachable_doors = 0;
    if (m->nsites == 0) return;
    int start = -1;
    const int sx = (int)(m->sites[0].x / HM_STEP_M + 0.5), sz = (int)(m->sites[0].z / HM_STEP_M + 0.5);
    for (int r = 0; r < 12 && start < 0; ++r)
        for (int dz = -r; dz <= r && start < 0; ++dz)
            for (int dx = -r; dx <= r && start < 0; ++dx) {
                const int x = sx + dx, z = sz + dz;
                if (x >= 0 && z >= 0 && x < HM_N && z < HM_N && !blocked[z * HM_N + x]) start = z * HM_N + x;
            }
    if (start < 0) { s->unreachable_sites = m->nsites; return; }
    int head = 0, tail = 0;
    queue[tail++] = start;
    seen[start] = 1;
    const double max_dh = 0.8391 * HM_STEP_M;
    static const int nb[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    while (head < tail) {
        const int c = queue[head++], cx = c % HM_N, cz = c / HM_N;
        const double hc = hq_m(m, cx, cz);
        for (int k = 0; k < 4; ++k) {
            const int x = cx + nb[k][0], z = cz + nb[k][1];
            if (x < 1 || z < 1 || x >= HM_N - 1 || z >= HM_N - 1) continue;
            const int n = z * HM_N + x;
            if (seen[n] || blocked[n]) continue;
            if (fabs(hq_m(m, x, z) - hc) > max_dh) continue;
            seen[n] = 1;
            queue[tail++] = n;
        }
    }
#define REACHED(px, pz, ok) do { \
        ok = 0; \
        const int tx = (int)((px) / HM_STEP_M + 0.5), tz = (int)((pz) / HM_STEP_M + 0.5); \
        for (int dz = -2; dz <= 2 && !ok; ++dz) for (int dx = -2; dx <= 2 && !ok; ++dx) { \
            const int x = tx + dx, z = tz + dz; \
            if (x >= 0 && z >= 0 && x < HM_N && z < HM_N && seen[z * HM_N + x]) ok = 1; } } while (0)
    for (int i = 0; i < m->nsites; ++i) {
        int ok;
        if (m->sites[i].type == MAP_SITE_FARM) continue;        /* farms are checked through their doors */
        REACHED(m->sites[i].x, m->sites[i].z, ok);
        if (!ok) ++s->unreachable_sites;
    }
    for (int i = 0; i < m->nhouses; ++i) {
        int ok;
        REACHED(m->houses[i].door_x, m->houses[i].door_z, ok);
        if (!ok) {
            ++s->unreachable_doors;
            if (getenv("BAKER_DEBUG")) fprintf(stderr, "door unreachable: house %d type %d at %.0f,%.0f\n", i, m->houses[i].type, m->houses[i].x, m->houses[i].z);
        }
    }
#undef REACHED
}

/* ---- Mesh ----------------------------------------------------------------------- */

typedef struct HEmit {
    Bytes   *vb, *ib;
    uint32_t v0, tris;
    double   ox, oz, *ymin, *ymax;
    const House *h;
    double   sun;
    int      finish;
} HEmit;

enum { PLAIN, PLASTER, BRICK, BOARDS, PANELS, TILES, FLOOR };

/* Map a continuous facade, including all the strips around openings, into
 * one quadrant. Leave a gutter for filtering. */
static int panel_uv(double u, double v, int right, int upper)
{
    int x = 2 + 64 * right + (int)(clampd(u, 0, 1) * 60 + 0.5);
    int y = 2 + 64 * upper + (int)(clampd(v, 0, 1) * 60 + 0.5);
    return MAP_SURFACE_UV(x, y);
}

static int16_t q16(double v)
{
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}
static uint8_t c8(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

/* Quad (or triangle when tri = 1) from house-local points (x, y above the floor, z). */
static void poly(HEmit *e, const double p[4][3], int npts, double nx, double ny, double nz, const double alb[3],
                 int inside, uint8_t detail)
{
    static const double sun_c[3] = { 1.00, 0.91, 0.78 }, amb_c[3] = { 0.663, 0.714, 0.753 };
    static const double bounce[3] = { 0.12, 0.10, 0.07 };
    double wnx, wnz;
    {
        House r = *e->h;
        r.x = 0.0; r.z = 0.0;
        house_to_world(&r, nx, nz, &wnx, &wnz);
    }
    double ndl = wnx * MAP_SUN_X + ny * MAP_SUN_Y + wnz * MAP_SUN_Z;
    if (ndl < 0.0) ndl = 0.0;
    const BType *bt = &k_btypes[e->h->type];
    const double top = top_of(bt);
    const uint32_t base = e->vb->size / MAP_VERTEX_STRIDE - e->v0;
    for (int k = 0; k < npts; ++k) {
        double wx, wz;
        house_to_world(e->h, p[k][0], p[k][2], &wx, &wz);
        const double wy = e->h->y + p[k][1];
        const double ao = 0.62 + 0.38 * clampd(p[k][1] / top, 0.0, 1.0);
        const double x = p[k][0] / e->h->w + 0.5, z = p[k][2] / e->h->d + 0.5;
        const double h = p[k][1];
        int mode = ny == 0 ? (fabs(wnx) > 0.5 ? 2 : 1) : 0;
        uint8_t strength = detail;
        double shade = 1.0;
        if (e->finish == TILES) {
            mode = panel_uv((k == 1 || k == 2), k >= 2, 0, 0);
            strength = 245;
            shade = k < 2 ? 0.83 : 1.08;
        } else if (e->finish == FLOOR) {
            mode = panel_uv(x, z, 1, bt->mat != MAT_PLASTER && bt->mat != MAT_WOOD);
            strength = 180;
        } else if (e->finish != PLAIN) {
            const double u = fabs(nx) > 0.5 ? z : x;
            const double vrow = h / bt->h;
            strength = inside ? 74 : 86;
            if (e->finish == BRICK) { mode += 2; strength = 225; }
            if (e->finish == BOARDS || e->finish == PANELS) {
                mode = panel_uv(u, h / top, 1, e->finish == PANELS);
                strength = e->finish == BOARDS ? 190 : 130;
            }
            /* Baked contact shade at slab edges and the corners of rooms. */
            if (fabs(vrow - floor(vrow + 0.5)) < 0.07 || h <= 0.0) shade *= inside ? 0.72 : 0.82;
            if (u < 0.05 || u > 0.95) shade *= inside ? 0.76 : 0.94;
        }
        double o[3];
        for (int c = 0; c < 3; ++c) {
            const double l = inside ? amb_c[c] * 0.62 * (0.75 + 0.25 * ao) + bounce[c] * 0.5
                                    : amb_c[c] * 0.85 * ao + bounce[c] + sun_c[c] * 1.05 * ndl * e->sun;
            o[c] = alb[c] * e->h->var * l * shade;
        }
        const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
        uint8_t *v = bytes_grow(e->vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q16((wx - e->ox) * MAP_POS_UNITS));
        le_wr16(v + 2, (uint16_t)q16(wy * MAP_POS_UNITS));
        le_wr16(v + 4, (uint16_t)q16((wz - e->oz) * MAP_POS_UNITS));
        le_wr16(v + 6, (uint16_t)mode);
        v[8] = c8(lum + (o[0] - lum) * 0.85); v[9] = c8(lum + (o[1] - lum) * 0.85); v[10] = c8(lum + (o[2] - lum) * 0.85);
        v[11] = strength;
        if (wy < *e->ymin) *e->ymin = wy;
        if (wy > *e->ymax) *e->ymax = wy;
    }
    const int ntri = npts - 2;
    for (int t = 0; t < ntri; ++t) {
        uint8_t *ix = bytes_grow(e->ib, 6);
        le_wr16(ix, (uint16_t)base); le_wr16(ix + 2, (uint16_t)(base + 1 + t)); le_wr16(ix + 4, (uint16_t)(base + 2 + t));
        e->tris++;
    }
}

static void quad(HEmit *e, const double p[4][3], double nx, double ny, double nz, const double alb[3], int inside, uint8_t d)
{
    poly(e, p, 4, nx, ny, nz, alb, inside, d);
}

static void hquad(HEmit *e, double x0, double x1, double z0, double z1, double y, int up, const double alb[3], int inside,
                  uint8_t d)
{
    const double p[4][3] = { { x0, y, z0 }, { x1, y, z0 }, { x1, y, z1 }, { x0, y, z1 } };
    quad(e, p, 0, up ? 1 : -1, 0, alb, inside, d);
}

static void wall_rect(HEmit *e, const WallSpec *w, double u0, double u1, double v0, double v1, double depth, int inner,
                      const double alb[3], uint8_t d)
{
    double p[4][3];
    wall_pt(w, u0, v0, depth, p[0]); wall_pt(w, u1, v0, depth, p[1]);
    wall_pt(w, u1, v1, depth, p[2]); wall_pt(w, u0, v1, depth, p[3]);
    quad(e, p, inner ? -w->nx : w->nx, 0.0, inner ? -w->nz : w->nz, alb, inner || w->partition, d);
}

static void emit_wall(HEmit *e, const WallSpec *w, const double out_c[3], const double in_c[3], uint8_t det)
{
    const BType *bt = &k_btypes[e->h->type];
    const int brick = style_of(bt, e->h->type).two_tone == 2 && w->vb < 0.1;
    const int facade = brick ? BRICK : bt->mat == MAT_CONCRETE ? PANELS :
                       bt->mat == MAT_WOOD || bt->mat == MAT_METAL ? BOARDS : PLASTER;
    static const double jamb[3] = { 86, 78, 66 }, lintel[3] = { 65, 59, 52 };
    double s[32][4];
    const int n = wall_solids(w, s);
    const double T = w->t;
    for (int i = 0; i < n; ++i) {
        e->finish = w->partition ? PLASTER : facade;
        wall_rect(e, w, s[i][0], s[i][1], s[i][2], s[i][3], 0.0, 0, w->partition ? in_c : out_c, det);
        e->finish = PLASTER;
        double iu0 = s[i][0], iu1 = s[i][1];
        if (!w->partition) { if (iu0 < T) iu0 = T; if (iu1 > w->len - T) iu1 = w->len - T; }
        const double iv0 = s[i][2] < 0.0 ? 0.0 : s[i][2];
        if (iu1 > iu0) wall_rect(e, w, iu0, iu1, iv0, s[i][3], T, 1, in_c, 40);
    }
    e->finish = PLAIN;
    const double tx = (w->bx - w->ax) / w->len, tz = (w->bz - w->az) / w->len;
    for (int i = 0; i < w->n; ++i) {                     /* reveals */
        double p[4][3];
        const int inside = w->partition;
        wall_pt(w, w->u0[i], w->v0[i], 0, p[0]); wall_pt(w, w->u0[i], w->v0[i], T, p[1]);
        wall_pt(w, w->u0[i], w->v1[i], T, p[2]); wall_pt(w, w->u0[i], w->v1[i], 0, p[3]);
        quad(e, p, tx, 0, tz, jamb, inside, det);
        wall_pt(w, w->u1[i], w->v0[i], T, p[0]); wall_pt(w, w->u1[i], w->v0[i], 0, p[1]);
        wall_pt(w, w->u1[i], w->v1[i], 0, p[2]); wall_pt(w, w->u1[i], w->v1[i], T, p[3]);
        quad(e, p, -tx, 0, -tz, jamb, inside, det);
        if (w->v1[i] < w->vt) {
            wall_pt(w, w->u0[i], w->v1[i], 0, p[0]); wall_pt(w, w->u0[i], w->v1[i], T, p[1]);
            wall_pt(w, w->u1[i], w->v1[i], T, p[2]); wall_pt(w, w->u1[i], w->v1[i], 0, p[3]);
            quad(e, p, 0, -1, 0, lintel, inside, det);
        }
        if (w->v0[i] > w->vb + 0.01 && w->kind[i] == OPEN_WINDOW) {
            wall_pt(w, w->u0[i], w->v0[i], 0, p[0]); wall_pt(w, w->u1[i], w->v0[i], 0, p[1]);
            wall_pt(w, w->u1[i], w->v0[i], T, p[2]); wall_pt(w, w->u0[i], w->v0[i], T, p[3]);
            quad(e, p, 0, 1, 0, out_c, inside, det);
        }
    }
}

/* Flat roof surface (outer extents) minus the hatch over the last flight. */
static int roof_rects(const House *h, double out[4][4])
{
    const BType *bt = &k_btypes[h->type];
    double r[4][4];
    const int n = slab_rects_k(h, bt->storeys, r);
    const double T = HOUSE_WALL_T, W = h->w, D = h->d;
    for (int i = 0; i < n; ++i) {                     /* stretch interior edges out to the outer walls */
        out[i][0] = r[i][0] <= -W / 2 + T + 0.01 ? -W / 2 : r[i][0];
        out[i][1] = r[i][1] >= W / 2 - T - 0.01 ? W / 2 : r[i][1];
        out[i][2] = r[i][2] <= -D / 2 + T + 0.01 ? -D / 2 : r[i][2];
        out[i][3] = r[i][3] >= D / 2 - T - 0.01 ? D / 2 : r[i][3];
    }
    return n;
}

static void emit_roof(HEmit *e, const BType *bt, int lod, const double wall_c[3], const double roof_c[3],
                      const double wood_c[3], uint8_t det)
{
    const House *h = e->h;
    const double W = h->w, D = h->d, TOP = top_of(bt);
    if (bt->roof == ROOF_FLAT) {
        const double rt = TOP + 0.15, pt = TOP + HOUSE_PARAPET, in = 0.2;
        double r[4][4];
        const int n = roof_rects(h, r);
        for (int i = 0; i < n; ++i) hquad(e, r[i][0], r[i][1], r[i][2], r[i][3], rt, 1, roof_c, 0, 50);
        for (int k = 0; k < 4; ++k) {                        /* parapet: outer faces (+ inner at LOD0) */
            WallSpec w;
            wall_spec(h, 0, k, &w);
            wall_rect(e, &w, 0.0, w.len, TOP, pt, 0.0, 0, wall_c, det);
            if (lod == 0) {
                double p[4][3];
                wall_pt(&w, in, rt, in, p[0]); wall_pt(&w, w.len - in, rt, in, p[1]);
                wall_pt(&w, w.len - in, pt, in, p[2]); wall_pt(&w, in, pt, in, p[3]);
                quad(e, p, -w.nx, 0, -w.nz, wall_c, 0, det);
            }
        }
        return;
    }
    if (bt->roof == ROOF_ARCH_Z) {                        /* barrel roof along z: a half ellipse across x */
        const int na = lod == 0 ? 8 : 4;
        const double R = ARCH_RISE * W, ov = 0.3, z0 = -D / 2 - ov, z1 = D / 2 + ov;
        for (int i = 0; i < na; ++i) {
            const double a0 = 3.14159265358979 * i / na, a1 = 3.14159265358979 * (i + 1) / na;
            const double x0 = -(W / 2 + ov) * cos(a0), y0 = TOP - ov * 0.5 + (R + ov * 0.5) * sin(a0);
            const double x1 = -(W / 2 + ov) * cos(a1), y1 = TOP - ov * 0.5 + (R + ov * 0.5) * sin(a1);
            double nx = -(y1 - y0), ny = x1 - x0;
            const double nl = sqrt(nx * nx + ny * ny);
            nx /= nl; ny /= nl;
            const double top[4][3] = { { x0, y0, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x0, y0, z1 } };
            quad(e, top, nx, ny, 0, roof_c, 0, 50);
            if (lod == 0) {
                double un[4][3];
                memcpy(un, top, sizeof un);
                for (int k = 0; k < 4; ++k) un[k][1] -= 0.08;
                quad(e, un, -nx, -ny, 0, wood_c, 1, 40);
            }
            for (int side = -1; side <= 1; side += 2) {     /* end walls: a fan under the arch */
                const double z = side * D / 2, xa = -(W / 2) * cos(a0), ya = TOP + R * sin(a0);
                const double xb = -(W / 2) * cos(a1), yb = TOP + R * sin(a1);
                const double g[4][3] = { { 0, TOP, z }, { xa, ya, z }, { xb, yb, z }, { 0, 0, 0 } };
                poly(e, g, 3, 0, 0, side, wall_c, 0, det);
            }
        }
        return;
    }
    const int along_x = bt->roof == ROOF_GABLE_X;         /* ridge along local x: eaves front/back */
    const double span = along_x ? D : W, len = along_x ? W : D;
    const double rise = HOUSE_RISE * span * 0.5, slope = rise / (span * 0.5);
    const double ye = TOP - HOUSE_EAVES * slope, ny = 1.0 / sqrt(1.0 + slope * slope), nh = slope * ny;
    const double l0 = -len / 2 - HOUSE_GABLE_OVER, l1 = len / 2 + HOUSE_GABLE_OVER;
    for (int side = -1; side <= 1; side += 2) {
        const double e0 = side * (span / 2 + HOUSE_EAVES);
        double top[4][3], un[4][3];
        if (along_x) {
            const double a[4][3] = { { l0, ye, e0 }, { l1, ye, e0 }, { l1, TOP + rise, 0 }, { l0, TOP + rise, 0 } };
            memcpy(top, a, sizeof top);
        } else {
            const double a[4][3] = { { e0, ye, l0 }, { e0, ye, l1 }, { 0, TOP + rise, l1 }, { 0, TOP + rise, l0 } };
            memcpy(top, a, sizeof top);
        }
        e->finish = TILES;
        quad(e, top, along_x ? 0 : side * nh, ny, along_x ? side * nh : 0, roof_c, 0, 50);
        e->finish = PLAIN;
        if (lod == 0) {
            memcpy(un, top, sizeof un);
            for (int k = 0; k < 4; ++k) un[k][1] -= 0.08;
            quad(e, un, along_x ? 0 : -side * nh, -ny, along_x ? -side * nh : 0, wood_c, 1, 40);
        }
        /* gable triangle on the wall at this end of the ridge */
        double g[4][3];
        if (along_x) {
            const double x = side * W / 2;
            const double a[4][3] = { { x, TOP, -D / 2 }, { x, TOP, D / 2 }, { x, TOP + rise, 0 }, { 0, 0, 0 } };
            memcpy(g, a, sizeof g);
            poly(e, g, 3, side, 0, 0, wall_c, 0, det);
        } else {
            const double z = side * D / 2;
            const double a[4][3] = { { -W / 2, TOP, z }, { W / 2, TOP, z }, { 0, TOP + rise, z }, { 0, 0, 0 } };
            memcpy(g, a, sizeof g);
            poly(e, g, 3, 0, 0, side, wall_c, 0, det);
        }
    }
}

uint32_t house_emit(const Map *m, const House *h, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                    double *ymin, double *ymax)
{
    static const double inner_c[3] = { 0xB0, 0xA8, 0x96 }, wood[3] = { 0x6B, 0x4E, 0x32 }, voidc[3] = { 0x2B, 0x2B, 0x28 };
    static const double timber[3] = { 161, 121, 84 }, cement[3] = { 149, 145, 137 };
    static const double stair_c[3] = { 0xA2, 0x9F, 0x96 };            /* concrete stairs */
    const BType *bt = &k_btypes[h->type];
    const double *floor_c = bt->mat == MAT_WOOD || bt->mat == MAT_PLASTER ? timber : cement;
    const int own_wall = bt->wall_rgb[0] + bt->wall_rgb[1] + bt->wall_rgb[2] > 0.0;
    const int own_roof = bt->roof_rgb[0] + bt->roof_rgb[1] + bt->roof_rgb[2] > 0.0;
    const double *wall_c = own_wall ? bt->wall_rgb : k_wall_rgb[bt->mat][h->wall_style];
    const double *roof_c = own_roof ? bt->roof_rgb : k_roof_rgb[h->roof_style];
    const double *in_c = bt->mat == MAT_WOOD ? wall_c : inner_c;
    /* Per-storey facade colour: darker base storey, lighthouse stripes; trim bands lighter or darker than the wall. */
    static const double brick_c[3] = { 0x8A, 0x5C, 0x46 }, base_c[3] = { 0x6A, 0x68, 0x62 }, sill_c[3] = { 0xC8, 0xC4, 0xB8 };
    const OldStyle st = style_of(bt, h->type);
    double storey_c[5][3], trim_c[3];
    for (int s = 0; s < 5; ++s)
        for (int c = 0; c < 3; ++c) {
            double v = wall_c[c];
            if (bt->stripe && (s & 1)) v = bt->stripe_rgb[c];
            if (st.two_tone == 1 && s == 0) v *= 0.78;
            if (st.two_tone == 2 && s == 0) v = brick_c[c];
            storey_c[s][c] = v;
        }
    {
        const double lum = 0.30 * wall_c[0] + 0.59 * wall_c[1] + 0.11 * wall_c[2];
        for (int c = 0; c < 3; ++c) { const double v = wall_c[c] * (lum > 150.0 ? 0.72 : 1.28); trim_c[c] = v > 245.0 ? 245.0 : v; }
    }
    const uint8_t det = bt->mat == MAT_METAL ? 30 : (bt->mat == MAT_WOOD ? 60 : (bt->mat == MAT_CONCRETE ? 80 : 70));
    HEmit e = { vb, ib, v0, 0, ox, oz, ymin, ymax, h, 1.0, PLAIN };
    {
        int xi = (int)(h->x / HM_STEP_M + 0.5), zi = (int)(h->z / HM_STEP_M + 0.5);
        xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
        zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
        e.sun = m->shadow[zi * HM_N + xi] > 0.0f ? m->shadow[zi * HM_N + xi] : 0.35;
    }
    const double W = h->w, D = h->d, T = HOUSE_WALL_T, H = bt->h, TOP = top_of(bt);
    const double ix0 = -W / 2 + T, ix1 = W / 2 - T, iz0 = -D / 2 + T, iz1 = D / 2 - T;

    if (lod == 0) {
        for (int s = 0; s < bt->storeys; ++s)
            for (int k = 0; k < 4; ++k) {
                WallSpec w;
                wall_spec(h, s, k, &w);
                emit_wall(&e, &w, storey_c[s], in_c, det);
            }
        if (st.base)                                                            /* dark concrete base course */
            for (int k = 0; k < 4; ++k) {
                WallSpec w;
                wall_spec(h, 0, k, &w);
                const double o = 0.06, yt = 0.55;
                double p[4][3];
                wall_pt(&w, -o, -HOUSE_SINK, -o, p[0]); wall_pt(&w, w.len + o, -HOUSE_SINK, -o, p[1]);
                wall_pt(&w, w.len + o, yt, -o, p[2]); wall_pt(&w, -o, yt, -o, p[3]);
                quad(&e, p, w.nx, 0, w.nz, base_c, 0, det);
                wall_pt(&w, -o, yt, -o, p[0]); wall_pt(&w, w.len + o, yt, -o, p[1]);
                wall_pt(&w, w.len + o, yt, 0.0, p[2]); wall_pt(&w, -o, yt, 0.0, p[3]);
                quad(&e, p, 0, 1, 0, base_c, 0, det);
            }
        if (st.details)                                                         /* window sills, front-door canopies */
            for (int s = 0; s < bt->storeys; ++s)
                for (int k = 0; k < 4; ++k) {
                    WallSpec w;
                    wall_spec(h, s, k, &w);
                    for (int i = 0; i < w.n; ++i) {
                        double p[4][3];
                        if (w.kind[i] == OPEN_WINDOW && w.v0[i] > s * H + 0.3) {
                            const double u0 = w.u0[i] - 0.08, u1 = w.u1[i] + 0.08, y = w.v0[i], d = 0.13;
                            wall_pt(&w, u0, y, -d, p[0]); wall_pt(&w, u1, y, -d, p[1]); wall_pt(&w, u1, y, 0.0, p[2]); wall_pt(&w, u0, y, 0.0, p[3]);
                            quad(&e, p, 0, 1, 0, sill_c, 0, det);
                            wall_pt(&w, u0, y - 0.07, -d, p[0]); wall_pt(&w, u1, y - 0.07, -d, p[1]); wall_pt(&w, u1, y, -d, p[2]); wall_pt(&w, u0, y, -d, p[3]);
                            quad(&e, p, w.nx, 0, w.nz, sill_c, 0, det);
                        } else if (w.kind[i] == OPEN_DOOR && s == 0 && k == 0) {
                            const double u0 = w.u0[i] - 0.35, u1 = w.u1[i] + 0.35, y = w.v1[i] + 0.25, d = 0.75;
                            wall_pt(&w, u0, y, -d, p[0]); wall_pt(&w, u1, y, -d, p[1]); wall_pt(&w, u1, y, 0.0, p[2]); wall_pt(&w, u0, y, 0.0, p[3]);
                            quad(&e, p, 0, 1, 0, trim_c, 0, det);
                            wall_pt(&w, u0, y - 0.12, -d, p[0]); wall_pt(&w, u1, y - 0.12, -d, p[1]); wall_pt(&w, u1, y, -d, p[2]); wall_pt(&w, u0, y, -d, p[3]);
                            quad(&e, p, w.nx, 0, w.nz, trim_c, 0, det);
                        }
                    }
                }
        if (st.trim)                                                            /* slab / eaves trim bands */
            for (int s = 1; s <= bt->storeys; ++s) {
                const double yb = s * H - 0.14, yt = s * H + 0.1, o = 0.09;
                for (int k = 0; k < 4; ++k) {
                    WallSpec w;
                    wall_spec(h, 0, k, &w);
                    double p[4][3];
                    wall_pt(&w, -o, yb, -o, p[0]); wall_pt(&w, w.len + o, yb, -o, p[1]);
                    wall_pt(&w, w.len + o, yt, -o, p[2]); wall_pt(&w, -o, yt, -o, p[3]);
                    quad(&e, p, w.nx, 0, w.nz, trim_c, 0, det);
                    wall_pt(&w, -o, yt, -o, p[0]); wall_pt(&w, w.len + o, yt, -o, p[1]);
                    wall_pt(&w, w.len + o, yt, 0.0, p[2]); wall_pt(&w, -o, yt, 0.0, p[3]);
                    quad(&e, p, 0, 1, 0, trim_c, 0, det);
                }
            }
        WallSpec pw;
        if (partition_spec(h, &pw)) emit_wall(&e, &pw, wall_c, in_c, det);
        e.finish = FLOOR;
        hquad(&e, ix0, ix1, iz0, iz1, 0.04, 1, floor_c, 1, 60);                 /* ground floor */
        e.finish = PLAIN;
        {
            double r[4][4];
            const int n = slab_rects_k(h, bt->storeys, r);                       /* top ceiling (minus a roof hatch) */
            for (int i = 0; i < n; ++i) hquad(&e, r[i][0], r[i][1], r[i][2], r[i][3], TOP, 0, in_c, 1, 30);
        }
        for (int k = 1; k < bt->storeys; ++k) {                                  /* upper floors */
            double r[4][4];
            const int n = slab_rects_k(h, k, r);
            for (int i = 0; i < n; ++i) {
                e.finish = FLOOR;
                hquad(&e, r[i][0], r[i][1], r[i][2], r[i][3], k * H, 1, floor_c, 1, 60);
                e.finish = PLAIN;
                hquad(&e, r[i][0], r[i][1], r[i][2], r[i][3], k * H - HOUSE_SLAB_T, 0, in_c, 1, 30);
            }
        }
        if (bt->stairs) {
            /* Solid concrete flights (as in the reference buildings): treads + risers, both sides closed down to the
             * floor the flight stands on, a closed back end, and a metal handrail on the open side. */
            static const double rail_c[3] = { 0x3E, 0x40, 0x42 };
            const double *st_c = bt->mat == MAT_WOOD ? wood : stair_c;
            StairGeo g;
            stair_geo(h, &g);
            for (int k = 0; k < flights(bt); ++k) {
                const int up_z = !(k & 1);                                    /* lane 0 climbs towards +z */
                const double dir = up_z ? -1.0 : 1.0;                        /* riser normal: towards the approach */
                double x0 = 0, x1 = 0, z0 = 0, z1 = 0, yb = 0, yt = 0;
                for (int i = 0; i < g.steps; ++i) {
                    stair_step(h, &g, k, i, &x0, &x1, &z0, &z1, &yb, &yt);
                    hquad(&e, x0, x1, z0, z1, yt, 1, st_c, 1, 50);
                    const double zr = up_z ? z0 : z1, yr = yt - H / g.steps;
                    const double riser[4][3] = { { x0, yr, zr }, { x1, yr, zr }, { x1, yt, zr }, { x0, yt, zr } };
                    quad(&e, riser, 0, 0, dir, st_c, 1, 45);
                }
                double lx0, lx1;
                lane_rect(&g, k & 1, &lx0, &lx1);
                const double base = k * H, za = g.z0, zb = g.z0 + g.len, top = base + H, first = base + H / g.steps;
                const double ylo_a = up_z ? first : top, ylo_b = up_z ? top : first;   /* nose line at za / zb */
                for (int sd = 0; sd < 2; ++sd) {                           /* closed sides (sloped along the noses) */
                    const double sx = sd ? lx1 : lx0, nx = sd ? 1.0 : -1.0;
                    const double side[4][3] = { { sx, base, za }, { sx, base, zb }, { sx, ylo_b, zb }, { sx, ylo_a, za } };
                    quad(&e, side, nx, 0, 0, st_c, 1, 40);
                }
                {                                                          /* back end: the high end of the flight */
                    const double ze = up_z ? zb : za, ne = up_z ? 1.0 : -1.0;
                    const double back[4][3] = { { lx0, base, ze }, { lx1, base, ze }, { lx1, top, ze }, { lx0, top, ze } };
                    quad(&e, back, 0, 0, ne, st_c, 1, 40);
                }
                {                                                          /* handrail 0.9 m above the noses, open side */
                    const double rx = (k & 1) ? lx0 + 0.04 : lx1 - 0.04, rn = (k & 1) ? -1.0 : 1.0;
                    const double ra = ylo_a + 0.85, rb = ylo_b + 0.85;
                    const double rail[4][3] = { { rx, ra, za }, { rx, rb, zb }, { rx, rb + 0.07, zb }, { rx, ra + 0.07, za } };
                    quad(&e, rail, rn, 0, 0, rail_c, 1, 20);         /* world meshes are drawn double-sided */
                    const int np = (int)(g.len / 1.2) + 1;           /* posts about every 1.2 m */
                    for (int q = 0; q <= np; ++q) {
                        const double f = (double)q / np, pz = za + (zb - za) * f, py = ylo_a + (ylo_b - ylo_a) * f;
                        const double post[4][3] = { { rx, py, pz - 0.03 }, { rx, py, pz + 0.03 }, { rx, py + 0.88, pz + 0.03 }, { rx, py + 0.88, pz - 0.03 } };
                        quad(&e, post, rn, 0, 0, rail_c, 1, 20);
                    }
                }
            }
        }
    } else {
        for (int k = 0; k < 4; ++k) {                    /* closed box + dark openings */
            WallSpec w;
            wall_spec(h, 0, k, &w);
            if (st.two_tone || bt->stripe) {
                for (int s = 0; s < bt->storeys; ++s)
                    wall_rect(&e, &w, 0.0, w.len, s == 0 ? -HOUSE_SINK : s * H, (s + 1) * H, 0.0, 0, storey_c[s], det);
            } else {
                wall_rect(&e, &w, 0.0, w.len, -HOUSE_SINK, TOP, 0.0, 0, wall_c, det);
            }
            for (int s = 0; s < bt->storeys; ++s) {
                WallSpec ws;
                wall_spec(h, s, k, &ws);
                for (int i = 0; i < ws.n; ++i) {
                    if (ws.kind[i] == OPEN_WINDOW) continue;         /* far away: doorways only (chunk LOD1 cap) */
                    double p[4][3];
                    wall_pt(&ws, ws.u0[i], ws.v0[i], -0.03, p[0]); wall_pt(&ws, ws.u1[i], ws.v0[i], -0.03, p[1]);
                    wall_pt(&ws, ws.u1[i], ws.v1[i], -0.03, p[2]); wall_pt(&ws, ws.u0[i], ws.v1[i], -0.03, p[3]);
                    quad(&e, p, ws.nx, 0, ws.nz, voidc, 1, 0);
                }
            }
        }
    }
    emit_roof(&e, bt, lod, wall_c, roof_c, wood, det);
    return e.tris;
}

/* ---- Colliders + doors ---------------------------------------------------------- */

static int16_t cq(double v)
{
    v *= MAP_COLL_UNITS;
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}

/* Box from two house-local xz corners and a y range above the floor. */
static void local_box(Bytes *b, const House *h, double lx0, double lz0, double lx1, double lz1, double y0, double y1,
                      uint8_t flags, uint16_t owner)
{
    double ax, az, bx, bz;
    house_to_world(h, lx0, lz0, &ax, &az);
    house_to_world(h, lx1, lz1, &bx, &bz);
    uint8_t *e = bytes_grow(b, MAP_COLLIDER_SIZE);
    le_wr16(e + MCL_MINX, (uint16_t)cq(ax < bx ? ax : bx)); le_wr16(e + MCL_MINY, (uint16_t)cq(h->y + y0));
    le_wr16(e + MCL_MINZ, (uint16_t)cq(az < bz ? az : bz));
    le_wr16(e + MCL_MAXX, (uint16_t)cq(ax < bx ? bx : ax)); le_wr16(e + MCL_MAXY, (uint16_t)cq(h->y + y1));
    le_wr16(e + MCL_MAXZ, (uint16_t)cq(az < bz ? bz : az));
    e[MCL_TYPE] = MAP_COLL_BOX;
    e[MCL_FLAGS] = flags;
    le_wr16(e + MCL_OWNER, owner);
}

static int dir_code(double dx, double dz)
{
    if (dx > 0.5) return 0;
    if (dz > 0.5) return 1;
    if (dx < -0.5) return 2;
    return 3;
}

static void wall_colliders(Bytes *coll, const House *h, int hi, const WallSpec *w, DoorRec *doors, int *ndoors)
{
    double s[32][4];
    const int n = wall_solids(w, s);
    const double tx = (w->bx - w->ax) / w->len, tz = (w->bz - w->az) / w->len;
    for (int j = 0; j < n; ++j) {
        const double lx0 = w->ax + tx * s[j][0], lz0 = w->az + tz * s[j][0];
        const double lx1 = w->ax + tx * s[j][1] - w->nx * w->t, lz1 = w->az + tz * s[j][1] - w->nz * w->t;
        local_box(coll, h, lx0, lz0, lx1, lz1, s[j][2], s[j][3], MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
    }
    for (int i = 0; i < w->n; ++i) {
        if (w->kind[i] == OPEN_WINDOW) {
            /* Camera-only pane: shots and sight pass, the third-person camera stays in the room. */
            const double wx0 = w->ax + tx * w->u0[i], wz0 = w->az + tz * w->u0[i];
            const double wx1 = w->ax + tx * w->u1[i] - w->nx * w->t, wz1 = w->az + tz * w->u1[i] - w->nz * w->t;
            local_box(coll, h, wx0, wz0, wx1, wz1, w->v0[i], w->v1[i], MAP_COLL_CAMERA, (uint16_t)hi);
            continue;
        }
        if (w->kind[i] != OPEN_DOOR || *ndoors >= (int)MAP_MAX_DOORS) continue;
        DoorRec *d = &doors[*ndoors];
        const double lx0 = w->ax + tx * w->u0[i], lz0 = w->az + tz * w->u0[i];
        const double lx1 = w->ax + tx * w->u1[i] - w->nx * w->t, lz1 = w->az + tz * w->u1[i] - w->nz * w->t;
        d->coll = coll->size / MAP_COLLIDER_SIZE;
        local_box(coll, h, lx0, lz0, lx1, lz1, w->v0[i], w->v1[i],
                  MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_DOOR, (uint16_t)*ndoors);
        /* Hinge at the u0 jamb near the inner face; closed along the wall, open into the room. */
        const double hu = w->u0[i] + 0.01, depth = w->t - 0.03;
        house_to_world(h, w->ax + tx * hu - w->nx * depth, w->az + tz * hu - w->nz * depth, &d->hx, &d->hz);
        House r0 = *h;
        r0.x = 0.0; r0.z = 0.0;
        double cx, cz, ox, oz;
        house_to_world(&r0, tx, tz, &cx, &cz);
        house_to_world(&r0, -w->nx, -w->nz, &ox, &oz);
        d->dir_closed = dir_code(cx, cz);
        d->dir_open = dir_code(ox, oz);
        d->y = h->y + w->v0[i] + 0.01;
        d->w = (w->u1[i] - w->u0[i]) - 0.02;
        d->h = (w->v1[i] - w->v0[i]) - 0.02;
        d->house = hi;
        ++*ndoors;
    }
}

void building_colliders(const Map *m, Bytes *coll, DoorRec *doors, int *ndoors)
{
    *ndoors = 0;
    /* Compound perimeter pieces (owner none: walls belong to no building). */
    for (int i = 0; i < m->nwalls; ++i) {
        const double *w = m->walls[i];
        uint8_t *e = bytes_grow(coll, MAP_COLLIDER_SIZE);
        le_wr16(e + MCL_MINX, (uint16_t)cq(w[0])); le_wr16(e + MCL_MINY, (uint16_t)cq(m->wall_y - 0.3));
        le_wr16(e + MCL_MINZ, (uint16_t)cq(w[1]));
        le_wr16(e + MCL_MAXX, (uint16_t)cq(w[2])); le_wr16(e + MCL_MAXY, (uint16_t)cq(m->wall_y + COMP_WALL_H));
        le_wr16(e + MCL_MAXZ, (uint16_t)cq(w[3]));
        e[MCL_TYPE] = MAP_COLL_BOX;
        e[MCL_FLAGS] = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA;
        le_wr16(e + MCL_OWNER, MAP_COLL_OWNER_NONE);
    }
    for (int hi = 0; hi < m->nhouses; ++hi) {
        const House *h = &m->houses[hi];
        const BType *bt = &k_btypes[h->type];
        for (int s = 0; s < bt->storeys; ++s)
            for (int k = 0; k < 4; ++k) {
                WallSpec w;
                wall_spec(h, s, k, &w);
                wall_colliders(coll, h, hi, &w, doors, ndoors);
            }
        WallSpec pw;
        if (partition_spec(h, &pw)) wall_colliders(coll, h, hi, &pw, doors, ndoors);
        const double H = bt->h, TOP = top_of(bt);
        for (int k = 1; k < bt->storeys; ++k) {
            double r[4][4];
            const int n = slab_rects_k(h, k, r);
            for (int i = 0; i < n; ++i)
                local_box(coll, h, r[i][0], r[i][2], r[i][1], r[i][3], k * H - HOUSE_SLAB_T, k * H,
                          MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_FLOOR, (uint16_t)hi);
        }
        if (bt->stairs) {
            StairGeo g;
            stair_geo(h, &g);
            for (int k = 0; k < flights(bt); ++k)
                for (int i = 0; i < g.steps; ++i) {
                    double x0, x1, z0, z1, yb, yt;
                    stair_step(h, &g, k, i, &x0, &x1, &z0, &z1, &yb, &yt);
                    local_box(coll, h, x0, z0, x1, z1, yb, yt, MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_FLOOR, (uint16_t)hi);
                }
        }
        /* Roof: flat slab, or two stacked boxes under a gable (SHOT | CAMERA: also the camera's ceiling). */
        double hx, hz;
        house_half(h, 1, &hx, &hz);
        const double W = h->w, D = h->d;
        if (bt->roof == ROOF_FLAT) {
            double r[4][4];
            const int n = roof_rects(h, r);
            for (int i = 0; i < n; ++i)
                local_box(coll, h, r[i][0], r[i][2], r[i][1], r[i][3], TOP, TOP + 0.15,
                          (uint8_t)(MAP_COLL_SHOT | MAP_COLL_CAMERA | (bt->roof_access ? MAP_COLL_MOVE | MAP_COLL_FLOOR : 0)), (uint16_t)hi);
            if (bt->roof_access) {                                   /* parapets: you cannot walk off the roof */
                const double t = HOUSE_WALL_T, pt = TOP + HOUSE_PARAPET + 0.25;
                local_box(coll, h, -W / 2, -D / 2, W / 2, -D / 2 + t, TOP, pt, MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
                local_box(coll, h, -W / 2, D / 2 - t, W / 2, D / 2, TOP, pt, MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
                local_box(coll, h, -W / 2, -D / 2, -W / 2 + t, D / 2, TOP, pt, MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
                local_box(coll, h, W / 2 - t, -D / 2, W / 2, D / 2, TOP, pt, MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
            }
        } else if (bt->roof == ROOF_ARCH_Z) {
            const double R = ARCH_RISE * W, lw = W / 2 + 0.3, ld = D / 2 + 0.3;
            local_box(coll, h, -lw, -ld, lw, ld, TOP, TOP + R * 0.5, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
            local_box(coll, h, -lw * 0.87, -ld, lw * 0.87, ld, TOP + R * 0.5, TOP + R * 0.87, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
            local_box(coll, h, -lw * 0.5, -ld, lw * 0.5, ld, TOP + R * 0.87, TOP + R, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
        } else {
            const int along_x = bt->roof == ROOF_GABLE_X;
            const double span = along_x ? D : W, rise = HOUSE_RISE * span * 0.5;
            const double lw = along_x ? W / 2 + HOUSE_GABLE_OVER : W / 2 + HOUSE_EAVES;
            const double ld = along_x ? D / 2 + HOUSE_EAVES : D / 2 + HOUSE_GABLE_OVER;
            local_box(coll, h, -lw, -ld, lw, ld, TOP, TOP + rise * 0.5, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
            const double uw = along_x ? lw : lw * 0.5, ud = along_x ? ld * 0.5 : ld;
            local_box(coll, h, -uw, -ud, uw, ud, TOP + rise * 0.5, TOP + rise, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)hi);
        }
    }
}
