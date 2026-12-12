/*
 * Survive Royale - bot navigation graph (M24). Built at load from baked data
 * only (no generation): road polylines sampled every NAV_ROAD_STEP points,
 * joined where roads meet, plus every site centre linked to the road nodes
 * around it. The baker guarantees every town and the compound are connected
 * by road, so long trips follow the roads round lakes and steep ground.
 * A* over <= NAV_MAX nodes; paths are short arrays of node indices.
 */
#ifndef SR_NAV_H
#define SR_NAV_H

#include <stdint.h>

#include "world/map.h"

#define NAV_MAX       640   /* the hand-made island has ~8 km of road */
#define NAV_LINKS     6
#define NAV_PATH_MAX  96

typedef struct Nav {
    int      n;
    float    x[NAV_MAX], z[NAV_MAX];
    uint16_t link[NAV_MAX][NAV_LINKS];
    uint8_t  nlink[NAV_MAX];
    int      site_node[MAP_MAX_SITES];
} Nav;

void nav_build(Nav *nv, const World *w);
int  nav_nearest(const Nav *nv, float x, float z);
/* Path of node indices from node a to node b (inclusive); returns its length (0 = none). */
int  nav_path(const Nav *nv, int a, int b, uint16_t *out, int cap);

#endif /* SR_NAV_H */
