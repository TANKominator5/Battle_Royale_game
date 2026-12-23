/* Survive Royale baker - stage 4: roads, stage 5b: road carving (PLAN.md 6.1).
 *
 * Graph: Euclidean MST over all sites + the shortest non-MST edge (1 loop).
 * Route: A* on the heightmap at every 2nd sample (3.906 m, 8-neighbour),
 * cost = length * (1 + 60 g^2) + steep penalty above 10 % grade; water and a
 * 12 m edge margin are impassable. Path -> Chaikin x3 -> resample every 4 m.
 * Profile: terrain height along the path, moving average, then forward/back
 * grade limiting to 12 %; ends pinned to the pad heights.
 * Carve: flat within 5.5 m of the centre line, blend out to 11 m; shoulder
 * mask for the dirt tint. The longest MST road is asphalt.
 * Deterministic: integer node order breaks every tie. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

#define G          257                      /* A* grid nodes per side */
#define G_STEP     (2.0 * HM_STEP_M)
#define RESAMPLE_M 4.0
#define GRADE_LIM  0.12
#define FLAT_HALF  5.5
#define CARVE_HALF 11.0
#define TMP_PTS    16384

/* ---- A* ------------------------------------------------------------------ */

static double   s_g[G * G];
static int32_t  s_from[G * G];
static uint8_t  s_state[G * G];             /* 0 new, 1 open, 2 closed */
static int32_t  s_heap[G * G * 8];          /* >= 8 pushes per node worst case */
static double   s_heapf[G * G * 8];
static int      s_heapn;

static int heap_less(int a, int b)
{
    if (s_heapf[a] != s_heapf[b]) return s_heapf[a] < s_heapf[b];
    return s_heap[a] < s_heap[b];
}
static void heap_swap(int a, int b)
{
    const int32_t n = s_heap[a]; s_heap[a] = s_heap[b]; s_heap[b] = n;
    const double f = s_heapf[a]; s_heapf[a] = s_heapf[b]; s_heapf[b] = f;
}
static void heap_push(int32_t node, double f)
{
    int i = s_heapn++;
    s_heap[i] = node; s_heapf[i] = f;
    while (i > 0) {
        const int p = (i - 1) / 2;
        if (!heap_less(i, p)) break;
        heap_swap(i, p);
        i = p;
    }
}
static int32_t heap_pop(void)
{
    const int32_t top = s_heap[0];
    s_heap[0] = s_heap[--s_heapn]; s_heapf[0] = s_heapf[s_heapn];
    int i = 0;
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int m = i;
        if (l < s_heapn && heap_less(l, m)) m = l;
        if (r < s_heapn && heap_less(r, m)) m = r;
        if (m == i) break;
        heap_swap(i, m);
        i = m;
    }
    return top;
}

static double node_h(const Map *m, int gx, int gz) { return m->h[(gz * 2) * HM_N + gx * 2]; }

static int node_ok(const Map *m, int gx, int gz)
{
    const double x = gx * G_STEP, z = gz * G_STEP;
    if (x < 12.0 || z < 12.0 || x > 988.0 || z > 988.0) return 0;
    return node_h(m, gx, gz) >= MAP_SEA_LEVEL_M + 0.8;
}

static int nearest_node(const Map *m, double x, double z)
{
    int bx = (int)(x / G_STEP + 0.5), bz = (int)(z / G_STEP + 0.5);
    for (int r = 0; r < 8; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                const int gx = bx + dx, gz = bz + dz;
                if (gx >= 0 && gz >= 0 && gx < G && gz < G && node_ok(m, gx, gz)) return gz * G + gx;
            }
    return -1;
}

