/* Survive Royale - bot navigation graph (see nav.h). */
#include "game/nav.h"

#include <math.h>
#include <string.h>

#define NAV_ROAD_STEP 5          /* every 5th road point: ~20 m */

static void link2(Nav *nv, int a, int b)
{
    if (a == b || a < 0 || b < 0) return;
    for (int k = 0; k < nv->nlink[a]; ++k) if (nv->link[a][k] == b) return;
    if (nv->nlink[a] < NAV_LINKS) nv->link[a][nv->nlink[a]++] = (uint16_t)b;
    if (nv->nlink[b] < NAV_LINKS) nv->link[b][nv->nlink[b]++] = (uint16_t)a;
}

static int add(Nav *nv, float x, float z)
{
    if (nv->n >= NAV_MAX) return -1;
    nv->x[nv->n] = x;
    nv->z[nv->n] = z;
    nv->nlink[nv->n] = 0;
    return nv->n++;
}

void nav_build(Nav *nv, const World *w)
{
    memset(nv, 0, sizeof *nv);
    int road_first[256], road_last[256];
    for (int r = 0; r < 256; ++r) road_first[r] = road_last[r] = -1;
    /* Road polylines, sampled; the last point of each road is kept. */
    int prev = -1, prev_road = -1;
    for (int i = 0; i < w->nroad_pts; ++i) {
        const int rid = w->road_id[i];
        const int last = i + 1 >= w->nroad_pts || w->road_id[i + 1] != rid;
        if (rid != prev_road) prev = -1;
        if (prev >= 0 && !last && (i % NAV_ROAD_STEP) != 0) continue;
        const int k = add(nv, w->road_x[i], w->road_z[i]);
        if (k < 0) break;
        if (prev >= 0) link2(nv, prev, k);
        if (road_first[rid] < 0) road_first[rid] = k;
        road_last[rid] = k;
        prev = k;
        prev_road = rid;
    }
    const int nroad = nv->n;
    /* Junctions: nodes of different roads close together. */
    for (int a = 0; a < nroad; ++a)
        for (int b = a + 1; b < nroad; ++b) {
            const float dx = nv->x[a] - nv->x[b], dz = nv->z[a] - nv->z[b];
            if (dx * dx + dz * dz < 14.0f * 14.0f) link2(nv, a, b);
        }
    /* Sites: linked to the road nodes round them (and at least the nearest). */
    for (int s = 0; s < w->nsites; ++s) {
        const MapSite *si = &w->sites[s];
        const int k = add(nv, si->x, si->z);
        nv->site_node[s] = k;
        if (k < 0) continue;
        int nearest = -1;
        float nd = 1e12f;
        for (int a = 0; a < nroad; ++a) {
            const float dx = nv->x[a] - si->x, dz = nv->z[a] - si->z, dd = dx * dx + dz * dz;
            if (dd < (si->r + 20.0f) * (si->r + 20.0f)) link2(nv, a, k);
            if (dd < nd) { nd = dd; nearest = a; }
        }
        if (!nv->nlink[k]) link2(nv, nearest, k);
    }
    (void)road_first; (void)road_last;
}

int nav_nearest(const Nav *nv, float x, float z)
{
    int best = -1;
    float bd = 1e12f;
    for (int i = 0; i < nv->n; ++i) {
        const float dx = nv->x[i] - x, dz = nv->z[i] - z, dd = dx * dx + dz * dz;
        if (dd < bd) { bd = dd; best = i; }
    }
    return best;
}

int nav_path(const Nav *nv, int a, int b, uint16_t *out, int cap)
{
    if (a < 0 || b < 0 || a >= nv->n || b >= nv->n) return 0;
    static float g[NAV_MAX], f[NAV_MAX];
    static int16_t from[NAV_MAX];
    static uint8_t state[NAV_MAX];                         /* 0 new, 1 open, 2 closed */
    for (int i = 0; i < nv->n; ++i) { g[i] = 1e30f; state[i] = 0; from[i] = -1; }
    g[a] = 0.0f;
    f[a] = hypotf(nv->x[a] - nv->x[b], nv->z[a] - nv->z[b]);
    state[a] = 1;
    for (;;) {
        int c = -1;
        float cf = 1e30f;
        for (int i = 0; i < nv->n; ++i) if (state[i] == 1 && f[i] < cf) { cf = f[i]; c = i; }
        if (c < 0) return 0;
        if (c == b) break;
        state[c] = 2;
        for (int k = 0; k < nv->nlink[c]; ++k) {
            const int m = nv->link[c][k];
            if (state[m] == 2) continue;
            const float ng = g[c] + hypotf(nv->x[m] - nv->x[c], nv->z[m] - nv->z[c]);
            if (ng < g[m]) {
                g[m] = ng;
                f[m] = ng + hypotf(nv->x[m] - nv->x[b], nv->z[m] - nv->z[b]);
                from[m] = (int16_t)c;
                state[m] = 1;
            }
        }
    }
    int len = 0;
    for (int c = b; c >= 0 && len < NAV_PATH_MAX; c = from[c]) ++len;
    if (len > cap) return 0;
    int i = len;
    for (int c = b; c >= 0 && i > 0; c = from[c]) out[--i] = (uint16_t)c;
    return len;
}
