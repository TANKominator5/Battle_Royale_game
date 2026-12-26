/*
 * Survive Royale - live map and minimap (user after M31).
 *
 * The island picture (terrain colours, water, forest) is baked into the UI
 * texture (ui.bin v4, UI_MAP_*). Roads, buildings and the military compound
 * are drawn on top as crisp vector shapes from the map data (prepared once at
 * load: road polylines simplified to straight runs). Live marks: the player
 * (an arrow pointing where the view faces), the helicopter route and the
 * helicopter, and the player's own marker. North (-Z) is up on both maps.
 *
 * Minimap: MINIMAP_RANGE_M around the player, in the box MINIMAP_* (the
 * map is clipped to the box). Full map: a square fitted to the height of
 * the landscape display. Bots are never shown.
 * All quads go into the UI batch (one texture); nothing is allocated.
 */
#ifndef SR_MAPUI_H
#define SR_MAPUI_H

#include <stdint.h>

#include "ui/batch.h"
#include "world/map.h"

#define MAPUI_MAX_SEGS 1024

typedef struct MapUi {
    int   ready;
    int   nseg;
    float seg[MAPUI_MAX_SEGS][4];          /* road runs: x0, z0, x1, z1 (metres) */
    int   nhouse;
    float house[MAP_MAX_HOUSES][4];        /* footprints: x0, z0, x1, z1 */
    int   nwall;
    uint8_t gate_seg[MAPUI_MAX_SEGS];      /* stop these runs flush with a gate */
    float wall[96][4];                     /* perimeter runs, separated at gates */
    int   comp;                            /* fallback label */
    float comp_x, comp_z, comp_r;
    int   ntown;
    float town[MAP_MAX_SITES][3];          /* x, z, r */
} MapUi;

typedef struct MapMarks {
    float px, pz, yaw;                     /* the player (or the helicopter seat), heading degrees, 0 = north */
    int   player;                          /* draw the player arrow */
    int   marker;                          /* the player's marker */
    float mx, mz;
    int   flight;                          /* the helicopter route ... */
    float fx0, fz0, fx1, fz1;
    float hx, hz;                          /* ... and where the helicopter is */
} MapMarks;

typedef struct MapView {
    float zoom, x, y;                      /* zoom and screen position of the map's northwest corner */
} MapView;

void mapui_build(MapUi *m, const World *w);

/* Minimap quads, clipped to the box in code (no scissor, no extra flush). */
void mapui_minimap(Batch *b, int32_t w, int32_t h, const MapUi *m, const MapMarks *k);
/* The minimap box in framebuffer pixels for glScissor (origin bottom-left). */
void mapui_minimap_px(int32_t w, int32_t h, int out[4]);
/* Full map: the island, grid, roads, buildings, marks and marker hint. */
void mapui_full(Batch *b, int32_t w, int32_t h, const MapUi *m, const MapMarks *k, const MapView *view);
/* Keep the point under the old touch centre under the new centre, within the map edges. */
void mapui_full_gesture(MapView *view, float from_x, float from_y, float to_x, float to_y, float scale);
/* Full map: reference-unit point -> world metres; 0 if outside the visible map. */
int mapui_full_to_world(const MapView *view, float sx, float sy, float *wx, float *wz);

#endif /* SR_MAPUI_H */