/* Returns the node count written to out (start..goal), 0 if unreachable. */
static int astar(const Map *m, int start, int goal, int32_t *out, int cap)
{
    for (int i = 0; i < G * G; ++i) { s_g[i] = 1e30; s_state[i] = 0; s_from[i] = -1; }
    s_heapn = 0;
    const double gx1 = goal % G, gz1 = goal / G;
    s_g[start] = 0.0;
    s_state[start] = 1;
    heap_push(start, 0.0);
    static const int nb[8][2] = { {1,0}, {-1,0}, {0,1}, {0,-1}, {1,1}, {1,-1}, {-1,1}, {-1,-1} };
    while (s_heapn > 0) {
        const int32_t cur = heap_pop();
        if (s_state[cur] == 2) continue;
        s_state[cur] = 2;
        if (cur == goal) break;
        const int cx = cur % G, cz = cur / G;
        const double ch = node_h(m, cx, cz);
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + nb[k][0], nz = cz + nb[k][1];
            if (nx < 0 || nz < 0 || nx >= G || nz >= G || !node_ok(m, nx, nz)) continue;
            const int32_t n = nz * G + nx;
            if (s_state[n] == 2) continue;
            const double len = (k < 4 ? 1.0 : 1.41421356237) * G_STEP;
            const double dh = node_h(m, nx, nz) - ch, grade = (dh < 0.0 ? -dh : dh) / len;
            double cost = len * (1.0 + 60.0 * grade * grade);
            if (grade > 0.10) cost += len * (grade - 0.10) * 400.0;
            const double g = s_g[cur] + cost;
            if (g < s_g[n]) {
                s_g[n] = g;
                s_from[n] = cur;
                s_state[n] = 1;
                const double hx = nx - gx1, hz = nz - gz1;
                heap_push(n, g + sqrt(hx * hx + hz * hz) * G_STEP);
            }
        }
    }
    if (s_state[goal] != 2) return 0;
    int n = 0;
    for (int32_t c = goal; c >= 0 && n < cap; c = s_from[c]) out[n++] = c;
    for (int i = 0; i < n / 2; ++i) { const int32_t t = out[i]; out[i] = out[n - 1 - i]; out[n - 1 - i] = t; }
    return n;
}

/* ---- Polyline ------------------------------------------------------------ */

static double s_px[TMP_PTS], s_pz[TMP_PTS], s_qx[TMP_PTS], s_qz[TMP_PTS];

/* Douglas-Peucker on s_px/s_pz (removes A*'s one-cell switchbacks). */
static uint8_t s_keep[TMP_PTS];
static void dp_mark(int a, int b, double tol)
{
    double best = -1.0;
    int bi = -1;
    const double sx = s_px[b] - s_px[a], sz = s_pz[b] - s_pz[a], l2 = sx * sx + sz * sz;
    for (int i = a + 1; i < b; ++i) {
        const double px = s_px[i] - s_px[a], pz = s_pz[i] - s_pz[a];
        const double t = l2 > 0.0 ? clampd((px * sx + pz * sz) / l2, 0.0, 1.0) : 0.0;
        const double dx = px - sx * t, dz = pz - sz * t, d = dx * dx + dz * dz;
        if (d > best) { best = d; bi = i; }
    }
    if (bi >= 0 && best > tol * tol) {
        s_keep[bi] = 1;
        dp_mark(a, bi, tol);
        dp_mark(bi, b, tol);
    }
}
static int simplify(int n, double tol)
{
    memset(s_keep, 0, (size_t)n);
    s_keep[0] = s_keep[n - 1] = 1;
    dp_mark(0, n - 1, tol);
    int k = 0;
    for (int i = 0; i < n; ++i)
        if (s_keep[i]) { s_px[k] = s_px[i]; s_pz[k] = s_pz[i]; ++k; }
    return k;
}

static int chaikin(int n)
{
    if (n < 3) return n;
    int k = 0;
    s_qx[k] = s_px[0]; s_qz[k] = s_pz[0]; ++k;
    for (int i = 0; i + 1 < n && k + 2 < TMP_PTS - 1; ++i) {
        s_qx[k] = 0.75 * s_px[i] + 0.25 * s_px[i + 1]; s_qz[k] = 0.75 * s_pz[i] + 0.25 * s_pz[i + 1]; ++k;
        s_qx[k] = 0.25 * s_px[i] + 0.75 * s_px[i + 1]; s_qz[k] = 0.25 * s_pz[i] + 0.75 * s_pz[i + 1]; ++k;
    }
    s_qx[k] = s_px[n - 1]; s_qz[k] = s_pz[n - 1]; ++k;
    memcpy(s_px, s_qx, sizeof(double) * (size_t)k);
    memcpy(s_pz, s_qz, sizeof(double) * (size_t)k);
    return k;
}

