/* Survive Royale baker - stage 6: settlements (PLAN.md 6.1), house meshes,
 * walkable reachability check.
 *
 * Houses: 4..8 per town from the SETTLE stream (per-town sub-stream, fixed
 * 5 draws per candidate, exclusions only remove candidates): ring 15..34 m
 * around the town centre, front (door) turned towards the centre in 90 degree
 * steps, 3 m apart, 4.5 m clear of road centre lines, inside the flat pad.
 * Floor = town pad height; the ground under each house is flattened.
 *
 * Mesh (flat-shaded, merged into the chunk meshes):
 *   LOD0 84 tris: walls with thickness (outer + inner faces, reveals around a
 *   real doorway and two real window holes), gable roof with overhangs and
 *   underside, ceiling, floor. LOD1 20 tris: closed box, dark door/window
 *   panels, gables, roof.
 * Lighting: outside = sun Lambert x terrain shadow + sky ambient, vertical AO;
 * inside = dim ambient only. 15 % desaturation. Exact ops only. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static const double k_house_dims[3][2] = { { 6.0, 7.0 }, { 8.0, 8.0 }, { 10.0, 7.0 } };

/* ---- Walls -------------------------------------------------------------------- */

void house_walls(const House *h, HouseWall w[4])
{
    const double W = h->w, D = h->d;
    memset(w, 0, sizeof(HouseWall) * 4);
    /* front (door at a quarter of the width) */
    w[0].ax = -W / 2; w[0].az = -D / 2; w[0].bx = W / 2; w[0].bz = -D / 2; w[0].nx = 0; w[0].nz = -1; w[0].len = W;
    w[0].open = 1; w[0].u0 = W / 4 - HOUSE_DOOR_W / 2; w[0].u1 = W / 4 + HOUSE_DOOR_W / 2; w[0].v0 = 0.0; w[0].v1 = HOUSE_DOOR_H;
    /* back (window centred) */
    w[1].ax = W / 2; w[1].az = D / 2; w[1].bx = -W / 2; w[1].bz = D / 2; w[1].nx = 0; w[1].nz = 1; w[1].len = W;
    w[1].open = 2; w[1].u0 = W / 2 - HOUSE_WIN_W / 2; w[1].u1 = W / 2 + HOUSE_WIN_W / 2;
    w[1].v0 = HOUSE_WIN_SILL; w[1].v1 = HOUSE_WIN_TOP;
    /* left gable wall (window centred) */
    w[2].ax = -W / 2; w[2].az = D / 2; w[2].bx = -W / 2; w[2].bz = -D / 2; w[2].nx = -1; w[2].nz = 0; w[2].len = D;
    w[2].open = 2; w[2].u0 = D / 2 - HOUSE_WIN_W / 2; w[2].u1 = D / 2 + HOUSE_WIN_W / 2;
    w[2].v0 = HOUSE_WIN_SILL; w[2].v1 = HOUSE_WIN_TOP;
    /* right gable wall (plain) */
    w[3].ax = W / 2; w[3].az = -D / 2; w[3].bx = W / 2; w[3].bz = D / 2; w[3].nx = 1; w[3].nz = 0; w[3].len = D;
}

int wall_solids(const HouseWall *w, double out[4][4])
{
    const double vb = -HOUSE_SINK, vt = HOUSE_WALL_H;
    int n = 0;
    if (!w->open) {
        out[n][0] = 0; out[n][1] = w->len; out[n][2] = vb; out[n][3] = vt; ++n;
        return n;
    }
    out[n][0] = 0; out[n][1] = w->u0; out[n][2] = vb; out[n][3] = vt; ++n;
    out[n][0] = w->u1; out[n][1] = w->len; out[n][2] = vb; out[n][3] = vt; ++n;
    out[n][0] = w->u0; out[n][1] = w->u1; out[n][2] = w->v1; out[n][3] = vt; ++n;
    if (w->v0 > 0.0) { out[n][0] = w->u0; out[n][1] = w->u1; out[n][2] = vb; out[n][3] = w->v0; ++n; }
    return n;
}

