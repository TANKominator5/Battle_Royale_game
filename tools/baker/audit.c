/* Survive Royale baker - stage 16: view audit (PLAN.md 6.1).
 * Replays the game's chunk selection (render/terrain.c) from every 16 m grid
 * point x 8 yaw directions at eye height (ground + 1.8 m, pitch 0): distance
 * cull at the far plane, AABB-vs-frustum (60 deg vertical FOV, 16:9), nearest
 * TERRAIN_MAX_DRAWS chunks, LOD0 when the chunk centre is within the
 * hysteresis OUT distance (worst case). Reports the worst triangle count and
 * its draw count. Also a helicopter pass (150 m, pitch -30) for the M20 budget.
 * Fixed draws besides terrain: sea apron (when in range), player, sky, UI. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static int g_audit_debug;

#define FAR_M        250.0
#define NEAR_M       0.5
#define DRAW_CAP     24
#define LOD0_OUT_M   84.0
#define TAN_HALF_V   0.57735026918962576       /* tan(30 deg) = 1/sqrt(3) */
#define ASPECT       (720.0 / 405.0)
#define EXTRA_DRAWS  3                          /* player, sky, UI batch */
#define EXTRA_TRIS   (1780 + 64 + 500)          /* current soldier LOD0, sky, HUD estimate */

typedef struct Cam { double x, y, z, fx, fy, fz, rx, rz, ux, uy, uz; } Cam;

static Cam make_cam(double x, double y, double z, double cy, double sy, double cp, double sp)
{
    /* forward = (sin yaw cos p, sin p, -cos yaw cos p); right = (cos yaw, 0, sin yaw); up = right x forward */
    Cam c;
    c.x = x; c.y = y; c.z = z;
    c.fx = sy * cp; c.fy = sp; c.fz = -cy * cp;
    c.rx = cy; c.rz = sy;
    c.ux = -sy * sp; c.uy = cp; c.uz = cy * sp;
    return c;
}

/* 1 if the AABB is entirely outside one frustum plane. */
static int aabb_out(const Cam *c, const double mn[3], const double mx[3])
{
    const double th = TAN_HALF_V, tw = TAN_HALF_V * ASPECT;
    int out[6] = { 1, 1, 1, 1, 1, 1 };
    for (int k = 0; k < 8; ++k) {
        const double px = ((k & 1) ? mx[0] : mn[0]) - c->x, py = ((k & 2) ? mx[1] : mn[1]) - c->y;
        const double pz = ((k & 4) ? mx[2] : mn[2]) - c->z;
        const double d = px * c->fx + py * c->fy + pz * c->fz;
        const double xr = px * c->rx + pz * c->rz;
        const double yu = px * c->ux + py * c->uy + pz * c->uz;
        if (d >= NEAR_M) out[0] = 0;
        if (d <= FAR_M) out[1] = 0;
        if (xr <= d * tw) out[2] = 0;
        if (xr >= -d * tw) out[3] = 0;
        if (yu <= d * th) out[4] = 0;
        if (yu >= -d * th) out[5] = 0;
    }
    for (int i = 0; i < 6; ++i) if (out[i]) return 1;
    return 0;
}

/* Descent views (milestone 3): the game picks LOD0 by the 3D distance to the chunk centre above its top, radius
 * TERRAIN_LOD0_AIR_M (60 m) while under the parachute; 0 = the ground rule. */
static double g_air_r = 0.0;
static int g_draw_cap = DRAW_CAP;