static void resample(Road *r, int n)
{
    r->n = 0;
    r->x[r->n] = s_px[0]; r->z[r->n] = s_pz[0]; ++r->n;
    double carry = 0.0, total = 0.0;
    for (int i = 0; i + 1 < n; ++i) {
        const double dx = s_px[i + 1] - s_px[i], dz = s_pz[i + 1] - s_pz[i], len = sqrt(dx * dx + dz * dz);
        total += len;
        double t = RESAMPLE_M - carry;
        while (t <= len && r->n < MAX_ROAD_PTS - 1) {
            r->x[r->n] = s_px[i] + dx * (t / len); r->z[r->n] = s_pz[i] + dz * (t / len); ++r->n;
            t += RESAMPLE_M;
        }
        carry = len - (t - RESAMPLE_M);
    }
    const double lx = r->x[r->n - 1] - s_px[n - 1], lz = r->z[r->n - 1] - s_pz[n - 1];
    if (lx * lx + lz * lz > 0.25 && r->n < MAX_ROAD_PTS) { r->x[r->n] = s_px[n - 1]; r->z[r->n] = s_pz[n - 1]; ++r->n; }
    r->length_m = total;
}

static void profile(const Map *m, Road *r, double y0, double y1)
{
    static double tmp[MAX_ROAD_PTS];
    for (int i = 0; i < r->n; ++i) r->y[i] = h_bilinear(m, r->x[i], r->z[i]);
    for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i < r->n; ++i) {
            double s = 0.0;
            int c = 0;
            for (int k = -4; k <= 4; ++k) {
                const int j = i + k;
                if (j >= 0 && j < r->n) { s += r->y[j]; ++c; }
            }
            tmp[i] = s / c;
        }
        memcpy(r->y, tmp, sizeof(double) * (size_t)r->n);
    }
    r->y[0] = y0;
    r->y[r->n - 1] = y1;
    /* Grade limit per actual step length (tight bends make steps shorter than RESAMPLE_M). */
    static double lim[MAX_ROAD_PTS];
    for (int i = 1; i < r->n; ++i) {
        const double dx = r->x[i] - r->x[i - 1], dz = r->z[i] - r->z[i - 1];
        lim[i] = GRADE_LIM * sqrt(dx * dx + dz * dz);
    }
    for (int it = 0; it < 4; ++it) {
        for (int i = 1; i < r->n; ++i) r->y[i] = clampd(r->y[i], r->y[i - 1] - lim[i], r->y[i - 1] + lim[i]);
        for (int i = r->n - 2; i >= 0; --i) r->y[i] = clampd(r->y[i], r->y[i + 1] - lim[i + 1], r->y[i + 1] + lim[i + 1]);
        r->y[0] = y0;
        r->y[r->n - 1] = y1;
    }
}

/* ---- Stage 4 --------------------------------------------------------------- */

void roads_build(Map *m)
{
    m->nroads = 0;
    m->roads_failed = 0;
    const int n = m->nsites;
    if (n < 2) return;
    int ea[MAX_ROADS], eb[MAX_ROADS], ne = 0;

    /* Prim's MST (lowest index wins ties). */
    int in[MAP_MAX_SITES] = { 0 };
    in[0] = 1;
    for (int added = 1; added < n; ++added) {
        double best = 1e30;
        int ba = -1, bb = -1;
        for (int a = 0; a < n; ++a) {
            if (!in[a]) continue;
            for (int b = 0; b < n; ++b) {
                if (in[b]) continue;
                const double dx = m->sites[a].x - m->sites[b].x, dz = m->sites[a].z - m->sites[b].z, d = dx * dx + dz * dz;
                if (d < best) { best = d; ba = a; bb = b; }
            }
        }
        in[bb] = 1;
        ea[ne] = ba; eb[ne] = bb; ++ne;
    }
    const int mst_edges = ne;
    /* One loop: the shortest edge not in the MST. */
    if (n >= 3) {
        double best = 1e30;
        int ba = -1, bb = -1;
        for (int a = 0; a < n; ++a)
            for (int b = a + 1; b < n; ++b) {
                int used = 0;
                for (int e = 0; e < ne; ++e)
                    if ((ea[e] == a && eb[e] == b) || (ea[e] == b && eb[e] == a)) used = 1;
                if (used) continue;
                const double dx = m->sites[a].x - m->sites[b].x, dz = m->sites[a].z - m->sites[b].z, d = dx * dx + dz * dz;
                if (d < best) { best = d; ba = a; bb = b; }
            }
        if (ba >= 0) { ea[ne] = ba; eb[ne] = bb; ++ne; }
    }

    static int32_t path[G * 4];
    double longest = -1.0;
    int longest_i = -1;
    for (int e = 0; e < ne; ++e) {
        const Site *sa = &m->sites[ea[e]], *sb = &m->sites[eb[e]];
        const int s0 = nearest_node(m, sa->x, sa->z), s1 = nearest_node(m, sb->x, sb->z);
        const int np = (s0 >= 0 && s1 >= 0) ? astar(m, s0, s1, path, G * 4) : 0;
        if (np < 2) { ++m->roads_failed; continue; }
        int k = 0;
        s_px[k] = sa->x; s_pz[k] = sa->z; ++k;
        for (int i = 1; i + 1 < np && k < TMP_PTS / 8; ++i) {
            s_px[k] = (path[i] % G) * G_STEP; s_pz[k] = (path[i] / G) * G_STEP; ++k;
        }
        s_px[k] = sb->x; s_pz[k] = sb->z; ++k;
        k = simplify(k, 2.5);
        for (int it = 0; it < 4; ++it) k = chaikin(k);
        Road *r = &m->roads[m->nroads];
        memset(r, 0, sizeof *r);
        r->a = ea[e]; r->b = eb[e];
        resample(r, k);
        profile(m, r, sa->y, sb->y);
        if (e < mst_edges && r->length_m > longest) { longest = r->length_m; longest_i = m->nroads; }
        ++m->nroads;
    }
    if (longest_i >= 0) m->roads[longest_i].asphalt = 1;
}