/* ---- Placement (stage 6) ---------------------------------------------------- */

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
            const double dx = rd->x[k] - x, dz = rd->z[k] - z;
            const double ex = (dx < 0 ? -dx : dx) - hx, ez = (dz < 0 ? -dz : dz) - hz;
            const double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0;
            if (ox * ox + oz * oz < clear * clear) return 1;
        }
    }
    return 0;
}

void settlements_place(Map *m)
{
    const uint64_t base = baker_stream_seed(m->seed, FEAT_SETTLE);
    m->nhouses = 0;
    for (int s = 0; s < m->nsites; ++s) {
        const Site *st = &m->sites[s];
        if (st->type != MAP_SITE_TOWN) continue;
        uint64_t rs = base ^ (0xD1B54A32D192ED03ull * (uint64_t)(s + 1));
        const int want = 4 + (int)(rng_next(&rs) % 5u);
        int placed = 0;
        for (int k = 0; k < 64; ++k) {
            /* Fixed 5 draws per candidate. */
            const double ua = rng_unit(&rs), ub = rng_unit(&rs), ur = rng_unit(&rs), ut = rng_unit(&rs), uv = rng_unit(&rs);
            if (placed >= want || m->nhouses >= (int)MAP_MAX_HOUSES) continue;
            double dx = ua * 2.0 - 1.0, dz = ub * 2.0 - 1.0;
            const double l = sqrt(dx * dx + dz * dz);
            if (l < 1e-6) continue;
            dx /= l; dz /= l;
            const double rad = 15.0 + 19.0 * ur;
            House h;
            memset(&h, 0, sizeof h);
            h.x = st->x + dx * rad; h.z = st->z + dz * rad;
            h.type = ut < 0.4 ? 0 : (ut < 0.75 ? 1 : 2);
            h.w = k_house_dims[h.type][0]; h.d = k_house_dims[h.type][1];
            const double tx = st->x - h.x, tz = st->z - h.z;     /* door towards the town centre */
            const double atx = tx < 0 ? -tx : tx, atz = tz < 0 ? -tz : tz;
            h.rot = atx > atz ? (tx > 0 ? 1 : 3) : (tz > 0 ? 2 : 0);
            h.site = s;
            h.y = st->y;
            h.var = 0.94 + 0.12 * uv;
            double hx, hz;
            house_half(&h, 1, &hx, &hz);
            /* Inside the flat pad (all roof corners), apart from other houses, off the roads. */
            const double cx = (h.x > st->x ? h.x - st->x : st->x - h.x) + hx, cz = (h.z > st->z ? h.z - st->z : st->z - h.z) + hz;
            if (cx * cx + cz * cz > (st->r - 2.0) * (st->r - 2.0)) continue;
            int clash = 0;
            for (int i = 0; i < m->nhouses && !clash; ++i) {
                double ohx, ohz;
                house_half(&m->houses[i], 1, &ohx, &ohz);
                if (rects_overlap(h.x, h.z, hx, hz, m->houses[i].x, m->houses[i].z, ohx, ohz, 3.0)) clash = 1;
            }
            if (clash || near_road(m, h.x, h.z, hx, hz, 4.5)) continue;
            house_to_world(&h, -h.w / 4.0, -h.d / 2.0 - 1.5, &h.door_x, &h.door_z);
            m->houses[m->nhouses++] = h;
            ++placed;
        }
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
                *hv += (h->y - 0.02 - *hv) * w;
            }
    }
}

/* ---- Reachability (PLAN.md 6.4, M13 check) ------------------------------------ */