static void view_cost(const TerrainMesh *t, const Cam *c, const double apron_box[4], uint32_t apron_tris,
                      uint32_t *tris, uint32_t *draws)
{
    double dist[CHUNKS];
    int idx[CHUNKS], n = 0;
    for (int ch = 0; ch < (int)CHUNKS; ++ch) {
        const double ox = (ch % MAP_CHUNK_COUNT) * MAP_CHUNK_M, oz = (ch / MAP_CHUNK_COUNT) * MAP_CHUNK_M;
        const double nx = clampd(c->x, ox, ox + MAP_CHUNK_M), nz = clampd(c->z, oz, oz + MAP_CHUNK_M);
        const double d2 = (nx - c->x) * (nx - c->x) + (nz - c->z) * (nz - c->z);
        if (d2 > FAR_M * FAR_M) continue;
        const uint8_t *e = &t->chunks[ch * MAP_CHUNK_ENTRY_SIZE];
        /* Exact baked bounds, as the game uses them (canopies and roofs overhang the square). */
        const double mn[3] = { ox + (int32_t)le_rd32(e + MC_MIN_X) / (double)MAP_POS_UNITS,
                               (int32_t)le_rd32(e + MC_MIN_Y) / (double)MAP_POS_UNITS,
                               oz + (int32_t)le_rd32(e + MC_MIN_Z) / (double)MAP_POS_UNITS };
        const double mx[3] = { ox + (int32_t)le_rd32(e + MC_MAX_X) / (double)MAP_POS_UNITS,
                               (int32_t)le_rd32(e + MC_MAX_Y) / (double)MAP_POS_UNITS,
                               oz + (int32_t)le_rd32(e + MC_MAX_Z) / (double)MAP_POS_UNITS };
        if (aabb_out(c, mn, mx)) continue;
        int k = n++;
        while (k > 0 && dist[k - 1] > d2) { dist[k] = dist[k - 1]; idx[k] = idx[k - 1]; --k; }
        dist[k] = d2;
        idx[k] = ch;
    }
    if (n > g_draw_cap) n = g_draw_cap;
    uint32_t tr = EXTRA_TRIS, dr = EXTRA_DRAWS;
    for (int i = 0; i < n; ++i) {
        const int ch = idx[i];
        const double cx = (ch % MAP_CHUNK_COUNT + 0.5) * MAP_CHUNK_M - c->x, cz = (ch / MAP_CHUNK_COUNT + 0.5) * MAP_CHUNK_M - c->z;
        const uint8_t *e = &t->chunks[ch * MAP_CHUNK_ENTRY_SIZE];
        int lod = cx * cx + cz * cz < LOD0_OUT_M * LOD0_OUT_M ? 0 : 1;
        if (g_air_r > 0.0) {
            const double top = (int32_t)le_rd32(e + MC_MAX_Y) / (double)MAP_POS_UNITS, dy = c->y > top ? c->y - top : 0.0;
            lod = cx * cx + cz * cz + dy * dy < (g_air_r - 4.0) * (g_air_r - 4.0) ? 0 : 1;
        }
        tr += le_rd32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT)) / 3u;
        ++dr;
        if (g_audit_debug)
            fprintf(stderr, "  chunk %3d LOD%d dist %5.0f tris %u\n", ch, lod, sqrt(dist[i]),
                    le_rd32(e + (lod ? MC_LOD1_ICOUNT : MC_LOD0_ICOUNT)) / 3u);
    }
    if (apron_tris) {
        const double nx = clampd(c->x, apron_box[0], apron_box[2]), nz = clampd(c->z, apron_box[1], apron_box[3]);
        if ((nx - c->x) * (nx - c->x) + (nz - c->z) * (nz - c->z) < FAR_M * FAR_M) { tr += apron_tris; ++dr; }
    }
    *tris = tr;
    *draws = dr;
}