/* ---- Stage 5b ------------------------------------------------------------- */

/* Where roads converge (junctions, shared town exits) each sample blends the
 * nearby road profiles by distance weight, so the carved surface never steps
 * between two different profiles. */
void roads_carve(Map *m)
{
    static double dist[HM_N * HM_N], ry[HM_N * HM_N];        /* per road (reset each road) */
    static double dmin[HM_N * HM_N], sw[HM_N * HM_N], swy[HM_N * HM_N];
    for (int i = 0; i < HM_N * HM_N; ++i) { dmin[i] = 1e30; sw[i] = 0.0; swy[i] = 0.0; }
    for (int r = 0; r < m->nroads; ++r) {
        const Road *rd = &m->roads[r];
        for (int i = 0; i < HM_N * HM_N; ++i) dist[i] = 1e30;
        for (int i = 0; i + 1 < rd->n; ++i) {
            const double ax = rd->x[i], az = rd->z[i], bx = rd->x[i + 1], bz = rd->z[i + 1];
            const double sx = bx - ax, sz = bz - az, l2 = sx * sx + sz * sz;
            const double mnx = (ax < bx ? ax : bx) - CARVE_HALF, mxx = (ax > bx ? ax : bx) + CARVE_HALF;
            const double mnz = (az < bz ? az : bz) - CARVE_HALF, mxz = (az > bz ? az : bz) + CARVE_HALF;
            for (int zi = (int)(mnz / HM_STEP_M); zi <= (int)(mxz / HM_STEP_M) + 1; ++zi)
                for (int xi = (int)(mnx / HM_STEP_M); xi <= (int)(mxx / HM_STEP_M) + 1; ++xi) {
                    if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) continue;
                    const double px = xi * HM_STEP_M - ax, pz = zi * HM_STEP_M - az;
                    const double t = l2 > 0.0 ? clampd((px * sx + pz * sz) / l2, 0.0, 1.0) : 0.0;
                    const double dx = px - sx * t, dz = pz - sz * t, d = sqrt(dx * dx + dz * dz);
                    const int idx = zi * HM_N + xi;
                    if (d < dist[idx]) { dist[idx] = d; ry[idx] = rd->y[i] + (rd->y[i + 1] - rd->y[i]) * t; }
                }
        }
        for (int i = 0; i < HM_N * HM_N; ++i) {
            if (dist[i] >= CARVE_HALF || (m->design && m->wclass[i])) continue;   /* never fill water (bridges) */
            const double u = 1.0 - dist[i] / CARVE_HALF, w = u * u * u * u;
            sw[i] += w;
            swy[i] += w * ry[i];
            if (dist[i] < dmin[i]) dmin[i] = dist[i];
        }
    }
    for (int i = 0; i < HM_N * HM_N; ++i) {
        const double d = dmin[i];
        if (d >= CARVE_HALF || sw[i] <= 0.0) continue;
        const double w = d <= FLAT_HALF ? 1.0 : smooth01((CARVE_HALF - d) / (CARVE_HALF - FLAT_HALF));
        m->h[i] += (swy[i] / sw[i] - m->h[i]) * w;
        const double s = d <= 4.5 ? 1.0 : clampd((7.5 - d) / 3.0, 0.0, 1.0);
        const uint8_t v = (uint8_t)(s * 255.0 + 0.5);
        if (v > m->roadmask[i]) m->roadmask[i] = v;
    }
}