void reach_check(const Map *m, MapStats *s)
{
    static uint8_t blocked[HM_N * HM_N], seen[HM_N * HM_N];
    static int32_t queue[HM_N * HM_N];
    memset(blocked, 0, sizeof blocked);
    memset(seen, 0, sizeof seen);
    for (int i = 0; i < HM_N * HM_N; ++i)
        if (MAP_SEA_LEVEL_M - hq_m(m, i % HM_N, i / HM_N) > 1.2) blocked[i] = 1;   /* deeper than wading */
    for (int i = 0; i < m->nhouses; ++i) {                    /* house footprints (walls) */
        const House *h = &m->houses[i];
        double hx, hz;
        house_half(h, 0, &hx, &hz);
        for (int zi = (int)((h->z - hz) / HM_STEP_M); zi <= (int)((h->z + hz) / HM_STEP_M) + 1; ++zi)
            for (int xi = (int)((h->x - hx) / HM_STEP_M); xi <= (int)((h->x + hx) / HM_STEP_M) + 1; ++xi)
                if (xi >= 0 && zi >= 0 && xi < HM_N && zi < HM_N &&
                    fabs(xi * HM_STEP_M - h->x) <= hx + 0.35 && fabs(zi * HM_STEP_M - h->z) <= hz + 0.35)
                    blocked[zi * HM_N + xi] = 1;
    }
    s->unreachable_sites = s->unreachable_doors = 0;
    if (m->nsites == 0) return;
    /* Start at the passable sample nearest site 0. */
    int start = -1;
    const int sx = (int)(m->sites[0].x / HM_STEP_M + 0.5), sz = (int)(m->sites[0].z / HM_STEP_M + 0.5);
    for (int r = 0; r < 8 && start < 0; ++r)
        for (int dz = -r; dz <= r && start < 0; ++dz)
            for (int dx = -r; dx <= r && start < 0; ++dx) {
                const int x = sx + dx, z = sz + dz;
                if (x >= 0 && z >= 0 && x < HM_N && z < HM_N && !blocked[z * HM_N + x]) start = z * HM_N + x;
            }
    if (start < 0) { s->unreachable_sites = m->nsites; return; }
    int head = 0, tail = 0;
    queue[tail++] = start;
    seen[start] = 1;
    const double max_dh = 0.8391 * HM_STEP_M;                 /* 40 degrees, both ways */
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
    /* A target counts as reached if any sample within 3 m was reached. */
#define REACHED(px, pz, ok) do { \
        ok = 0; \
        const int tx = (int)((px) / HM_STEP_M + 0.5), tz = (int)((pz) / HM_STEP_M + 0.5); \
        for (int dz = -2; dz <= 2 && !ok; ++dz) for (int dx = -2; dx <= 2 && !ok; ++dx) { \
            const int x = tx + dx, z = tz + dz; \
            if (x >= 0 && z >= 0 && x < HM_N && z < HM_N && seen[z * HM_N + x]) ok = 1; } } while (0)
    for (int i = 0; i < m->nsites; ++i) { int ok; REACHED(m->sites[i].x, m->sites[i].z, ok); if (!ok) ++s->unreachable_sites; }
    for (int i = 0; i < m->nhouses; ++i) { int ok; REACHED(m->houses[i].door_x, m->houses[i].door_z, ok); if (!ok) ++s->unreachable_doors; }
#undef REACHED
}

/* ---- Mesh ----------------------------------------------------------------------- */

typedef struct HEmit {
    Bytes   *vb, *ib;
    uint32_t v0, tris;
    double   ox, oz, *ymin, *ymax;
    const House *h;
    double   sun;                    /* terrain sun visibility at the house */
} HEmit;

static int16_t q16(double v)
{
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}
static uint8_t c8(double v) { return (uint8_t)(v < 0.0 ? 0 : (v > 255.0 ? 255 : v + 0.5)); }

/* Quad from 4 house-local points (x, y above the floor, z), local normal (nx, ny, nz).
 * inside: interior lighting (dim ambient, no sun). */