void audit_run(const Map *m, const TerrainMesh *t, uint32_t apron_tris, MapStats *s)
{
    /* Apron extent: the sea edge strip (any edge where the border is water). */
    double box[4] = { 1e9, 1e9, -1e9, -1e9 };
    for (int k = 0; k < HM_N; ++k) {
        const int pts[4][2] = { { k, 0 }, { HM_N - 1, k }, { k, HM_N - 1 }, { 0, k } };
        for (int e = 0; e < 4; ++e)
            if (hm_in_water(m, pts[e][0], pts[e][1])) {
                const double x = pts[e][0] * HM_STEP_M, z = pts[e][1] * HM_STEP_M;
                if (x < box[0]) box[0] = x;
                if (z < box[1]) box[1] = z;
                if (x > box[2]) box[2] = x;
                if (z > box[3]) box[3] = z;
            }
    }
    static const double yaw8[8][2] = {      /* (cos, sin) of 0, 45, ..., 315 deg */
        { 1, 0 }, { 0.70710678118654752, 0.70710678118654752 }, { 0, 1 }, { -0.70710678118654752, 0.70710678118654752 },
        { -1, 0 }, { -0.70710678118654752, -0.70710678118654752 }, { 0, -1 }, { 0.70710678118654752, -0.70710678118654752 },
    };
    s->audit_tris = s->audit_draws = s->audit_views = 0;
    s->audit_alt_tris = s->audit_alt_draws = 0;
    s->audit_town_tris = s->audit_town_draws = 0;
    for (double z = 8.0; z < 1000.0; z += 16.0)
        for (double x = 8.0; x < 1000.0; x += 16.0) {
            const double ground = hm_bilinear(m, x, z);
            const double eye = (ground > MAP_SEA_LEVEL_M ? ground : MAP_SEA_LEVEL_M) + 1.8;
            for (int k = 0; k < 8; ++k) {
                uint32_t tr, dr;
                Cam c = make_cam(x, eye, z, yaw8[k][0], yaw8[k][1], 1.0, 0.0);
                view_cost(t, &c, box, apron_tris, &tr, &dr);
                ++s->audit_views;
                if (tr > s->audit_tris) {
                    s->audit_tris = tr; s->audit_draws = dr;
                    s->audit_x = x; s->audit_z = z; s->audit_yaw = (double)k * 45.0;
                }
                for (int si = 0; si < m->nsites; ++si) {          /* town views (M13 gate) */
                    const double tx = x - m->sites[si].x, tz = z - m->sites[si].z;
                    if (m->sites[si].type == MAP_SITE_TOWN && tx * tx + tz * tz < 60.0 * 60.0 && tr > s->audit_town_tris) {
                        s->audit_town_tris = tr; s->audit_town_draws = dr;
                    }
                }
                if (((int)x % 32) == 8 && ((int)z % 32) == 8) {          /* parachute descent: 20..100 m up, looking down */
                    static const double hts[4] = { 20.0, 40.0, 70.0, 100.0 };
                    g_air_r = getenv("AIR_R") ? atof(getenv("AIR_R")) : 60.0;
                    g_draw_cap = getenv("AIR_CAP") ? atoi(getenv("AIR_CAP")) : DRAW_CAP;
                    for (int q = 0; q < 4; ++q)
                        for (int pi = 0; pi < 2; ++pi) {
                            const double cp = pi ? 0.70710678118654752 : 0.93969262078590838, sp = pi ? -0.70710678118654752 : -0.34202014332566871;
                            c = make_cam(x, ground + hts[q], z, yaw8[k][0], yaw8[k][1], cp, sp);
                            view_cost(t, &c, box, apron_tris, &tr, &dr);
                            if (tr > s->audit_air_tris) { s->audit_air_tris = tr; s->audit_air_x = x; s->audit_air_z = z; s->audit_air_h = hts[q]; }
                        }
                    g_air_r = 0.0; g_draw_cap = DRAW_CAP;
                }
                if (((int)x % 64) == 8 && ((int)z % 64) == 8) {
                    /* helicopter: 150 m above sea, pitch -30 deg (cos 0.866, sin -0.5) */
                    c = make_cam(x, 150.0, z, yaw8[k][0], yaw8[k][1], 0.86602540378443865, -0.5);
                    view_cost(t, &c, box, apron_tris, &tr, &dr);
                    if (tr > s->audit_alt_tris) { s->audit_alt_tris = tr; s->audit_alt_draws = dr; }
                }
            }
        }
    if (getenv("AUDIT_AT")) {              /* dev: one view "x z yaw_deg [height]" with its breakdown */
        double ax = 0, az = 0, ay = 0, hgt = 1.8;
        if (sscanf(getenv("AUDIT_AT"), "%lf %lf %lf %lf", &ax, &az, &ay, &hgt) >= 3) {
            const double ground = hm_bilinear(m, ax, az), r = ay * 3.14159265358979 / 180.0;
            Cam c = make_cam(ax, (ground > MAP_SEA_LEVEL_M ? ground : MAP_SEA_LEVEL_M) + hgt, az, cos(r), sin(r), 1.0, 0.0);
            uint32_t tr, dr;
            g_audit_debug = 1;
            view_cost(t, &c, box, apron_tris, &tr, &dr);
            g_audit_debug = 0;
            fprintf(stderr, "  view at %.1f %.1f yaw %.0f: %u tris, %u draws\n", ax, az, ay, tr, dr);
        }
    }
    if (getenv("BAKER_DEBUG")) {           /* breakdown of the worst eye-height view */
        const int k = (int)(s->audit_yaw / 45.0);
        const double ground = hm_bilinear(m, s->audit_x, s->audit_z);
        Cam c = make_cam(s->audit_x, (ground > MAP_SEA_LEVEL_M ? ground : MAP_SEA_LEVEL_M) + 1.8, s->audit_z,
                         yaw8[k][0], yaw8[k][1], 1.0, 0.0);
        uint32_t tr, dr;
        g_audit_debug = 1;
        view_cost(t, &c, box, apron_tris, &tr, &dr);
        g_audit_debug = 0;
        fprintf(stderr, "  worst view total %u tris, %u draws (apron %u tris)\n", tr, dr, apron_tris);
    }
}