void roads_measure(Map *m, MapStats *s)
{
    s->road_m = 0.0;
    s->road_grade_max_pct = 0.0;
    for (int r = 0; r < m->nroads; ++r) {
        Road *rd = &m->roads[r];
        rd->grade_max = 0.0;
        for (int i = 0; i + 2 < rd->n; ++i) {
            /* Grade along the road (arc length over two segments), not the chord. */
            const double ax = rd->x[i + 1] - rd->x[i], az = rd->z[i + 1] - rd->z[i];
            const double bx = rd->x[i + 2] - rd->x[i + 1], bz = rd->z[i + 2] - rd->z[i + 1];
            const double len = sqrt(ax * ax + az * az) + sqrt(bx * bx + bz * bz);
            const double y2 = rd->bridge[i + 2] ? rd->y[i + 2] : hm_bilinear(m, rd->x[i + 2], rd->z[i + 2]);   /* decks: the profile */
            const double y0 = rd->bridge[i] ? rd->y[i] : hm_bilinear(m, rd->x[i], rd->z[i]);
            const double dy = y2 - y0;
            const double g = len > 0.5 ? (dy < 0.0 ? -dy : dy) / len : 0.0;
            if (g > rd->grade_max) rd->grade_max = g;
            if (getenv("BAKER_DEBUG") && g > 0.15)
                fprintf(stderr, "road %d (%d-%d) pt %d/%d at %.0f,%.0f grade %.1f%% profile %.2f->%.2f ground %.2f->%.2f len %.2f\n", r, rd->a, rd->b,
                        i, rd->n, rd->x[i], rd->z[i], g * 100.0, rd->y[i], rd->y[i + 2],
                        hm_bilinear(m, rd->x[i], rd->z[i]), hm_bilinear(m, rd->x[i + 2], rd->z[i + 2]), len);
        }
        s->road_m += rd->length_m;
        if (rd->grade_max * 100.0 > s->road_grade_max_pct) s->road_grade_max_pct = rd->grade_max * 100.0;
    }
}

/* ---- Design maps: hand-drawn polylines ----------------------------------------- */

#define DECK_ABOVE_SEA  2.2        /* road deck top over water */

static int wet(const Map *m, double x, double z)
{
    const int xi = (int)(x / HM_STEP_M + 0.5), zi = (int)(z / HM_STEP_M + 0.5);
    if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) return 1;
    return m->wclass[zi * HM_N + xi] != 0;
}

/* Smooths the polyline, resamples it every 4 m, finds the bridge points (the
 * road or its edges over water, plus one point onto each bank), and profiles it:
 * terrain average, decks pinned at DECK_ABOVE_SEA, 12 % ramps. Returns the road
 * index or -1. Bridge spans are appended to m->bridges. */