static void quad(HEmit *e, const double p[4][3], double nx, double ny, double nz, const double alb[3], int inside,
                 uint8_t detail)
{
    static const double sun_c[3] = { 1.00, 0.91, 0.78 }, amb_c[3] = { 0.663, 0.714, 0.753 };
    double wnx, wnz;                                     /* rotate the normal like a direction */
    {
        House r = *e->h;
        r.x = 0.0; r.z = 0.0;
        house_to_world(&r, nx, nz, &wnx, &wnz);
    }
    double ndl = wnx * MAP_SUN_X + ny * MAP_SUN_Y + wnz * MAP_SUN_Z;
    if (ndl < 0.0) ndl = 0.0;
    const uint32_t base = e->vb->size / MAP_VERTEX_STRIDE - e->v0;
    for (int k = 0; k < 4; ++k) {
        double wx, wz;
        house_to_world(e->h, p[k][0], p[k][2], &wx, &wz);
        const double wy = e->h->y + p[k][1];
        const double ao = 0.62 + 0.38 * clampd(p[k][1] / HOUSE_WALL_H, 0.0, 1.0);
        double o[3];
        for (int c = 0; c < 3; ++c) {
            /* Outside: sky + warm ground bounce (walls in shade stay plaster-coloured) + sun.
             * Inside: light through the door and windows, approximated as a dim ambient. */
            static const double bounce[3] = { 0.12, 0.10, 0.07 };
            const double l = inside ? amb_c[c] * 0.62 * (0.75 + 0.25 * ao) + bounce[c] * 0.5
                                    : amb_c[c] * 0.85 * ao + bounce[c] + sun_c[c] * 1.05 * ndl * e->sun;
            o[c] = alb[c] * e->h->var * l;
        }
        const double lum = 0.30 * o[0] + 0.59 * o[1] + 0.11 * o[2];
        uint8_t *v = bytes_grow(e->vb, MAP_VERTEX_STRIDE);
        le_wr16(v + 0, (uint16_t)q16((wx - e->ox) * MAP_POS_UNITS));
        le_wr16(v + 2, (uint16_t)q16(wy * MAP_POS_UNITS));
        le_wr16(v + 4, (uint16_t)q16((wz - e->oz) * MAP_POS_UNITS));
        le_wr16(v + 6, 0);
        v[8] = c8(lum + (o[0] - lum) * 0.85); v[9] = c8(lum + (o[1] - lum) * 0.85); v[10] = c8(lum + (o[2] - lum) * 0.85);
        v[11] = detail;
        if (wy < *e->ymin) *e->ymin = wy;
        if (wy > *e->ymax) *e->ymax = wy;
    }
    uint8_t *ix = bytes_grow(e->ib, 12);
    const uint16_t idx[6] = { (uint16_t)base, (uint16_t)(base + 1), (uint16_t)(base + 2),
                              (uint16_t)base, (uint16_t)(base + 2), (uint16_t)(base + 3) };
    for (int k = 0; k < 6; ++k) le_wr16(ix + k * 2, idx[k]);
    e->tris += 2;
}

static void tri3(HEmit *e, const double p[3][3], double nx, double ny, double nz, const double alb[3], uint8_t detail)
{
    /* A triangle as a degenerate quad would waste a tri: emit 3 vertices via quad's lighting path. */
    const double q[4][3] = { { p[0][0], p[0][1], p[0][2] }, { p[1][0], p[1][1], p[1][2] },
                             { p[2][0], p[2][1], p[2][2] }, { p[2][0], p[2][1], p[2][2] } };
    const uint32_t ib_before = e->ib->size;
    quad(e, q, nx, ny, nz, alb, 0, detail);
    e->ib->size = ib_before + 6;                         /* keep only the first triangle */
    e->tris -= 1;
}