int road_add_design(Map *m, const double *x, const double *z, int n, int asphalt)
{
    if (n < 2 || m->nroads >= MAX_ROADS) return -1;
    int k = 0;
    for (int i = 0; i < n && k < TMP_PTS / 16; ++i) { s_px[k] = x[i]; s_pz[k] = z[i]; ++k; }
    /* Snap to an actual resampled point before smoothing. This also makes
     * branches agree with the trunk after Chaikin has cut its corners. */
    int joined[2] = {0,0};
    for (int e = 0; e < 2; ++e) {
        const int end = e ? k-1 : 0;
        double best = 6.0*6.0;
        Road *host = NULL;
        int at = 0;
        for (int j = 0; j < m->nroads; ++j) {
            Road *other = &m->roads[j];
            for (int i = 0; i < other->n; ++i) {
                double dx = other->x[i]-s_px[end], dz = other->z[i]-s_pz[end];
                if (dx*dx+dz*dz < best) { best = dx*dx+dz*dz; host = other; at = i; }
            }
        }
        if (host) {
            s_px[end] = host->x[at]; s_pz[end] = host->z[at];
            host->junction[at] = 1;
            joined[e] = 1;
        }
    }
    for (int it = 0; it < 3; ++it) k = chaikin(k);
    Road *r = &m->roads[m->nroads];
    memset(r, 0, sizeof *r);
    r->a = r->b = -1;
    r->asphalt = asphalt;
    resample(r, k);
    /* Keep the exact endpoint, folding a tiny final step into the approach. */
    int last = r->n-1;
    r->x[last] = s_px[k-1]; r->z[last] = s_pz[k-1];
    if (last >= 2) {
        const double dx = r->x[last]-r->x[last-1], dz = r->z[last]-r->z[last-1];
        if (dx*dx+dz*dz < 4.0) {
            r->x[last-1] = r->x[last]; r->z[last-1] = r->z[last];
            --r->n; --last;
        }
    }
    r->junction[0] = (uint8_t)joined[0]; r->junction[last] = (uint8_t)joined[1];
    for (int i = 0; i < r->n; ++i) {
        double px, pz;
        const int a = i > 0 ? i - 1 : 0, b = i + 1 < r->n ? i + 1 : r->n - 1;
        double tx = r->x[b] - r->x[a], tz = r->z[b] - r->z[a];
        const double l = sqrt(tx * tx + tz * tz);
        tx /= l; tz /= l;
        px = -tz; pz = tx;
        const double hw = MAP_ROAD_WIDTH_M * 0.5;
        r->bridge[i] = (uint8_t)(wet(m, r->x[i], r->z[i]) || wet(m, r->x[i] + px * hw, r->z[i] + pz * hw) ||
                                 wet(m, r->x[i] - px * hw, r->z[i] - pz * hw));
    }
    static uint8_t grow[MAX_ROAD_PTS];
    for (int i = 0; i < r->n; ++i)
        grow[i] = (uint8_t)(r->bridge[i] || (i > 0 && r->bridge[i - 1]) || (i + 1 < r->n && r->bridge[i + 1]));
    memcpy(r->bridge, grow, (size_t)r->n);
    const double deck = MAP_SEA_LEVEL_M + DECK_ABOVE_SEA;
    /* Ends that meet an earlier road take its profile height (no step at the junction). */
    double ye[2];
    for (int e = 0; e < 2; ++e) {
        const double ex = e ? r->x[r->n - 1] : r->x[0], ez = e ? r->z[r->n - 1] : r->z[0];
        double best = 10.0 * 10.0;
        ye[e] = h_bilinear(m, ex, ez);
        for (int o = 0; o < m->nroads; ++o)
            for (int q = 0; q < m->roads[o].n; ++q) {
                const double dx = m->roads[o].x[q] - ex, dz = m->roads[o].z[q] - ez, d2 = dx * dx + dz * dz;
                if (d2 < best) { best = d2; ye[e] = m->roads[o].y[q]; }
            }
    }
    profile(m, r, ye[0], ye[1]);
    /* Decks fixed, then the grade limit again (raises the approaches into ramps). */
    static double lim[MAX_ROAD_PTS];
    for (int i = 1; i < r->n; ++i) {
        const double dx = r->x[i] - r->x[i - 1], dz = r->z[i] - r->z[i - 1];
        lim[i] = GRADE_LIM * sqrt(dx * dx + dz * dz);
    }
    for (int it = 0; it < 6; ++it) {
        for (int i = 0; i < r->n; ++i) if (r->bridge[i]) r->y[i] = deck;
        if (joined[0]) r->y[0] = ye[0];
        for (int i = 1; i < r->n; ++i) if (!r->bridge[i]) r->y[i] = clampd(r->y[i], r->y[i - 1] - lim[i], r->y[i - 1] + lim[i]);
        if (joined[1]) r->y[last] = ye[1];
        for (int i = r->n - 2; i >= 0; --i) if (!r->bridge[i]) r->y[i] = clampd(r->y[i], r->y[i + 1] - lim[i + 1], r->y[i + 1] + lim[i + 1]);
    }
    for (int i = 0; i < r->n; ++i) if (r->bridge[i]) r->y[i] = deck;
    /* Spans: runs of bridge points. */
    for (int i = 0; i < r->n; ) {
        if (!r->bridge[i]) { ++i; continue; }
        int j = i;
        while (j + 1 < r->n && r->bridge[j + 1]) ++j;
        if (m->nbridges < MAX_BRIDGES && j > i) {
            Bridge *b = &m->bridges[m->nbridges++];
            b->x0 = r->x[i]; b->z0 = r->z[i]; b->x1 = r->x[j]; b->z1 = r->z[j];
            b->y = deck; b->half_w = MAP_ROAD_WIDTH_M * 0.5 + 0.6; b->foot = 0;
        }
        i = j + 1;
    }
    return m->nroads++;
}