/* Wall point at (u along, v up, depth inward 0..T) in house-local coords. */
static void wall_pt(const HouseWall *w, double u, double v, double depth, double out[3])
{
    const double tx = (w->bx - w->ax) / w->len, tz = (w->bz - w->az) / w->len;
    out[0] = w->ax + tx * u - w->nx * depth;
    out[1] = v;
    out[2] = w->az + tz * u - w->nz * depth;
}

static void wall_rect(HEmit *e, const HouseWall *w, double u0, double u1, double v0, double v1, double depth, int inner,
                      const double alb[3])
{
    double p[4][3];
    wall_pt(w, u0, v0, depth, p[0]); wall_pt(w, u1, v0, depth, p[1]);
    wall_pt(w, u1, v1, depth, p[2]); wall_pt(w, u0, v1, depth, p[3]);
    quad(e, p, inner ? -w->nx : w->nx, 0.0, inner ? -w->nz : w->nz, alb, inner, (uint8_t)(inner ? 40 : 70));
}

uint32_t house_emit(const Map *m, const House *h, int lod, Bytes *vb, Bytes *ib, uint32_t v0, double ox, double oz,
                    double *ymin, double *ymax)
{
    static const double plaster[3] = { 0xB7, 0xAE, 0x98 }, inner_c[3] = { 0xA8, 0x9E, 0x88 };
    static const double roof_c[3] = { 0xA5, 0x53, 0x2F }, wood[3] = { 0x6B, 0x4E, 0x32 }, voidc[3] = { 0x2B, 0x2B, 0x28 };
    HEmit e = { vb, ib, v0, 0, ox, oz, ymin, ymax, h, 1.0 };
    {
        int xi = (int)(h->x / HM_STEP_M + 0.5), zi = (int)(h->z / HM_STEP_M + 0.5);
        xi = xi < 0 ? 0 : (xi > HM_N - 1 ? HM_N - 1 : xi);
        zi = zi < 0 ? 0 : (zi > HM_N - 1 ? HM_N - 1 : zi);
        e.sun = m->shadow[zi * HM_N + xi] > 0.0f ? m->shadow[zi * HM_N + xi] : 0.35;   /* walls facing away still get sky */
    }
    const double W = h->w, D = h->d, T = HOUSE_WALL_T, HW = HOUSE_WALL_H;
    const double rise = HOUSE_RISE * D * 0.5, slope = rise / (D * 0.5);
    HouseWall w[4];
    house_walls(h, w);

    if (lod == 0) {
        for (int k = 0; k < 4; ++k) {
            double s[4][4];
            const int n = wall_solids(&w[k], s);
            for (int i = 0; i < n; ++i) {
                wall_rect(&e, &w[k], s[i][0], s[i][1], s[i][2], s[i][3], 0.0, 0, plaster);
                /* inner face: clamp to the inner corners */
                const double iu0 = s[i][0] < T ? T : s[i][0], iu1 = s[i][1] > w[k].len - T ? w[k].len - T : s[i][1];
                if (iu1 > iu0) wall_rect(&e, &w[k], iu0, iu1, s[i][2] < 0.0 ? 0.0 : s[i][2], s[i][3], T, 1, inner_c);
            }
            if (w[k].open) {                             /* reveals: jambs, lintel, sill */
                const HouseWall *ww = &w[k];
                double p[4][3];
                const double tx = (ww->bx - ww->ax) / ww->len, tz = (ww->bz - ww->az) / ww->len;
                wall_pt(ww, ww->u0, ww->v0, 0, p[0]); wall_pt(ww, ww->u0, ww->v0, T, p[1]);
                wall_pt(ww, ww->u0, ww->v1, T, p[2]); wall_pt(ww, ww->u0, ww->v1, 0, p[3]);
                quad(&e, p, tx, 0, tz, plaster, 0, 70);
                wall_pt(ww, ww->u1, ww->v0, T, p[0]); wall_pt(ww, ww->u1, ww->v0, 0, p[1]);
                wall_pt(ww, ww->u1, ww->v1, 0, p[2]); wall_pt(ww, ww->u1, ww->v1, T, p[3]);
                quad(&e, p, -tx, 0, -tz, plaster, 0, 70);
                wall_pt(ww, ww->u0, ww->v1, 0, p[0]); wall_pt(ww, ww->u0, ww->v1, T, p[1]);
                wall_pt(ww, ww->u1, ww->v1, T, p[2]); wall_pt(ww, ww->u1, ww->v1, 0, p[3]);
                quad(&e, p, 0, -1, 0, plaster, 0, 70);
                if (ww->v0 > 0.0) {
                    wall_pt(ww, ww->u0, ww->v0, 0, p[0]); wall_pt(ww, ww->u1, ww->v0, 0, p[1]);
                    wall_pt(ww, ww->u1, ww->v0, T, p[2]); wall_pt(ww, ww->u0, ww->v0, T, p[3]);
                    quad(&e, p, 0, 1, 0, plaster, 0, 70);
                }
            }
        }
        /* Ceiling and floor (inside). */
        const double ix0 = -W / 2 + T, ix1 = W / 2 - T, iz0 = -D / 2 + T, iz1 = D / 2 - T;
        const double ceil_p[4][3] = { { ix0, HW, iz0 }, { ix1, HW, iz0 }, { ix1, HW, iz1 }, { ix0, HW, iz1 } };
        quad(&e, ceil_p, 0, -1, 0, inner_c, 1, 30);
        const double floor_p[4][3] = { { ix0, 0.04, iz0 }, { ix1, 0.04, iz0 }, { ix1, 0.04, iz1 }, { ix0, 0.04, iz1 } };
        quad(&e, floor_p, 0, 1, 0, wood, 1, 60);
    } else {
        for (int k = 0; k < 4; ++k) {                    /* closed box + dark openings */
            wall_rect(&e, &w[k], 0.0, w[k].len, -HOUSE_SINK, HW, 0.0, 0, plaster);
            if (w[k].open) {
                double p[4][3];
                wall_pt(&w[k], w[k].u0, w[k].v0, -0.03, p[0]); wall_pt(&w[k], w[k].u1, w[k].v0, -0.03, p[1]);
                wall_pt(&w[k], w[k].u1, w[k].v1, -0.03, p[2]); wall_pt(&w[k], w[k].u0, w[k].v1, -0.03, p[3]);
                quad(&e, p, w[k].nx, 0, w[k].nz, voidc, 1, 0);
            }
        }
    }
    /* Gables (outside only; the ceiling hides the inside). */
    for (int side = -1; side <= 1; side += 2) {
        const double x = side * W / 2;
        const double g[3][3] = { { x, HW, -D / 2 }, { x, HW, D / 2 }, { x, HW + rise, 0.0 } };
        tri3(&e, g, side, 0, 0, plaster, 70);
    }
    /* Roof: two slopes (top), and their undersides at LOD0. */
    const double rx0 = -W / 2 - HOUSE_GABLE_OVER, rx1 = W / 2 + HOUSE_GABLE_OVER;
    const double ye = HW - HOUSE_EAVES * slope, ny = 1.0 / sqrt(1.0 + slope * slope), nz = slope * ny;
    for (int side = -1; side <= 1; side += 2) {
        const double ze = side * (D / 2 + HOUSE_EAVES);
        const double top[4][3] = { { rx0, ye, ze }, { rx1, ye, ze }, { rx1, HW + rise, 0.0 }, { rx0, HW + rise, 0.0 } };
        quad(&e, top, 0, ny, side * nz, roof_c, 0, 50);
        if (lod == 0) {
            const double un[4][3] = { { rx0, ye - 0.08, ze }, { rx1, ye - 0.08, ze }, { rx1, HW + rise - 0.08, 0.0 },
                                      { rx0, HW + rise - 0.08, 0.0 } };
            quad(&e, un, 0, -ny, -side * nz, wood, 1, 40);
        }
    }
    return e.tris;
}
