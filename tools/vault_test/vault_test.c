/* Survive Royale - host window-vault sweep (never part of the APK).
 *
 * Loads the locked assets/map.bin with the game's own loader (src/world/map.c)
 * through a file-backed shim of the Android asset API, then for every window
 * pane of every building and both of its sides: stands the player in front,
 * walks into the window with the real player_step, asks player_can_vault,
 * runs the vault to the end and classifies where the player ended up.
 *
 *   vault_test.exe <assets dir> [sweep|selftest|pose <out.bmp>] [-v]
 *   vault_test.exe <assets dir> drop <out.bin> <height m> <script> [auto-open m]
 *       the descent with a scripted stick (draw it with tools/vault_test/drop_strip.py)
 *   vault_test.exe <assets dir> run <out.bin> <SECS:DEG:STICK,...> [armed] [crouch] [aim]
 *       running at any angle to the camera (draw it with tools/vault_test/run_strip.py)
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <android/asset_manager.h>
#include <android/log.h>

#include "actorsfile.h"
#include "config.h"
#include "game/anim.h"
#include "game/camera.h"
#include "game/game.h"
#include "world/collide.h"
#include "world/map.h"

/* ---- shims ------------------------------------------------------------------- */

struct AAsset { uint8_t *data; long len; };
static char s_dir[512];

AAsset *AAssetManager_open(AAssetManager *mgr, const char *name, int mode)
{
    (void)mgr; (void)mode;
    char path[700];
    snprintf(path, sizeof path, "%s/%s", s_dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    AAsset *a = (AAsset *)calloc(1, sizeof *a);
    a->data = (uint8_t *)malloc((size_t)n);
    a->len = n;
    if (fread(a->data, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(a->data); free(a); return NULL; }
    fclose(f);
    return a;
}
const void *AAsset_getBuffer(AAsset *a) { return a->data; }
off_t AAsset_getLength(AAsset *a) { return (off_t)a->len; }
int AAsset_isAllocated(AAsset *a) { (void)a; return 0; }
void AAsset_close(AAsset *a) { if (a) { free(a->data); free(a); } }

static int s_verbose, s_cam_pane = -1, s_cam_debug;
int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    (void)tag;
    if (prio < ANDROID_LOG_WARN && !s_verbose && strncmp(fmt, "player selftest", 15) != 0) return 0;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    return 0;
}
void log_long(const char *prefix, const char *text) { printf("%s %s\n", prefix, text); }

/* ---- helpers ----------------------------------------------------------------- */

static World s_world;
static GameState s_game;
static const char *k_type[MAP_HOUSE_TYPES] = { "cottage", "family", "two-storey", "flat", "barn", "shed", "bunker", "tower",
                                               "lodge", "cabin", "hotel", "wingL", "wingR", "lighthse", "hangar", "warehse",
                                               "factory", "office", "cmdtower", "cmdhall", "barracks", "guard", "t22", "t23",
                                               "t24", "t25", "t26", "t27", "t28", "t29", "t30", "t31" };

static float ground_at(const World *w, float x, float y, float z)
{
    float g = world_height(w, x, z);
    const float f = collide_floor_top(w, x, z, y + COLL_STEP_M);
    return f > g ? f : g;
}

/* Deepest overlap of a body cylinder (radius r, y0..y1) with MOVE colliders, metres. */
static float body_overlap(const World *w, float x, float z, float y0, float y1, float r, int *which)
{
    float worst = 0.0f;
    const int cx0 = (int)((x - r) / MAP_GRID_CELL_M), cx1 = (int)((x + r) / MAP_GRID_CELL_M);
    const int cz0 = (int)((z - r) / MAP_GRID_CELL_M), cz1 = (int)((z + r) / MAP_GRID_CELL_M);
    for (int cz = cz0; cz <= cz1; ++cz)
        for (int cx = cx0; cx <= cx1; ++cx) {
            if (cx < 0 || cz < 0 || cx >= (int)MAP_GRID_COUNT || cz >= (int)MAP_GRID_COUNT) continue;
            const int cell = cz * (int)MAP_GRID_COUNT + cx;
            for (uint32_t k = 0; k < w->grid_count[cell]; ++k) {
                const int i = w->grid_idx[w->grid_first[cell] + k];
                const Collider *c = &w->colliders[i];
                if (!(c->flags & MAP_COLL_MOVE) || (w->coll_off && w->coll_off[i])) continue;
                if (c->y1 <= y0 || c->y0 >= y1) continue;
                float pen;
                if (c->type == MAP_COLL_CYL) {
                    const float dx = x - c->cx, dz = z - c->cz;
                    pen = c->r + r - sqrtf(dx * dx + dz * dz);
                } else {
                    const float qx = x < c->x0 ? c->x0 : (x > c->x1 ? c->x1 : x);
                    const float qz = z < c->z0 ? c->z0 : (z > c->z1 ? c->z1 : z);
                    const float dx = x - qx, dz = z - qz;
                    pen = r - sqrtf(dx * dx + dz * dz);
                }
                const float vy = (c->y1 < y1 ? c->y1 : y1) - (c->y0 > y0 ? c->y0 : y0);
                if (vy < pen) pen = vy;
                if (pen > worst) { worst = pen; *which = i; }
            }
        }
    return worst;
}

/* ---- pose pictures: the real vault on a real window, the soldier mesh posed by anim.c ---- */

static AnimSkeleton s_sk;
static const uint8_t *s_vb, *s_ib;
static uint32_t s_nv, s_ni;
static const uint8_t *s_cvb, *s_cib;                       /* the parachute mesh (drop mode) */
static uint32_t s_cnv, s_cni;

static int load_actors(void)
{
    AAsset *a = AAssetManager_open(NULL, "actors.bin", AASSET_MODE_BUFFER);
    if (!a) return 0;
    const uint8_t *d = (const uint8_t *)AAsset_getBuffer(a);
    const char *err = container_validate(d, (uint32_t)AAsset_getLength(a), ACTORSFILE_MAGIC, ACTORSFILE_VERSION);
    uint32_t off, size, count, stride;
    if (err || !container_find_section(d, ACTSEC_SKELETON, &off, &size, &count, &stride)) return 0;
    for (int p = 0; p < ACT_PART_COUNT; ++p) {
        const uint8_t *e = d + off + p * ACT_BONE_SIZE;
        s_sk.pivot[p][0] = (float)(int16_t)le_rd16(e + ABN_PIVOT_X);
        s_sk.pivot[p][1] = (float)(int16_t)le_rd16(e + ABN_PIVOT_Y);
        s_sk.pivot[p][2] = (float)(int16_t)le_rd16(e + ABN_PIVOT_Z);
        s_sk.parent[p] = e[ABN_PARENT];
        if (s_verbose)
            printf("part %2d parent %3d pivot %6.3f %6.3f %6.3f m\n", p, s_sk.parent[p], s_sk.pivot[p][0] / ACTORS_MESH_UNITS,
                   s_sk.pivot[p][1] / ACTORS_MESH_UNITS, s_sk.pivot[p][2] / ACTORS_MESH_UNITS);
    }
    s_sk.ready = 1;
    if (!container_find_section(d, ACTSEC_SOLDIER_L0, &off, &size, &count, &stride)) return 0;
    s_nv = le_rd32(d + off);
    s_ni = le_rd32(d + off + 4);
    s_vb = d + off + 8u;
    s_ib = s_vb + s_nv * MAP_VERTEX_STRIDE;
    if (container_find_section(d, ACTSEC_CHUTE, &off, &size, &count, &stride)) {
        s_cnv = le_rd32(d + off);
        s_cni = le_rd32(d + off + 4);
        s_cvb = d + off + 8u;
        s_cib = s_cvb + s_cnv * MAP_VERTEX_STRIDE;
    }
    return 1;                                              /* the asset stays open (host tool) */
}

/* What main_android.c feeds the animation each sim step (keep in step with it). */
static void fill_anim_input(AnimInput *ain, const Player *pl, float sdt, float yaw)
{
    memset(ain, 0, sizeof *ain);
    ain->vx = (pl->x - pl->px) / sdt;
    ain->vz = (pl->z - pl->pz) / sdt;
    ain->vy = pl->vy;
    ain->view_yaw = yaw;
    ain->on_ground = pl->on_ground;
    ain->face_view = 1;
    ain->vault = player_vault_u(pl);
    if (pl->vaulting) { ain->view_yaw = pl->vault_yaw; player_vault_hand(pl, ain->vault_hand); }
}

/* ---- one vault, traced ---------------------------------------------------------- */

typedef struct Pane { int idx, house, thin_x, upper; float cx, cz, half_t, width, sill, top; } Pane;

typedef struct VaultTrace {
    int   steps;                 /* sim steps from JUMP to standing */
    float clip;                  /* body cylinder (r 0.2, tucked) inside other colliders, m */
    int   clip_c;
    float pen, gun;              /* posed mesh / gun inside the window's wall, m */
    int   pen_part;
    int   cam_wall;              /* steps with the camera inside or within the near plane of a wall */
    int   cam_hidden;            /* steps with a wall between the camera and the soldier */
    float cam_jump;              /* largest camera move in one step, m */
} VaultTrace;

/* Deepest posed-mesh vertex inside the window's wall (outside the opening), metres. */
static void mesh_wall_pen(const Player *p, const AnimState *as, int armed, const Pane *pn, float nx, float nz,
                          float *body, int *part_out, float *gun)
{
    AnimPose pose;
    static float bones[ACT_PART_COUNT * 12];
    anim_pose(as, 0.0f, 0.0f, armed, &pose);
    anim_bones(&pose, &s_sk, bones);
    const float by = as->body_yaw * 0.017453293f, fx = sinf(by), fz = -cosf(by);   /* model -z in the world */
    const float rx = cosf(by), rz = sinf(by);                                       /* model +x in the world */
    (void)nx; (void)nz;
    *body = 0.0f; *gun = 0.0f; *part_out = -1;
    for (uint32_t i = 0; i < s_nv; ++i) {
        const uint8_t *e = s_vb + i * MAP_VERTEX_STRIDE;
        const int part = (int16_t)le_rd16(e + 6);
        const float *B = bones + part * 12;
        if (B[0] == 0.0f && B[5] == 0.0f && B[10] == 0.0f) continue;
        const float m[3] = { (float)(int16_t)le_rd16(e), (float)(int16_t)le_rd16(e + 2), (float)(int16_t)le_rd16(e + 4) };
        float q[3];
        for (int r = 0; r < 3; ++r) q[r] = (B[r * 4] * m[0] + B[r * 4 + 1] * m[1] + B[r * 4 + 2] * m[2] + B[r * 4 + 3]) / ACTORS_MESH_UNITS;
        const float wx = p->x + rx * q[0] - fx * q[2], wz = p->z + rz * q[0] - fz * q[2], wy = p->y + q[1];
        const float along = pn->thin_x ? wx - pn->cx : wz - pn->cz, lat = pn->thin_x ? wz - pn->cz : wx - pn->cx;
        const float a = fabsf(along);
        if (a >= pn->half_t || fabsf(lat) > pn->width * 0.5f + 1.0f) continue;
        float d = pn->half_t - a;
        const float d2 = wy < pn->sill ? pn->sill - wy : (wy > pn->top ? wy - pn->top
                                                          : (fabsf(lat) > pn->width * 0.5f ? fabsf(lat) - pn->width * 0.5f : 0.0f));
        if (d2 < d) d = d2;
        if (part == ACT_RIFLE) { if (d > *gun) *gun = d; }
        else if (d > *body) { *body = d; *part_out = part; }
    }
}

/* Distance from a point to the nearest CAMERA box other than `skip` (negative inside). */
static float wall_dist(const World *w, const float c[3], int skip)
{
    float best = 9.0f;
    const int gx = (int)(c[0] / MAP_GRID_CELL_M), gz = (int)(c[2] / MAP_GRID_CELL_M);
    for (int cz = gz - 1; cz <= gz + 1; ++cz)
        for (int cx = gx - 1; cx <= gx + 1; ++cx) {
            if (cx < 0 || cz < 0 || cx >= (int)MAP_GRID_COUNT || cz >= (int)MAP_GRID_COUNT) continue;
            const int cell = cz * (int)MAP_GRID_COUNT + cx;
            for (uint32_t k = 0; k < w->grid_count[cell]; ++k) {
                const int i = w->grid_idx[w->grid_first[cell] + k];
                const Collider *b = &w->colliders[i];
                if (i == skip || b->type != MAP_COLL_BOX || !(b->flags & MAP_COLL_CAMERA)) continue;
                if (b->flags == MAP_COLL_CAMERA) continue;                 /* other window panes: see-through */
                if (w->coll_off && w->coll_off[i]) continue;
                const float dx = fmaxf(b->x0 - c[0], c[0] - b->x1), dy = fmaxf(b->y0 - c[1], c[1] - b->y1);
                const float dz = fmaxf(b->z0 - c[2], c[2] - b->z1);
                float d;
                if (dx <= 0.0f && dy <= 0.0f && dz <= 0.0f) d = fmaxf(dx, fmaxf(dy, dz));
                else { const float ox = fmaxf(dx, 0.0f), oy = fmaxf(dy, 0.0f), oz = fmaxf(dz, 0.0f); d = sqrtf(ox * ox + oy * oy + oz * oz); }
                if (d < best) best = d;
            }
        }
    return best;
}

/* JUMP at the window and run to standing, tracing the body, the posed mesh and the camera. */
static void run_vault(const World *w, const Pane *pn, Player *p, float yaw, float nx, float nz, VaultTrace *tr)
{
    memset(tr, 0, sizeof *tr);
    tr->clip_c = tr->pen_part = -1;
    s_cam_debug = pn->idx == s_cam_pane;
    GameInput in;
    memset(&in, 0, sizeof in);
    in.jump_pressed = 1;
    AnimState as;
    anim_init(&as, yaw);
    const float sdt = 1.0f / 60.0f, pitch = -8.0f;
    float prev[3] = { 0, 0, 0 };
    int have_prev = 0, after = -1;
    for (int f = 0; f < 300; ++f) {
        player_step(p, w, &in, sdt, yaw);
        in.jump_pressed = 0;
        AnimInput ain;
        fill_anim_input(&ain, p, sdt, yaw);
        anim_step(&as, &ain, sdt);
        if (p->vaulting) {
            int cc = -1;
            const float o = body_overlap(w, p->x, p->z, p->y + 0.1f, p->y + 0.8f, 0.2f, &cc);
            if (o > tr->clip) { tr->clip = o; tr->clip_c = cc; }
            float pen, gun;
            int part;
            mesh_wall_pen(p, &as, 1, pn, nx, nz, &pen, &part, &gun);
            if (pen > tr->pen) { tr->pen = pen; tr->pen_part = part; }
            if (gun > tr->gun) tr->gun = gun;
        }
        /* the camera exactly as main_android.c builds it */
        CameraView cv;
        const float feet[3] = { p->x, p->y, p->z };
        camera_third_person(&cv, w, feet, yaw, pitch, 0);
        if (p->vaulting) camera_vault(&cv, w, p, feet, pitch);
        const float wd = wall_dist(w, cv.pos, p->vault_pane);
        if (wd < 0.15f) tr->cam_wall++;               /* the near plane (0.2 m) would cut into it */
        if (s_cam_debug) {
            const float al = pn->thin_x ? cv.pos[0] - pn->cx : cv.pos[2] - pn->cz, lt = pn->thin_x ? cv.pos[2] - pn->cz : cv.pos[0] - pn->cx;
            const float pal = pn->thin_x ? p->x - pn->cx : p->z - pn->cz;
            printf("  step %3d u %.2f player along %+.2f y-sill %+.2f | cam along %+.2f lat %+.2f y-sill %+.2f wall %.2f\n", f,
                   player_vault_u(p), pal * -(pn->thin_x ? nx : nz), p->y - pn->sill, al * -(pn->thin_x ? nx : nz), lt,
                   cv.pos[1] - pn->sill, wd);
        }
        {   /* a wall between the camera and the soldier's chest? */
            const float chest[3] = { p->x, p->y + (p->vaulting ? 0.6f : 1.2f), p->z };
            float d[3] = { chest[0] - cv.pos[0], chest[1] - cv.pos[1], chest[2] - cv.pos[2] };
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len > 0.05f) {
                for (int k = 0; k < 3; ++k) d[k] /= len;
                RayHit hit;
                if (world_raycast(w, cv.pos, d, len, MAP_COLL_CAMERA, 0, &hit) && hit.kind == RAY_HIT_COLLIDER &&
                    w->colliders[hit.collider].flags != MAP_COLL_CAMERA)
                    tr->cam_hidden++;
            }
        }
        if (have_prev) {
            const float dx = cv.pos[0] - prev[0], dy = cv.pos[1] - prev[1], dz = cv.pos[2] - prev[2];
            const float j = sqrtf(dx * dx + dy * dy + dz * dz);
            if (j > tr->cam_jump) tr->cam_jump = j;
        }
        memcpy(prev, cv.pos, sizeof prev);
        have_prev = 1;
        if (after < 0 && !p->vaulting && p->on_ground) { after = f; tr->steps = f + 1; }
        if (after >= 0 && f >= after + 20) break;             /* the camera settles behind */
    }
    if (after < 0) tr->steps = 300;
}

/* ---- the sweep ---------------------------------------------------------------- */

enum {
    R_OK, R_OK_LONGDROP, R_NOT_OFFERED, R_WRONG_SIDE, R_IN_COLLIDER, R_FELL_THROUGH, R_NOT_LANDED, R_CLIP,
    R_CAMERA, R_COUNT
};
static const char *k_res[R_COUNT] = { "ok", "ok (long drop)", "NOT OFFERED", "WRONG SIDE", "STUCK IN COLLIDER",
                                      "FELL THROUGH", "NOT LANDED", "BODY CLIPS WALL", "CAMERA IN WALL" };
enum { N_UNREACH, N_RISE, N_REACH, N_LATERAL, N_FACING, N_LANDING, N_CELL, N_OTHER, N_COUNT };
static const char *k_why[N_COUNT] = { "sill out of reach (n/a)", "sill rise", "too far", "off to the side", "facing",
                                      "landing blocked", "pane not in player's grid cell", "other" };


/* Why is this pane not offered at (x, y, z) facing yaw? Mirrors the vault rules. */
static int diagnose(const World *w, const Pane *pn, float x, float y, float z, float yaw)
{
    const float rise = pn->sill - y;
    if (rise < VAULT_SILL_MIN_M || rise > VAULT_SILL_MAX_M) return N_RISE;
    const float d = pn->thin_x ? x - pn->cx : z - pn->cz, lat = pn->thin_x ? z - pn->cz : x - pn->cx;
    if (fabsf(d) > VAULT_REACH_M + pn->half_t) return N_REACH;
    if (fabsf(lat) > pn->width * 0.5f + 0.15f) return N_LATERAL;
    const float ya = yaw * 0.017453293f, fx = sinf(ya), fz = -cosf(ya);
    const float nx = pn->thin_x ? (d > 0 ? -1.0f : 1.0f) : 0.0f, nz = pn->thin_x ? 0.0f : (d > 0 ? -1.0f : 1.0f);
    if (fx * nx + fz * nz < VAULT_FACING_COS) return N_FACING;
    const int cell = (int)(z / MAP_GRID_CELL_M) * (int)MAP_GRID_COUNT + (int)(x / MAP_GRID_CELL_M);
    int in_cell = 0;
    for (uint32_t k = 0; k < w->grid_count[cell]; ++k)
        if (w->grid_idx[w->grid_first[cell] + k] == pn->idx) in_cell = 1;
    if (!in_cell) return N_CELL;
    return N_LANDING;
}

typedef struct Stats { int n, res[R_COUNT], why[N_COUNT]; } Stats;

static void run_sweep(int verbose)
{
    const World *w = &s_world;
    static Stats by_type[MAP_HOUSE_TYPES][2][2];    /* [type][upper][from inside] */
    Stats total;
    memset(by_type, 0, sizeof by_type);
    memset(&total, 0, sizeof total);
    int npanes = 0, nslits = 0, nhigh = 0;
    float worst_clip = 0.0f, worst_pen = 0.0f, worst_gun = 0.0f, worst_cam = 0.0f;
    int cam_wall_total = 0, cam_hidden_total = 0;
    float sum_t = 0.0f;
    int nt = 0;
    double grid_ok = 0, grid_n = 0;
    for (uint32_t i = 0; i < w->ncolliders; ++i) {
        const Collider *c = &w->colliders[i];
        if (c->type != MAP_COLL_BOX || c->flags != MAP_COLL_CAMERA || c->owner == MAP_COLL_OWNER_NONE) continue;
        if (c->owner >= (uint16_t)w->nhouses) continue;
        Pane pn;
        pn.idx = (int)i;
        pn.house = c->owner;
        const MapHouse *h = &w->houses[pn.house];
        const float ex = c->x1 - c->x0, ez = c->z1 - c->z0;
        pn.thin_x = ex < ez;
        pn.cx = (c->x0 + c->x1) * 0.5f; pn.cz = (c->z0 + c->z1) * 0.5f;
        pn.half_t = (pn.thin_x ? ex : ez) * 0.5f;
        pn.width = pn.thin_x ? ez : ex;
        pn.sill = c->y0; pn.top = c->y1;
        pn.upper = pn.sill - h->y > 2.5f;
        ++npanes;
        if (pn.top - pn.sill < 0.6f) { ++nslits; continue; }            /* bunker firing slit: must stay refused */
        for (int side = 0; side < 2; ++side) {
            const float s = side ? -1.0f : 1.0f;
            const float nx = pn.thin_x ? s : 0.0f, nz = pn.thin_x ? 0.0f : s;   /* towards the standing side */
            const int inside = ((h->x - pn.cx) * nx + (h->z - pn.cz) * nz) > 0.0f;
            const float yaw = atan2f(-nx, nz) / 0.017453293f;               /* facing -n, the window */
            Stats *st = &by_type[h->type][pn.upper][inside];
            Player p;
            memset(&p, 0, sizeof p);
            float sx = pn.cx + nx * (pn.half_t + 1.3f), sz = pn.cz + nz * (pn.half_t + 1.3f);
            float gy = ground_at(w, sx, pn.sill - 0.3f, sz);
            int r = -1, why = -1;
            if (pn.sill - gy > 2.3f || pn.sill - gy < 0.0f) {
                if (pn.sill - gy > 2.3f && !inside) ++nhigh;
                why = N_UNREACH;                                         /* upper storey from outside, barn lofts */
                st->why[why]++; total.why[why]++;
                if (verbose) printf("pane %5d %-10s %s %s  n/a: sill %.2f m above the ground\n", pn.idx, k_type[h->type],
                                    pn.upper ? "upper" : "groun", inside ? "in " : "out", pn.sill - gy);
                continue;
            }
            st->n++; total.n++;
            p.x = p.px = sx; p.z = p.pz = sz; p.y = p.py = gy; p.on_ground = 1;
            collide_resolve(w, &p.x, &p.z, p.y, PLAYER_HEIGHT_M, PLAYER_RADIUS_M);
            GameInput in;
            memset(&in, 0, sizeof in);
            in.move_y = -1.0f;
            for (int f = 0; f < 42; ++f) player_step(&p, w, &in, 1.0f / 60.0f, yaw);   /* walk into the window */
            if (p.y < gy - 0.5f) {                     /* fell into a stairwell on the way: start at the sill */
                memset(&p, 0, sizeof p);
                p.x = p.px = pn.cx + nx * (pn.half_t + 0.45f); p.z = p.pz = pn.cz + nz * (pn.half_t + 0.45f);
                p.y = p.py = gy; p.on_ground = 1;
                for (int f = 0; f < 20; ++f) player_step(&p, w, &in, 1.0f / 60.0f, yaw);
            }
            in.move_y = 0.0f;
            player_step(&p, w, &in, 1.0f / 60.0f, yaw);
            /* how robust is the offer around this spot (lateral, yaw, distance)? */
            for (int a = -2; a <= 2; ++a)
                for (int l = -2; l <= 2; ++l)
                    for (int dd = 0; dd < 3; ++dd) {
                        Player q = p;
                        q.x += (pn.thin_x ? 0.0f : 1.0f) * l * 0.18f + nx * dd * 0.25f;
                        q.z += (pn.thin_x ? 1.0f : 0.0f) * l * 0.18f + nz * dd * 0.25f;
                        grid_ok += player_can_vault(&q, w, yaw + a * 20.0f);
                        grid_n += 1.0;
                    }
            if (!player_can_vault(&p, w, yaw)) {
                r = R_NOT_OFFERED;
                why = diagnose(w, &pn, p.x, p.y, p.z, yaw);
            } else {
                const float y_start = p.y;
                VaultTrace tr;
                run_vault(w, &pn, &p, yaw, nx, nz, &tr);
                const int f = tr.steps;
                sum_t += (float)f / 60.0f; ++nt;
                const float dend = (p.x - pn.cx) * nx + (p.z - pn.cz) * nz;
                float ex2 = p.x, ez2 = p.z;
                const int pushed = collide_resolve(w, &ex2, &ez2, p.y, PLAYER_HEIGHT_M, PLAYER_RADIUS_M) &&
                                   fabsf(ex2 - p.x) + fabsf(ez2 - p.z) > 0.05f;
                const float gexp = ground_at(w, p.x, pn.sill + 0.1f, p.z);
                if (!p.on_ground || p.vaulting) r = R_NOT_LANDED;
                else if (dend > -pn.half_t) r = R_WRONG_SIDE;
                else if (pushed) r = R_IN_COLLIDER;
                else if (p.y < gexp - 0.3f) r = R_FELL_THROUGH;
                else if (tr.clip > 0.12f || tr.pen > 0.15f) r = R_CLIP;
                else if (tr.cam_wall || tr.cam_hidden > 6) r = R_CAMERA;
                else r = pn.sill - p.y > 2.0f ? R_OK_LONGDROP : R_OK;
                if (tr.clip > worst_clip) worst_clip = tr.clip;
                if (tr.pen > worst_pen) worst_pen = tr.pen;
                if (tr.gun > worst_gun) worst_gun = tr.gun;
                if (tr.cam_jump > worst_cam) worst_cam = tr.cam_jump;
                cam_wall_total += tr.cam_wall;
                cam_hidden_total += tr.cam_hidden;
                if (verbose || (r != R_OK && r != R_OK_LONGDROP))
                    printf("pane %5d %-10s %s %s  %-17s start %.2f %.2f y %.2f -> end %.2f %.2f y %.2f (beyond %.2f) "
                           "drop %.2f t %.2f | clip %.2f (coll %d) mesh-in-wall %.2f (part %d) gun %.2f | cam: in-wall %d, "
                           "player-hidden %d steps, max step %.2f m\n",
                           pn.idx, k_type[h->type], pn.upper ? "upper" : "groun", inside ? "in " : "out", k_res[r], sx, sz,
                           y_start, p.x, p.z, p.y, -dend, pn.sill - p.y, (float)f / 60.0f, tr.clip, tr.clip_c, tr.pen,
                           tr.pen_part, tr.gun, tr.cam_wall, tr.cam_hidden, tr.cam_jump);
            }
            st->res[r]++; total.res[r]++;
            if (why >= 0) {
                st->why[why]++; total.why[why]++;
                if (verbose || why != N_UNREACH)
                    printf("pane %5d %-10s %s %s  NOT OFFERED: %-28s at %.2f %.2f y %.2f sill %.2f (rise %.2f) top %.2f w %.2f\n",
                           pn.idx, k_type[h->type], pn.upper ? "upper" : "groun", inside ? "in " : "out", k_why[why], p.x,
                           p.z, p.y, pn.sill, pn.sill - p.y, pn.top, pn.width);
            }
        }
    }
    printf("\n== window panes %d (bunker slits %d skipped: must be refused), high sills seen from outside %d\n", npanes,
           nslits, nhigh);
    printf("%-11s %-6s %-4s %5s %5s %5s %6s %6s %6s %6s %6s %6s %5s | not offered: rise reach lat face land cell\n", "type",
           "floor", "from", "tries", "ok", "okFar", "noOff", "wrong", "inCol", "fell", "air", "clip", "cam");
    for (int t = 0; t < (int)MAP_HOUSE_TYPES; ++t)
        for (int u = 0; u < 2; ++u)
            for (int in = 0; in < 2; ++in) {
                const Stats *s = &by_type[t][u][in];
                if (!s->n && !s->why[N_UNREACH]) continue;
                printf("%-11s %-6s %-4s %5d %5d %5d %6d %6d %6d %6d %6d %6d %5d |   %4d %5d %3d %4d %4d %4d   (n/a %d)\n", k_type[t],
                       u ? "upper" : "ground", in ? "in" : "out", s->n, s->res[R_OK], s->res[R_OK_LONGDROP],
                       s->res[R_NOT_OFFERED], s->res[R_WRONG_SIDE], s->res[R_IN_COLLIDER], s->res[R_FELL_THROUGH],
                       s->res[R_NOT_LANDED], s->res[R_CLIP], s->res[R_CAMERA], s->why[N_RISE], s->why[N_REACH], s->why[N_LATERAL],
                       s->why[N_FACING], s->why[N_LANDING], s->why[N_CELL], s->why[N_UNREACH]);
            }
    printf("TOTAL tries %d: ok %d, ok with a long drop %d, not offered %d, wrong side %d, in collider %d, fell %d, "
           "not landed %d, clip %d, camera %d\n", total.n, total.res[R_OK], total.res[R_OK_LONGDROP], total.res[R_NOT_OFFERED],
           total.res[R_WRONG_SIDE], total.res[R_IN_COLLIDER], total.res[R_FELL_THROUGH], total.res[R_NOT_LANDED],
           total.res[R_CLIP], total.res[R_CAMERA]);
    printf("not offered by reason: rise %d, reach %d, lateral %d, facing %d, landing %d, cell %d\n", total.why[N_RISE],
           total.why[N_REACH], total.why[N_LATERAL], total.why[N_FACING], total.why[N_LANDING], total.why[N_CELL]);
    printf("offer robustness (lateral +-0.36 m, yaw +-40 deg, 0..0.5 m back): %.1f%% offered\n",
           grid_n > 0 ? 100.0 * grid_ok / grid_n : 0.0);
    printf("mean vault-to-standing time %.2f s; worst: body cylinder in colliders %.2f m, posed mesh in the window wall %.2f m, "
           "gun in the wall %.2f m\n", nt ? sum_t / (float)nt : 0.0f, worst_clip, worst_pen, worst_gun);
    printf("camera: steps inside/at a wall %d, steps with the player hidden behind a wall %d, largest step %.2f m\n",
           cam_wall_total, cam_hidden_total, worst_cam);
    printf("PASS RATE %.1f%%\n", total.n ? 100.0 * (total.res[R_OK] + total.res[R_OK_LONGDROP]) / total.n : 0.0);
}

#define PW 190
#define PH 300
#define PS 100.0f                                          /* pixels per metre */

typedef struct Frame { Player p; AnimState s; } Frame;

static void put_px(uint8_t *img, int iw, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || y < 0 || x >= iw || y >= PH) return;
    uint8_t *q = img + ((size_t)y * (size_t)iw + (size_t)x) * 3u;   /* BMP rows bottom-up: y up */
    q[0] = b; q[1] = g; q[2] = r;
}

/* The posed LOD0 mesh in metres (with the shader's joint blending), lifted by y. */
static void write_mesh(FILE *f, const float *bones, float y)
{
    for (uint32_t i = 0; i < s_nv; ++i) {
        const uint8_t *e = s_vb + i * MAP_VERTEX_STRIDE;
        const float m[3] = { (float)(int16_t)le_rd16(e), (float)(int16_t)le_rd16(e + 2), (float)(int16_t)le_rd16(e + 4) };
        const int part = (int16_t)le_rd16(e + 6), other = e[11] >> 4;
        const float wt = (float)(e[11] & 15) / 15.0f;
        float q[3];
        for (int r = 0; r < 3; ++r) {
            const float *A = bones + part * 12, *B = bones + other * 12;
            const float qa = A[r * 4] * m[0] + A[r * 4 + 1] * m[1] + A[r * 4 + 2] * m[2] + A[r * 4 + 3];
            const float qb = B[r * 4] * m[0] + B[r * 4 + 1] * m[1] + B[r * 4 + 2] * m[2] + B[r * 4 + 3];
            q[r] = (qa * (1.0f - wt) + qb * wt) / ACTORS_MESH_UNITS;
        }
        if (bones[part * 12] == 0.0f && bones[part * 12 + 5] == 0.0f && bones[part * 12 + 10] == 0.0f) q[0] = q[1] = q[2] = 1e4f;
        q[1] += y;
        fwrite(q, 4, 3, f);
    }
}

static FILE *open_mesh(const char *out, uint32_t nfr)
{
    FILE *f = fopen(out, "wb");
    if (!f) return NULL;
    fwrite(&nfr, 4, 1, f); fwrite(&s_nv, 4, 1, f); fwrite(&s_ni, 4, 1, f);
    for (uint32_t i = 0; i < s_nv; ++i) fwrite(s_vb + i * MAP_VERTEX_STRIDE + 8, 1, 3, f);
    for (uint32_t i = 0; i < s_ni; ++i) { const uint16_t v = le_rd16(s_ib + i * 2u); fwrite(&v, 2, 1, f); }
    return f;
}

/* ---- running at an angle while facing forward: the posed LOD0 mesh (with the shader's joint blending) ---- */
static int run_strafe(const char *out, float move_deg)
{
    if (!load_actors()) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    const World *w = &s_world;
    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = 500.0f; p.z = p.pz = 600.0f;
    p.y = p.py = world_height(w, p.x, p.z); p.on_ground = 1;
    AnimState as;
    anim_init(&as, 0.0f);
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_x = sinf(move_deg * 0.017453293f);
    in.move_y = -cosf(move_deg * 0.017453293f);
    const float sdt = 1.0f / 60.0f;
    FILE *f = open_mesh(out, 6);
    if (!f) return 1;
    static float bones[ACT_PART_COUNT * 12];
    for (int fr = 0; fr < 90 + 6 * 7; ++fr) {
        player_step(&p, w, &in, sdt, 0.0f);
        AnimInput ain;
        fill_anim_input(&ain, &p, sdt, 0.0f);
        anim_step(&as, &ain, sdt);
        if (fr < 90 || (fr - 90) % 7) continue;
        AnimPose pose;
        anim_pose(&as, 0.0f, 0.0f, 1, &pose);
        anim_bones(&pose, &s_sk, bones);
        memset(bones + ACT_HELMET * 12, 0, 12 * sizeof(float));       /* basic clothes: no helmet, vest or pack */
        memset(bones + ACT_VEST * 12, 0, 12 * sizeof(float));
        memset(bones + ACT_PACK * 12, 0, 12 * sizeof(float));
        if (fr == 90) printf("strafe %.0f deg: body yaw %.1f, leg yaw %.1f, speed %.2f m/s\n", move_deg, as.body_yaw, as.leg_yaw, as.speed);
        write_mesh(f, bones, 0.0f);
    }
    fclose(f);
    return 0;
}

/* ---- a jump on flat ground: every step's posed mesh, plus foot and smoothness checks ---- */
static int run_jump(const char *out, float stick, int armed, int warm)
{
    if (!load_actors()) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = 815.0f; p.z = p.pz = 575.0f;                 /* the Quarry pit floor: level */
    p.y = p.py = world_height(&s_world, p.x, p.z); p.on_ground = 1;
    AnimState as;
    anim_init(&as, 0.0f);
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_y = -stick;
    const float sdt = 1.0f / 57.42f;
    const int N = 84;
    FILE *f = open_mesh(out, (uint32_t)N);
    if (!f) return 1;
    static float bones[ACT_PART_COUNT * 12];
    AnimPose prev;
    memset(&prev, 0, sizeof prev);
    float worst = 0.0f, worst_root = 0.0f, low = 1.0f;
    int wp = 0, wf = 0, wrf = 0, lowf = 0;
    for (int fr = -warm; fr < N; ++fr) {
        in.jump_pressed = fr == 4;
        player_step(&p, &s_world, &in, sdt, 0.0f);
        AnimInput ain;
        fill_anim_input(&ain, &p, sdt, 0.0f);
        anim_step(&as, &ain, sdt);
        AnimPose pose;
        const float gy = world_height(&s_world, p.x, p.z);
        anim_pose(&as, 0.0f, gy - p.y, armed, &pose);
        anim_bones(&pose, &s_sk, bones);
        if (fr > -warm) {
            for (int q = 0; q < ACT_PART_COUNT; ++q)
                for (int k = 0; k < 3; ++k) {
                    const float d = fabsf(pose.rot[q][k] - prev.rot[q][k]);
                    if (d > worst) { worst = d; wp = q; wf = fr; }
                }
            if (fabsf(pose.root_y - prev.root_y) > worst_root) { worst_root = fabsf(pose.root_y - prev.root_y); wrf = fr; }
        }
        prev = pose;
        float foot[2];
        for (int q = 0; q < 2; ++q) {
            const float *B = bones + (q ? ACT_SHIN_R : ACT_SHIN_L) * 12;
            const float m[3] = { (q ? 0.1f : -0.1f) * ACTORS_MESH_UNITS, 0.0f, 0.0f };
            foot[q] = (B[4] * m[0] + B[5] * m[1] + B[6] * m[2] + B[7]) / ACTORS_MESH_UNITS + p.y - gy;
            if (foot[q] < low) { low = foot[q]; lowf = fr; }
        }
        if (fr < 0) continue;
        if (s_verbose) printf("%2d ground %d u %.2f air %.2f land %.2f feet %+.3f %+.3f root %+.3f\n", fr, p.on_ground, as.jump_u, as.air, as.land, foot[0], foot[1], pose.root_y);
        write_mesh(f, bones, p.y - gy);
    }
    fclose(f);
    printf("jump stick %.1f armed %d: largest step %.1f deg (part %d, frame %d), root %.3f m (frame %d), lowest sole %+.3f m (frame %d)\n",
           stick, armed, worst, wp, wf, worst_root, wrf, low, lowf);
    return 0;
}

/* ---- the descent: freefall, parachute and touchdown with a scripted stick ----
 * Runs the real descent_step and anim_step as main_android.c does in MATCH_DROP and dumps the
 * bones of every step (the meshes once); tools/vault_test/drop_strip.py skins and draws them.
 * The drop is pinned above one spot (the drift is taken back after each step), so the height
 * above the ground does not depend on where the script steers. */
#define DROP_X        700.0f
#define DROP_Z        400.0f
#define DROP_SEGS     64
#define DROP_AFTER_S  1.5f                                 /* seconds dumped after touchdown */
#define DROP_MAX_S    240.0f
#define DROP_INFO     32                                   /* floats of state per frame */
#define DROP_REC      (DROP_INFO + ACT_PART_COUNT * 3 + ACT_PART_COUNT * 12 + 24)

typedef struct DropSeg { float secs, fwd, side, yaw_rate, pitch; int open; } DropSeg;
enum { DS_FALL = 0, DS_OPENING, DS_CHUTE, DS_GROUND, DS_COUNT };

static const char *k_part[ACT_PART_COUNT] = { "pelvis", "chest", "head", "helmet", "vest", "pack", "uarmL", "farmL", "uarmR",
                                              "farmR", "thighL", "shinL", "thighR", "shinR", "rifle", "shadow" };

/* "SECS:FWD:SIDE:YAWRATE[:PITCH],open,..." -> segments; -1 if it does not parse. PITCH = camera pitch (default: the game's -28). */
static int drop_script(const char *s, DropSeg *seg)
{
    int n = 0;
    if (!strcmp(s, "none")) return 0;
    while (*s) {
        if (n >= DROP_SEGS) return -1;
        DropSeg *g = &seg[n];
        memset(g, 0, sizeof *g);
        int used = 0;
        if (!strncmp(s, "open", 4)) { g->open = 1; used = 4; }
        else if (sscanf(s, "%f:%f:%f:%f%n", &g->secs, &g->fwd, &g->side, &g->yaw_rate, &used) != 4) return -1;
        s += used;
        g->pitch = -28.0f;
        if (*s == ':') { if (sscanf(s, ":%f%n", &g->pitch, &used) != 1) return -1; s += used; }
        ++n;
        if (*s == ',') ++s;
        else if (*s) return -1;
    }
    return n;
}

/* Angle between two bones' orientations, degrees (column scale removed). */
static float rot_between(const float *a, const float *b)
{
    double sum = 0.0;
    for (int j = 0; j < 3; ++j) {
        double la = 0.0, lb = 0.0;
        for (int i = 0; i < 3; ++i) { la += (double)a[i * 4 + j] * a[i * 4 + j]; lb += (double)b[i * 4 + j] * b[i * 4 + j]; }
        la = sqrt(la) + 1e-12; lb = sqrt(lb) + 1e-12;
        for (int i = 0; i < 3; ++i) { const double d = a[i * 4 + j] / la - b[i * 4 + j] / lb; sum += d * d; }
    }
    const double k = sqrt(sum) / 2.8284271;
    return (float)(2.0 * asin(k > 1.0 ? 1.0 : k) / 0.017453293);
}

static void bone_point(const float *B, float x, float y, float z, float out[3])   /* rest-pose metres -> posed metres */
{
    const float U = ACTORS_MESH_UNITS;
    for (int r = 0; r < 3; ++r) out[r] = B[r * 4] * x + B[r * 4 + 1] * y + B[r * 4 + 2] * z + B[r * 4 + 3] / U;
}
static float dist3(const float a[3], const float b[3])
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

typedef struct DropWorst { float v, t; int part, axis; } DropWorst;
static void worst_of(DropWorst *w, float v, float t, int part, int axis)
{
    if (v > w->v) { w->v = v; w->t = t; w->part = part; w->axis = axis; }
}

static int run_drop(const char *out, float height, const char *script, float auto_open)
{
    static DropSeg seg[DROP_SEGS];
    const int nseg = drop_script(script, seg);
    if (nseg < 0) { fprintf(stderr, "bad script: SECS:FWD:SIDE:YAWRATE or open, comma separated (or none)\n"); return 2; }
    if (!load_actors() || !s_cvb) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    const World *w = &s_world;
    const float sdt = 1.0f / 57.42f;
    FILE *f = fopen(out, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", out); return 1; }
    uint32_t hd[12] = { 0x504F5244u, 1u, 0u, DROP_REC, DROP_INFO, ACT_PART_COUNT, s_nv, s_ni, s_cnv, s_cni, 0u, 0u };   /* "DROP" */
    fwrite(hd, 4, 12, f);
    fwrite(s_vb, MAP_VERTEX_STRIDE, s_nv, f); fwrite(s_ib, 2, s_ni, f);
    fwrite(s_cvb, MAP_VERTEX_STRIDE, s_cnv, f); fwrite(s_cib, 2, s_cni, f);

    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = DROP_X; p.z = p.pz = DROP_Z;
    p.y = p.py = world_height(w, DROP_X, DROP_Z) + height;
    Descent d;
    descent_start(&d, &p, w);
    float yaw = 0.0f, pitch = -28.0f, went = 0.0f, went_open = 0.0f, left = 0.0f, land_t = 0.0f, t_open = -1.0f, t_land = -1.0f;
    AnimState as;
    anim_init(&as, yaw);
    DropSeg cur;
    memset(&cur, 0, sizeof cur);
    int si = 0, ground = 0, have = 0, have_c = 0;
    uint32_t nfr = 0;
    DropWorst jw[DS_COUNT], rw[DS_COUNT], root[DS_COUNT], hip[DS_COUNT], crot[DS_COUNT], cscl[DS_COUNT], cmov[DS_COUNT];
    memset(jw, 0, sizeof jw); memset(rw, 0, sizeof rw); memset(root, 0, sizeof root); memset(hip, 0, sizeof hip);
    memset(crot, 0, sizeof crot); memset(cscl, 0, sizeof cscl); memset(cmov, 0, sizeof cmov);
    static float rec[DROP_REC], bones[ACT_PART_COUNT * 12], cb[ACT_PART_COUNT * 12], pcb[24];
    static const float k_ident[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    AnimPose prev;
    memset(&prev, 0, sizeof prev);
    float proot[12], phip[3] = { 0, 0, 0 };
    memcpy(proot, k_ident, sizeof proot);
    float hang_sum[2] = { 0, 0 }, hang_max[2] = { 0, 0 }, tog_sum[2] = { 0, 0 }, hand_sum[2][3] = { { 0 } }, last_ff_h = 0.0f, low = 9.0f, low_t = 0.0f;
    int nhang = 0;
    for (float t = 0.0f; t < DROP_MAX_S; t += sdt) {
        /* script */
        int pull = 0;
        while (left <= 1e-4f && si < nseg) {
            if (seg[si].open) pull = 1;
            else { cur = seg[si]; left += cur.secs; }
            ++si;
        }
        if (left <= 1e-4f) { memset(&cur, 0, sizeof cur); cur.pitch = pitch; left = 0.0f; }
        else left -= sdt;
        yaw += cur.yaw_rate * sdt;
        {   /* the view is dragged there at 90 deg/s */
            const float dp = cur.pitch - pitch, st = 90.0f * sdt;
            pitch += dp > st ? st : (dp < -st ? -st : dp);
        }
        while (yaw > 180.0f) yaw -= 360.0f;
        while (yaw < -180.0f) yaw += 360.0f;
        GameInput in;
        memset(&in, 0, sizeof in);
        in.move_x = cur.side;
        in.move_y = -cur.fwd;
        /* sim, as in main_android.c */
        if (!ground) {
            if ((pull || d.height <= auto_open) && !d.chute) d.chute = 1;
            const int had = d.chute;
            p.x = DROP_X; p.z = DROP_Z;                    /* pinned: see above */
            if (descent_step(&d, &p, w, &in, sdt, yaw, pitch)) { ground = 1; t_land = t; land_t = 0.0f; }
            went += sqrtf(d.vh * d.vh + d.vs * d.vs) * sdt;
            if (!d.chute) went_open = went;
            if (!had && d.chute && (ground || d.height > auto_open)) d.chute = 0;   /* AUTOOPEN below the game's own height */
            if (d.chute && t_open < 0.0f) { t_open = t; last_ff_h = d.height; }
        } else {
            player_step(&p, w, &in, sdt, yaw);
            land_t += sdt;
        }
        AnimInput ain;
        fill_anim_input(&ain, &p, sdt, yaw);
        ain.freefall = (uint8_t)(!ground && !d.chute);
        ain.chute = (uint8_t)(!ground && d.chute);
        if (!ground) {
            ain.steer_f = -in.move_y;
            ain.steer_s = in.move_x;
            ain.chute_open = d.open;
            ain.drop_h = d.height;
            ain.view_pitch = pitch;
            ain.dive = d.dive;
        }
        anim_step(&as, &ain, sdt);
        const float gy = ground ? ground_at(w, p.x, p.y, p.z) : p.y - d.height;
        AnimPose pose;
        anim_pose(&as, 0.0f, gy - p.y, 0, &pose);
        pose.hidden |= 1u << ACT_HELMET | 1u << ACT_VEST | 1u << ACT_PACK | 1u << ACT_SHADOW;    /* basic clothes, as when dropping */
        anim_bones(&pose, &s_sk, bones);
        const int chute = !ground && d.chute;
        memset(cb, 0, sizeof cb);
        if (chute) anim_chute_bones(&as, cb);

        /* continuity */
        const int ph = ground ? DS_GROUND : (!d.chute ? DS_FALL : (t - t_open < 1.8f ? DS_OPENING : DS_CHUTE));
        float cur_root[12], hp[3];
        memcpy(cur_root, pose.has_root ? pose.root : k_ident, sizeof cur_root);
        bone_point(bones + ACT_PELVIS * 12, 0.0f, 0.95f, 0.0f, hp);
        if (have) {
            for (int q = 0; q < ACT_PART_COUNT; ++q) {
                if (pose.hidden & (1u << q)) continue;
                float a[12], b[12];
                const float zero[3] = { 0, 0, 0 };
                for (int k = 0; k < 3; ++k) {
                    float e = fmodf(fabsf(pose.rot[q][k] - prev.rot[q][k]), 360.0f);
                    if (e > 180.0f) e = 360.0f - e;
                    worst_of(&jw[ph], e, t, q, k);
                }
                anim_part_m34(pose.rot[q], zero, a);
                anim_part_m34(prev.rot[q], zero, b);
                worst_of(&rw[ph], rot_between(a, b), t, q, 0);
            }
            worst_of(&root[ph], rot_between(cur_root, proot), t, 0, 0);
            worst_of(&hip[ph], dist3(hp, phip), t, 0, 0);
        }
        if (chute && have_c) {
            float a[3], b[3];
            worst_of(&crot[ph], rot_between(cb, pcb), t, 0, 0);
            for (int j = 0; j < 3; ++j) {
                const float s0 = sqrtf(pcb[j] * pcb[j] + pcb[4 + j] * pcb[4 + j] + pcb[8 + j] * pcb[8 + j]);
                const float s1 = sqrtf(cb[j] * cb[j] + cb[4 + j] * cb[4 + j] + cb[8 + j] * cb[8 + j]);
                worst_of(&cscl[ph], fabsf(s1 - s0), t, 0, j);
            }
            bone_point(cb, 0.0f, 5.4f, 0.0f, a);
            bone_point(pcb, 0.0f, 5.4f, 0.0f, b);
            worst_of(&cmov[ph], dist3(a, b), t, 0, 0);
        }
        prev = pose;
        memcpy(proot, cur_root, sizeof proot);
        memcpy(phip, hp, sizeof phip);
        have = 1;
        if (chute) { memcpy(pcb, cb, sizeof pcb); have_c = 1; }

        /* hands against the lines in the neutral hang */
        if (chute && as.ch_t > 2.5f && as.ch > 0.999f && as.calm > 0.99f && fabsf(as.sf) < 0.02f && fabsf(as.ss) < 0.02f && fabsf(cur.yaw_rate) < 0.1f) {
            for (int q = 0; q < 2; ++q) {
                float h[3], v[3], best = 9.0f;
                bone_point(bones + (q ? ACT_FARM_R : ACT_FARM_L) * 12, q ? 0.225f : -0.225f, 0.88f, 0.0f, h);
                for (uint32_t i = 0; i < s_cnv; ++i) {
                    const uint8_t *e = s_cvb + i * MAP_VERTEX_STRIDE;
                    if ((int16_t)le_rd16(e + 6) != 1) continue;
                    bone_point(cb + 12, (float)(int16_t)le_rd16(e) / ACTORS_MESH_UNITS, (float)(int16_t)le_rd16(e + 2) / ACTORS_MESH_UNITS,
                               (float)(int16_t)le_rd16(e + 4) / ACTORS_MESH_UNITS, v);
                    const float dd = dist3(h, v);
                    if (dd < best) best = dd;
                }
                hang_sum[q] += best;
                if (best > hang_max[q]) hang_max[q] = best;
                bone_point(cb + 12, q ? 0.22f : -0.22f, ACT_CHUTE_ANCHOR_Y + 0.32f, 0.06f, v);   /* the brake toggle */
                tog_sum[q] += dist3(h, v);
                /* the hand in the body's own rest frame: comparable with the mesh numbers in tools/baker/actors.c */
                const float *R = cur_root;
                const float g[3] = { h[0] - R[3] / ACTORS_MESH_UNITS, h[1] - R[7] / ACTORS_MESH_UNITS, h[2] - R[11] / ACTORS_MESH_UNITS };
                for (int k = 0; k < 3; ++k) hand_sum[q][k] += R[k] * g[0] + R[4 + k] * g[1] + R[8 + k] * g[2];
            }
            ++nhang;
        }
        if (ground) {                                      /* soles against the ground after touchdown */
            for (uint32_t i = 0; i < s_nv; ++i) {
                const uint8_t *e = s_vb + i * MAP_VERTEX_STRIDE;
                const int part = (int16_t)le_rd16(e + 6);
                if (pose.hidden & (1u << part)) continue;
                float v[3];
                bone_point(bones + part * 12, (float)(int16_t)le_rd16(e) / ACTORS_MESH_UNITS, (float)(int16_t)le_rd16(e + 2) / ACTORS_MESH_UNITS,
                           (float)(int16_t)le_rd16(e + 4) / ACTORS_MESH_UNITS, v);
                if (v[1] + p.y - gy < low) { low = v[1] + p.y - gy; low_t = land_t; }
            }
        }

        const float info[DROP_INFO] = { t, p.y - gy, as.body_yaw, yaw, cur.fwd, cur.side, as.ff, as.ch, as.tilt, as.bank, as.sw, as.open,
                                        as.calm, (float)(ground ? 2 : (d.chute ? 1 : 0)), d.open, p.vy, land_t, as.sf, as.ss, as.turn,
                                        as.ff_t, as.ch_t, as.air, as.land, as.speed, pose.root_y, cur.yaw_rate, pitch, d.vh, d.vs };
        memcpy(rec, info, sizeof info);
        memcpy(rec + DROP_INFO, pose.rot, ACT_PART_COUNT * 3 * sizeof(float));
        memcpy(rec + DROP_INFO + ACT_PART_COUNT * 3, bones, ACT_PART_COUNT * 12 * sizeof(float));
        memcpy(rec + DROP_INFO + ACT_PART_COUNT * 15, cb, 24 * sizeof(float));
        fwrite(rec, sizeof(float), DROP_REC, f);
        ++nfr;
        if (s_verbose)
            printf("%6.2f h %6.1f ff %.2f ch %.2f tilt %6.1f bank %6.1f sw %6.1f open %.2f calm %.2f stick %+.2f %+.2f yaw %.0f/%.0f\n", t, p.y - gy,
                   as.ff, as.ch, as.tilt, as.bank, as.sw, as.open, as.calm, cur.fwd, cur.side, as.body_yaw, yaw);
        if (ground && land_t >= DROP_AFTER_S) break;
    }
    hd[2] = nfr;
    fseek(f, 0, SEEK_SET);
    fwrite(hd, 4, 12, f);
    fclose(f);

    static const char *k_ph[DS_COUNT] = { "freefall", "opening", "canopy", "ground" }, *k_ax[3] = { "yaw", "pitch", "roll" };
    printf("drop from %.0f m: %u frames (%.2f s), chute at %.2f s (%.1f m), touchdown at %.2f s -> %s\n", height, nfr, (float)nfr * sdt, t_open, last_ff_h,
           t_land, out);
    printf("distance over the ground: %.0f m in freefall + %.0f m under the canopy\n", went_open, went - went_open);
    printf("largest change in one 1/57.42 s step:\n");
    for (int h = 0; h < DS_COUNT; ++h) {
        if (jw[h].v <= 0.0f && root[h].v <= 0.0f) continue;
        printf("  %-8s joint angle %5.1f deg (%s %s, t %.2f) | joint rotation %5.1f deg (%s, t %.2f) | root %5.2f deg (t %.2f), hips %.3f m (t %.2f)", k_ph[h],
               jw[h].v, k_part[jw[h].part], k_ax[jw[h].axis], jw[h].t, rw[h].v, k_part[rw[h].part], rw[h].t, root[h].v, root[h].t, hip[h].v, hip[h].t);
        if (h == DS_OPENING || h == DS_CHUTE)
            printf(" | canopy %5.2f deg (t %.2f), scale %.3f (%c, t %.2f), centre %.3f m (t %.2f)", crot[h].v, crot[h].t, cscl[h].v, "xyz"[cscl[h].axis],
                   cscl[h].t, cmov[h].v, cmov[h].t);
        printf("\n");
    }
    if (nhang) {
        const float n = (float)nhang;
        printf("neutral hang (%d frames): hand L / R to the nearest riser or lower-line vertex %.3f / %.3f m (worst %.3f / %.3f), to the toggle %.3f / %.3f m\n",
               nhang, hang_sum[0] / n, hang_sum[1] / n, hang_max[0], hang_max[1], tog_sum[0] / n, tog_sum[1] / n);
        printf("  hands in the harness frame: L %+.3f %.3f %+.3f  R %+.3f %.3f %+.3f  (toggles: x +-0.22, y %.2f, z +0.06; forward = -z)\n", hand_sum[0][0] / n,
               hand_sum[0][1] / n, hand_sum[0][2] / n, hand_sum[1][0] / n, hand_sum[1][1] / n, hand_sum[1][2] / n, ACT_CHUTE_ANCHOR_Y + 0.32f);
    } else {
        printf("neutral hang: none in this script (needs 2.5 s under the canopy, then the stick at rest above %.0f m)\n", CHUTE_CALM_M);
    }
    if (t_land >= 0.0f) {
        if (have_c) {
            float a[3], b[3];
            const float c0[3] = { 0.0f, 5.4f, 0.0f }, c1[3] = { 0.0f, ACT_CHUTE_ANCHOR_Y, 0.0f };
            bone_point(pcb, c0[0], c0[1], c0[2], a);
            bone_point(pcb + 12, c1[0], c1[1], c1[2], b);
            printf("last canopy frame against the identity (where the collapse starts): canopy %.2f deg, %.3f m; risers %.2f deg, %.3f m\n",
                   rot_between(pcb, k_ident), dist3(a, c0), rot_between(pcb + 12, k_ident), dist3(b, c1));
        }
        printf("lowest body vertex after touchdown %+.3f m from the ground (%.2f s after)\n", low, low_t);
    }
    return 0;
}

/* ---- running with a scripted stick on level ground, camera yaw 0 ----
 * SCRIPT = SECS:DEG:STICK,... (DEG = travel direction relative to the camera: 0 forward, + right, 180 back).
 * The player is put back on one spot after every step (the velocity stays), so any length works.
 * Same file layout as run_drop (drawn by tools/vault_test/run_strip.py); state is always 2 = ground,
 * land_t 99 (landed long ago). Fields with another meaning here: fwd / side = the stick, ff_t [20] = gait phase,
 * ch_t [21] = crouch weight, cam_pitch = -5, vh / vs = real speed forward / right (m/s),
 * [30] = scripted travel direction (deg, + = right), [31] = AnimState.leg_yaw. */
#define RUN_X         815.0f                               /* the Quarry pit floor: level */
#define RUN_Z         575.0f
#define RUN_SEGS      64
#define RUN_TURN_S    0.6f                                 /* this long after a segment starts counts as the change */
#define RUN_SOLE_M    0.02f                                /* a sole this close to the ground is standing on it */
#define RUN_SMP       8192

typedef struct RunSeg { float secs, deg, stick; } RunSeg;
typedef struct RunSmp { float phase, v[6]; } RunSmp;       /* gait travelled; speed, leg yaw, pelvis, chest, head, waist */
typedef struct RunSlide { double sum, along; int n; float worst, worst_t; } RunSlide;

static int run_script(const char *s, RunSeg *seg)
{
    int n = 0;
    while (*s) {
        int used = 0;
        if (n >= RUN_SEGS || sscanf(s, "%f:%f:%f%n", &seg[n].secs, &seg[n].deg, &seg[n].stick, &used) != 3) return -1;
        s += used;
        ++n;
        if (*s == ',') ++s;
        else if (*s) return -1;
    }
    return n;
}

static float wrap_deg(float a)
{
    a = fmodf(a, 360.0f);
    return a > 180.0f ? a - 360.0f : (a < -180.0f ? a + 360.0f : a);
}

/* A part's yaw against the camera: the part yaws down the hierarchy (counter-clockwise), + = right. */
static float part_yaw(const AnimPose *o, const AnimState *as, int part)
{
    float y = as->body_yaw;
    for (int q = part; q < ACT_PART_COUNT; q = s_sk.parent[q]) y -= o->rot[q][0];
    return wrap_deg(y);
}

static void print_worst(const char *what, const DropWorst *a, const DropWorst *b)
{
    static const char *k_ax[3] = { "yaw", "pitch", "roll" };
    printf("  %-26s steady %5.1f deg (%s %s, t %.2f) | within %.1f s of a change %5.1f deg (%s %s, t %.2f)\n", what, a->v, k_part[a->part],
           k_ax[a->axis], a->t, RUN_TURN_S, b->v, k_part[b->part], k_ax[b->axis], b->t);
}

static int run_run(const char *out, const char *script, int armed, int crouch, int aim)
{
    static RunSeg seg[RUN_SEGS];
    static RunSmp smp[RUN_SMP];
    const int nseg = run_script(script, seg);
    if (nseg <= 0) { fprintf(stderr, "bad script: SECS:DEG:STICK, comma separated\n"); return 2; }
    if (!load_actors() || !s_cvb) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    const World *w = &s_world;
    const float sdt = 1.0f / 57.42f;
    FILE *f = fopen(out, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", out); return 1; }
    uint32_t hd[12] = { 0x504F5244u, 1u, 0u, DROP_REC, DROP_INFO, ACT_PART_COUNT, s_nv, s_ni, s_cnv, s_cni, 0u, 0u };   /* "DROP" */
    fwrite(hd, 4, 12, f);
    fwrite(s_vb, MAP_VERTEX_STRIDE, s_nv, f); fwrite(s_ib, 2, s_ni, f);
    fwrite(s_cvb, MAP_VERTEX_STRIDE, s_cnv, f); fwrite(s_cib, 2, s_cni, f);

    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = RUN_X; p.z = p.pz = RUN_Z;
    p.y = p.py = ground_at(w, RUN_X, world_height(w, RUN_X, RUN_Z), RUN_Z); p.on_ground = 1;
    const float y0 = p.y;
    AnimState as;
    anim_init(&as, 0.0f);
    GameInput in;
    memset(&in, 0, sizeof in);
    in.crouch = (uint8_t)crouch;

    static float rec[DROP_REC], bones[ACT_PART_COUNT * 12], pbones[ACT_PART_COUNT * 12];
    AnimPose prev, prev2;
    memset(&prev, 0, sizeof prev); memset(&prev2, 0, sizeof prev2);
    DropWorst jw[2], dd[2], waist = { 0 }, hipw = { 0 };   /* [0] steady, [1] just after a change */
    memset(jw, 0, sizeof jw); memset(dd, 0, sizeof dd);
    float low = 9.0f, low_t = 0.0f, pyaw = 0.0f, t = 0.0f;
    int low_foot = 0, have = 0, blocked = 0, air_all = 0, frames_all = 0;
    uint32_t nfr = 0;

    printf("run %s%s%s, %d segments. Mean over the last whole gait cycles (+- half swing); yaw + = right; slide = the sole's contact point\n",
           armed ? "armed" : "unarmed", crouch ? " crouched" : "", aim ? " aiming" : "", nseg);
    printf("  from t   dir stick | speed | leg_yaw (settled) | pelvis yaw    chest yaw     head yaw     | waist twist | slide L / R m/s (along travel) | feet off\n");
    for (int si = 0; si < nseg; ++si) {
        const int n = (int)(seg[si].secs / sdt + 0.5f);
        const float a = seg[si].deg * 0.017453293f, t0 = t;
        in.move_x = sinf(a) * seg[si].stick;
        in.move_y = -cosf(a) * seg[si].stick;
        RunSlide sl[2];
        memset(sl, 0, sizeof sl);
        int ns = 0, air = 0;
        float gait = 0.0f;
        for (int fr = 0; fr < n; ++fr, t += sdt) {
            const int turn = (float)fr * sdt < RUN_TURN_S;
            player_step(&p, w, &in, sdt, 0.0f);
            blocked += p.blocked;
            AnimInput ain;
            fill_anim_input(&ain, &p, sdt, 0.0f);
            ain.crouch = (uint8_t)crouch;
            ain.aim = (uint8_t)aim;
            const float ph0 = as.phase;
            anim_step(&as, &ain, sdt);
            gait += fabsf(wrap_deg((as.phase - ph0) * 360.0f)) / 360.0f;
            AnimPose pose;
            anim_pose(&as, 0.0f, 0.0f, armed, &pose);
            pose.hidden |= 1u << ACT_HELMET | 1u << ACT_VEST | 1u << ACT_PACK | 1u << ACT_SHADOW;    /* basic clothes */
            anim_bones(&pose, &s_sk, bones);
            const float dx = p.x - p.px, dz = p.z - p.pz;

            /* continuity: change per step, and change of that change (a pop stands out, fast smooth motion does not) */
            for (int q = 0; q < ACT_PART_COUNT && have; ++q) {
                if (pose.hidden & (1u << q)) continue;
                for (int k = 0; k < 3; ++k) {
                    const float d1 = wrap_deg(pose.rot[q][k] - prev.rot[q][k]), d0 = wrap_deg(prev.rot[q][k] - prev2.rot[q][k]);
                    worst_of(&jw[turn], fabsf(d1), t, q, k);
                    if (have > 1) worst_of(&dd[turn], fabsf(d1 - d0), t, q, k);
                }
            }
            const float yp = part_yaw(&pose, &as, ACT_PELVIS), yc = part_yaw(&pose, &as, ACT_CHEST), yh = part_yaw(&pose, &as, ACT_HEAD);
            const float tw = wrap_deg(yc - yp);
            worst_of(&waist, fabsf(tw), t, ACT_CHEST, 0);
            for (int q = 0; q < 2; ++q) worst_of(&hipw, fabsf(pose.rot[q ? ACT_THIGH_R : ACT_THIGH_L][0]), t, q ? ACT_THIGH_R : ACT_THIGH_L, 0);
            if (ns < RUN_SMP) {
                const RunSmp m = { gait, { sqrtf(dx * dx + dz * dz) / sdt, as.leg_yaw, yp, yc, yh, tw } };
                smp[ns++] = m;
            }

            /* soles: the lowest boot vertex of each foot, now and where that same point was a step ago */
            int up = 0;
            for (int q = 0; q < 2; ++q) {
                const int part = q ? ACT_SHIN_R : ACT_SHIN_L;
                float best = 9.0f, b[3] = { 0, 0, 0 }, m[3] = { 0, 0, 0 };
                for (uint32_t i = 0; i < s_nv; ++i) {
                    const uint8_t *e = s_vb + i * MAP_VERTEX_STRIDE;
                    if ((int16_t)le_rd16(e + 6) != part || (int16_t)le_rd16(e + 2) > 4) continue;    /* only the sole ring */
                    const float r[3] = { (float)(int16_t)le_rd16(e) / ACTORS_MESH_UNITS, (float)(int16_t)le_rd16(e + 2) / ACTORS_MESH_UNITS,
                                         (float)(int16_t)le_rd16(e + 4) / ACTORS_MESH_UNITS };
                    float v[3];
                    bone_point(bones + part * 12, r[0], r[1], r[2], v);
                    if (v[1] < best) { best = v[1]; memcpy(b, v, sizeof b); memcpy(m, r, sizeof m); }
                }
                if (best < low) { low = best; low_t = t; low_foot = q; }
                if (best >= RUN_SOLE_M) { ++up; continue; }
                float o[3];
                bone_point(pbones + part * 12, m[0], m[1], m[2], o);
                if (!have || turn || o[1] >= RUN_SOLE_M) continue;
                const float c1 = cosf(as.body_yaw * 0.017453293f), s1 = sinf(as.body_yaw * 0.017453293f);
                const float c0 = cosf(pyaw * 0.017453293f), s0 = sinf(pyaw * 0.017453293f);
                const float vx = (dx + (c1 * b[0] - s1 * b[2]) - (c0 * o[0] - s0 * o[2])) / sdt;
                const float vz = (dz + (s1 * b[0] + c1 * b[2]) - (s0 * o[0] + c0 * o[2])) / sdt;
                const float sp = sqrtf(vx * vx + vz * vz);
                sl[q].sum += sp;
                sl[q].along += vx * sinf(a) - vz * cosf(a);
                ++sl[q].n;
            }
            if (up == 2) { ++air; ++air_all; }
            ++frames_all;

            const float info[DROP_INFO] = { t, 0.0f, as.body_yaw, 0.0f, -in.move_y, in.move_x, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                            0.0f, 2.0f, 0.0f, p.vy, 99.0f, 0.0f, 0.0f, 0.0f,
                                            as.phase, as.crouch, as.air, as.land, as.speed, pose.root_y, 0.0f, -5.0f, -dz / sdt, dx / sdt,
                                            seg[si].deg, as.leg_yaw };
            memset(rec, 0, sizeof rec);                    /* no canopy */
            memcpy(rec, info, sizeof info);
            memcpy(rec + DROP_INFO, pose.rot, ACT_PART_COUNT * 3 * sizeof(float));
            memcpy(rec + DROP_INFO + ACT_PART_COUNT * 3, bones, ACT_PART_COUNT * 12 * sizeof(float));
            fwrite(rec, sizeof(float), DROP_REC, f);
            ++nfr;
            if (s_verbose)
                printf("    %6.2f dir %4.0f leg_yaw %6.1f phase %.3f pelvis %6.1f chest %6.1f head %6.1f thigh %6.1f %6.1f shin %6.1f %6.1f root %+.3f\n", t,
                       seg[si].deg, as.leg_yaw, as.phase, yp, yc, yh, pose.rot[ACT_THIGH_L][1], pose.rot[ACT_THIGH_R][1],
                       pose.rot[ACT_SHIN_L][1], pose.rot[ACT_SHIN_R][1], pose.root_y);
            prev2 = prev; prev = pose;
            memcpy(pbones, bones, sizeof pbones);
            pyaw = as.body_yaw;
            if (have < 2) ++have;
            p.x = RUN_X; p.px = RUN_X - dx;                /* back to the spot, same velocity */
            p.z = RUN_Z; p.pz = RUN_Z - dz;
            p.y = p.py = y0;
        }
        if (!ns) continue;
        /* the last whole gait cycles, at most back to the end of the change */
        const int first = (int)(RUN_TURN_S / sdt) < ns - 1 ? (int)(RUN_TURN_S / sdt) : ns - 1;
        const float cyc = floorf(smp[ns - 1].phase - smp[first].phase);
        int from = first;
        if (cyc >= 1.0f) while (from < ns - 1 && smp[ns - 1].phase - smp[from + 1].phase >= cyc) ++from;
        float mean[6], lo[6], hi[6];
        for (int k = 0; k < 6; ++k) {
            double sum = 0.0;
            lo[k] = 1e9f; hi[k] = -1e9f;
            for (int i = from; i < ns; ++i) {
                const float v = smp[i].v[k];
                sum += v;
                if (v < lo[k]) lo[k] = v;
                if (v > hi[k]) hi[k] = v;
            }
            mean[k] = (float)(sum / (double)(ns - from));
        }
        int set = ns - 1;                                  /* leg_yaw stays within 2 deg of its end value from here */
        while (set > 0 && fabsf(smp[set - 1].v[1] - smp[ns - 1].v[1]) < 2.0f) --set;
        printf("  %6.2f  %4.0f  %.2f | %5.2f | %6.1f  (%.2f s)  | %6.1f +-%4.1f %6.1f +-%4.1f %6.1f +-%4.1f | %5.1f +-%4.1f |", t0, seg[si].deg, seg[si].stick,
               mean[0], smp[ns - 1].v[1], (float)set * sdt, mean[2], 0.5f * (hi[2] - lo[2]), mean[3], 0.5f * (hi[3] - lo[3]), mean[4],
               0.5f * (hi[4] - lo[4]), mean[5], 0.5f * (hi[5] - lo[5]));
        for (int q = 0; q < 2; ++q) {
            if (sl[q].n) printf(" %5.2f (%+5.2f)", sl[q].sum / sl[q].n, sl[q].along / sl[q].n);
            else printf("   -  (  -  )");
        }
        printf(" | %3.0f %%%s\n", 100.0f * (float)air / (float)ns, cyc >= 1.0f ? "" : "  (less than one gait cycle after the change)");
    }
    hd[2] = nfr;
    fseek(f, 0, SEEK_SET);
    fwrite(hd, 4, 12, f);
    fclose(f);

    printf("largest change in one 1/57.42 s step:\n");
    print_worst("joint angle", &jw[0], &jw[1]);
    print_worst("change of that (pops)", &dd[0], &dd[1]);
    printf("largest twist: waist (chest against pelvis) %.1f deg (t %.2f), thigh yaw at the hip %.1f deg (t %.2f)\n", waist.v, waist.t, hipw.v, hipw.t);
    printf("lowest sole vertex %+.3f m (%s foot, t %.2f); both soles over %.0f cm in %.0f %% of the frames\n", low, low_foot ? "right" : "left", low_t,
           RUN_SOLE_M * 100.0f, 100.0f * (float)air_all / (float)(frames_all ? frames_all : 1));
    if (blocked) printf("WARNING: %d steps blocked by the map\n", blocked);
    printf("%u frames (%.2f s) -> %s\n", nfr, (float)nfr * sdt, out);
    return 0;
}

static int run_pose(const char *out, int armed)
{
    const World *w = &s_world;
    if (!load_actors()) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    /* the first ground-floor window of a cottage or family house, vaulted from outside */
    int pane = -1;
    for (uint32_t i = 0; i < w->ncolliders && pane < 0; ++i) {
        const Collider *c = &w->colliders[i];
        if (c->type != MAP_COLL_BOX || c->flags != MAP_COLL_CAMERA || c->owner >= (uint16_t)w->nhouses) continue;
        const MapHouse *h = &w->houses[c->owner];
        if ((h->type == 0 || h->type == 1) && c->y0 - h->y < 2.0f) pane = (int)i;
    }
    if (pane < 0) return 1;
    const Collider *c = &w->colliders[pane];
    const MapHouse *h = &w->houses[c->owner];
    const int thin_x = (c->x1 - c->x0) < (c->z1 - c->z0);
    const float cx = (c->x0 + c->x1) * 0.5f, cz = (c->z0 + c->z1) * 0.5f;
    const float half_t = (thin_x ? c->x1 - c->x0 : c->z1 - c->z0) * 0.5f, width = thin_x ? c->z1 - c->z0 : c->x1 - c->x0;
    float nx = thin_x ? 1.0f : 0.0f, nz = thin_x ? 0.0f : 1.0f;      /* towards the outside */
    if ((h->x - cx) * nx + (h->z - cz) * nz > 0.0f) { nx = -nx; nz = -nz; }
    const float yaw = atan2f(-nx, nz) / 0.017453293f;
    Player p;
    memset(&p, 0, sizeof p);
    p.x = cx + nx * 1.5f; p.z = cz + nz * 1.5f;
    p.y = ground_at(w, p.x, c->y0 - 0.3f, p.z);
    p.on_ground = 1;
    AnimState as;
    anim_init(&as, yaw);
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    const float sdt = 1.0f / 60.0f;
    static Frame fr[400];
    int nf = 0, start = -1, end = -1;
    for (int f = 0; f < 400; ++f) {
        if (f == 60) { in.move_y = 0.0f; in.jump_pressed = 1; }
        player_step(&p, w, &in, sdt, yaw);
        in.jump_pressed = 0;
        AnimInput ain;
        fill_anim_input(&ain, &p, sdt, yaw);
        anim_step(&as, &ain, sdt);
        fr[nf].p = p; fr[nf].s = as; ++nf;
        if (p.vaulting && start < 0) start = f;
        if (start >= 0 && end < 0 && !p.vaulting && p.on_ground) end = f;
        if (end >= 0 && f > end + 20) break;
    }
    if (start < 0) { fprintf(stderr, "pane %d: no vault\n", pane); return 1; }
    if (end < 0) end = nf - 1;
    const int NFR = 14, iw = PW * NFR;
    const float sill = c->y0, top = c->y1, gy = fr[start > 0 ? start - 1 : 0].p.y;
    static uint8_t img[PW * 16 * PH * 3];
    static float zb[PW * 16 * PH];
    memset(img, 255, sizeof img);
    printf("pane %d (%s) sill %.2f m above the feet, opening %.2f m, wall %.2f m; vault frames %d..%d (%.2f s to standing)\n",
           pane, k_type[h->type], sill - gy, top - sill, half_t * 2.0f, start, end, (float)(end - start + 1) * sdt);
    float worst = 0.0f, worst_gun = 0.0f;
    for (int k = 0; k < NFR; ++k) {
        const int f = start - 4 + (int)((float)(end + 6 - start) * (float)k / (float)(NFR - 1) + 0.5f);
        const Frame *F = &fr[f < 0 ? 0 : (f >= nf ? nf - 1 : f)];
        AnimPose pose;
        anim_pose(&F->s, 0.0f, ground_at(w, F->p.x, F->p.y, F->p.z) - F->p.y, armed, &pose);
        static float bones[ACT_PART_COUNT * 12];
        anim_bones(&pose, &s_sk, bones);
        if (F->p.vaulting) {
            float hd[2];
            player_vault_hand(&F->p, hd);
            printf("  hand target fwd %+.2f up %+.2f (sill-relative along %+.2f)  vw %.2f vu %.2f\n", hd[0], hd[1],
                   ((F->p.x - cx) * -nx + (F->p.z - cz) * -nz) + hd[0], F->s.vw, F->s.vu);
        }
        const float hp = (F->p.x - cx) * -nx + (F->p.z - cz) * -nz;      /* along the vault, from the pane centre */
        const float lp = (F->p.x - cx) * nz - (F->p.z - cz) * nx;
        const float by = (F->s.body_yaw - yaw) * 0.017453293f, cb = cosf(by), sb = sinf(by);
        const int ox = k * PW;
        for (int i = 0; i < PW * PH; ++i) zb[(i / PW) * iw + ox + i % PW] = -1e9f;
        /* wall section through the window: below the sill and above the lintel; ground line */
        for (int y = 0; y < PH; ++y)
            for (int x = 0; x < PW; ++x) {
                const float hx = (float)(x - PW / 2) / PS, wy = gy - 0.3f + (float)y / PS;
                if (fabsf(hx) <= half_t && (wy < sill || wy > top)) put_px(img, iw, ox + x, y, 150, 150, 160);
                else if (fabsf(hx) <= half_t) put_px(img, iw, ox + x, y, 225, 225, 235);   /* the opening */
                if (fabsf(wy - gy) < 0.006f) put_px(img, iw, ox + x, y, 90, 140, 80);
            }
        float pen = 0.0f, pen_gun = 0.0f;
        int pen_part = -1;
        for (uint32_t t = 0; t + 2 < s_ni; t += 3) {
            float sx[3], sy[3], sd[3], col[3] = { 0, 0, 0 }, wpos[3][3];
            int part = 0;
            for (int v = 0; v < 3; ++v) {
                const uint8_t *e = s_vb + le_rd16(s_ib + (t + v) * 2u) * MAP_VERTEX_STRIDE;
                const float m[3] = { (float)(int16_t)le_rd16(e), (float)(int16_t)le_rd16(e + 2), (float)(int16_t)le_rd16(e + 4) };
                part = (int16_t)le_rd16(e + 6);
                const float *B = bones + part * 12;
                float q[3];
                for (int r = 0; r < 3; ++r) q[r] = (B[r * 4] * m[0] + B[r * 4 + 1] * m[1] + B[r * 4 + 2] * m[2] + B[r * 4 + 3]) / ACTORS_MESH_UNITS;
                if (B[0] == 0.0f && B[5] == 0.0f && B[10] == 0.0f) { part = -1; break; }   /* hidden part */
                /* model: forward -z, right +x; body turned by `by` from the vault direction */
                const float fwd = -q[2] * cb - q[0] * sb, lat = q[0] * cb - q[2] * sb;
                wpos[v][0] = hp + fwd; wpos[v][1] = F->p.y + q[1]; wpos[v][2] = lp + lat;
                sx[v] = (float)ox + (float)(PW / 2) + wpos[v][0] * PS;
                sy[v] = (wpos[v][1] - (gy - 0.3f)) * PS;
                sd[v] = -wpos[v][2];
                col[0] += e[8] / 3.0f; col[1] += e[9] / 3.0f; col[2] += e[10] / 3.0f;
                /* inside the wall around the window? */
                const float a = fabsf(wpos[v][0]);
                if (a < half_t) {
                    float dpt = half_t - a;
                    const float yy = wpos[v][1], ll = fabsf(wpos[v][2]);
                    float d2 = yy < sill ? sill - yy : (yy > top ? yy - top : (ll > width * 0.5f ? ll - width * 0.5f : 0.0f));
                    if (d2 < dpt) dpt = d2;
                    if (part == ACT_RIFLE) { if (dpt > pen_gun) pen_gun = dpt; }
                    else if (dpt > pen) { pen = dpt; pen_part = part; }
                }
            }
            if (part < 0) continue;
            /* flat shade by the facing of the triangle towards the viewer (+lat side) */
            const float ux = wpos[1][0] - wpos[0][0], uy = wpos[1][1] - wpos[0][1], uz = wpos[1][2] - wpos[0][2];
            const float vx = wpos[2][0] - wpos[0][0], vy = wpos[2][1] - wpos[0][1], vz = wpos[2][2] - wpos[0][2];
            const float n0 = uy * vz - uz * vy, n1 = uz * vx - ux * vz, n2 = ux * vy - uy * vx;
            const float nl = sqrtf(n0 * n0 + n1 * n1 + n2 * n2) + 1e-9f;
            const float shade = 0.55f + 0.45f * fabsf(n2 / nl);
            int x0 = (int)floorf(fminf(sx[0], fminf(sx[1], sx[2]))), x1 = (int)ceilf(fmaxf(sx[0], fmaxf(sx[1], sx[2])));
            int y0 = (int)floorf(fminf(sy[0], fminf(sy[1], sy[2]))), y1 = (int)ceilf(fmaxf(sy[0], fmaxf(sy[1], sy[2])));
            if (x0 < ox) x0 = ox;
            if (x1 > ox + PW - 1) x1 = ox + PW - 1;
            if (y0 < 0) y0 = 0;
            if (y1 > PH - 1) y1 = PH - 1;
            const float den = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
            if (fabsf(den) < 1e-9f) continue;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = (float)x + 0.5f, py = (float)y + 0.5f;
                    const float b1 = ((px - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (py - sy[0])) / den;
                    const float b2 = ((sx[1] - sx[0]) * (py - sy[0]) - (px - sx[0]) * (sy[1] - sy[0])) / den;
                    if (b1 < 0.0f || b2 < 0.0f || b1 + b2 > 1.0f) continue;
                    const float d = sd[0] + (sd[1] - sd[0]) * b1 + (sd[2] - sd[0]) * b2;
                    float *z = &zb[y * iw + x];
                    if (d < *z) continue;
                    *z = d;
                    put_px(img, iw, x, y, (uint8_t)(col[0] * shade), (uint8_t)(col[1] * shade), (uint8_t)(col[2] * shade));
                }
        }
        /* the wall outline drawn over the soldier: what pokes through shows */
        for (int y = 0; y < PH; ++y) {
            const float wy = gy - 0.3f + (float)y / PS;
            if (wy < sill || wy > top) {
                put_px(img, iw, ox + PW / 2 - (int)(half_t * PS), y, 200, 30, 30);
                put_px(img, iw, ox + PW / 2 + (int)(half_t * PS), y, 200, 30, 30);
            }
        }
        for (int y = 0; y < PH; y += 2) put_px(img, iw, ox + PW - 1, y, 0, 0, 0);
        printf("frame %d: t %+.2f s  feet %.2f above the sill  along %+.2f m  body into the wall %.2f m (part %d), gun %.2f m\n", k,
               (float)(f - start) * sdt, F->p.y - sill, hp, pen, pen_part, pen_gun);
        {   /* key points (along, height above the sill): head top, hands, feet */
            static const float pts[6][4] = { { 0, 1.78f, 0, ACT_HEAD }, { -0.225f, 0.88f, 0, ACT_FARM_L },
                                             { 0.225f, 0.88f, 0, ACT_FARM_R }, { -0.1f, 0.05f, 0, ACT_SHIN_L },
                                             { 0.1f, 0.05f, 0, ACT_SHIN_R }, { -0.19f, 1.44f, 0, ACT_UARM_L } };
            static const char *nm[6] = { "head", "handL", "handR", "footL", "footR", "shoulderL" };
            printf("        ");
            for (int q = 0; q < 6; ++q) {
                const float *B = bones + (int)pts[q][3] * 12;
                float m[3] = { pts[q][0] * ACTORS_MESH_UNITS, pts[q][1] * ACTORS_MESH_UNITS, 0.0f }, v3[3];
                for (int r = 0; r < 3; ++r) v3[r] = (B[r * 4] * m[0] + B[r * 4 + 1] * m[1] + B[r * 4 + 2] * m[2] + B[r * 4 + 3]) / ACTORS_MESH_UNITS;
                printf("%s %+.2f/%+.2f  ", nm[q], hp - v3[2], F->p.y + v3[1] - sill);
            }
            printf("\n");
        }
        if (pen > worst) worst = pen;
        if (pen_gun > worst_gun) worst_gun = pen_gun;
    }
    printf("worst: body %.2f m into the wall, gun %.2f m\n", worst, worst_gun);
    FILE *fo = fopen(out, "wb");
    if (!fo) return 1;
    uint8_t hd[54];
    memset(hd, 0, sizeof hd);
    const uint32_t row = (uint32_t)iw * 3u, size = 54u + row * PH;
    hd[0] = 'B'; hd[1] = 'M';
    le_wr32(hd + 2, size); le_wr32(hd + 10, 54); le_wr32(hd + 14, 40); le_wr32(hd + 18, (uint32_t)iw);
    le_wr32(hd + 22, PH); hd[26] = 1; hd[28] = 24; le_wr32(hd + 34, row * PH);
    fwrite(hd, 1, 54, fo);
    fwrite(img, 1, row * PH, fo);
    fclose(fo);
    printf("wrote %s (%d x %d)\n", out, iw, PH);
    return 0;
}

/* walk X Z YAW SECONDS: walk forward from the ground at (X, Z), printing the state
 * and, when blocked, the MOVE colliders in reach (bridge / stair debugging). */
static int run_walk(const World *w, float x, float z, float yaw, float secs)
{
    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = x; p.z = p.pz = z; p.y = p.py = world_height(w, x, z); p.on_ground = 1;
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    const int frames = (int)(secs * 60.0f);
    for (int f = 0; f < frames; ++f) {
        player_step(&p, w, &in, 1.0f / 60.0f, yaw);
        if (f % 15 == 0 || p.blocked)
            printf("t %5.2f pos %7.2f %6.2f %7.2f ground %d blk %d terrain %.2f floor %.2f\n", f / 60.0f, p.x, p.y, p.z,
                   p.on_ground, p.blocked, world_height(w, p.x, p.z), collide_floor_top(w, p.x, p.z, p.y + COLL_STEP_M));
        if (p.blocked) {
            for (int i = 0; i < w->ncolliders; ++i) {
                const Collider *c = &w->colliders[i];
                if (!(c->flags & MAP_COLL_MOVE)) continue;
                if (p.x + 0.6f < c->x0 || p.x - 0.6f > c->x1 || p.z + 0.6f < c->z0 || p.z - 0.6f > c->z1) continue;
                if (c->y1 < p.y - 0.5f || c->y0 > p.y + 2.0f) continue;
                printf("   coll %d type %d flags %d x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n", i, c->type, c->flags, c->x0, c->x1, c->y0, c->y1, c->z0, c->z1);
            }
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: vault_test <assets dir> [sweep|selftest|pose out.bmp] [-v]\n"); return 2; }
    snprintf(s_dir, sizeof s_dir, "%s", argv[1]);
    const char *mode = argc > 2 ? argv[2] : "sweep";
    if (getenv("VT_CAM")) s_cam_pane = atoi(getenv("VT_CAM"));
    for (int i = 2; i < argc; ++i) if (!strcmp(argv[i], "-v")) s_verbose = 1;
    if (!strcmp(mode, "selftest")) {
        const int f = player_selftest();
        printf("SELFTEST %s (%d failures)\n", f ? "FAIL" : "PASS", f);
        return f ? 1 : 0;
    }
    if (!world_load(&s_world, (AAssetManager *)s_dir, "map.bin")) {
        fprintf(stderr, "map load failed: %s\n", s_world.info.error);
        return 1;
    }
    world_geometry_release(&s_world);
    game_reset(&s_game);
    s_world.coll_off = s_game.coll_off;
    s_world.door_angle = s_game.door_angle;
    if (getenv("VT_OPEN_DOORS")) {                        /* walk tests: every door swung open */
        for (int i = 0; i < s_world.ndoors; ++i) s_game.door_open[i] = 1;
        for (int k = 0; k < 120; ++k) doors_step(&s_game, &s_world, 1.0f / 60.0f);
    }
    if (!strcmp(mode, "pose")) return run_pose(argc > 3 ? argv[3] : "vault_pose.bmp", 1);
    if (!strcmp(mode, "strafe") && argc > 4) return run_strafe(argv[3], (float)atof(argv[4]));   /* strafe OUT DEG: posed mesh frames */
    if (!strcmp(mode, "jump") && argc > 6) return run_jump(argv[3], (float)atof(argv[4]), atoi(argv[5]), atoi(argv[6]));   /* jump OUT STICK ARMED WARM */
    if (!strcmp(mode, "drop")) {                          /* drop OUT.bin HEIGHT SCRIPT [AUTOOPEN]: the descent, see run_drop */
        if (argc < 6) { fprintf(stderr, "usage: drop OUT.bin HEIGHT SCRIPT [AUTOOPEN_M] [-v]\n"); return 2; }
        return run_drop(argv[3], (float)atof(argv[4]), argv[5], argc > 6 && argv[6][0] != '-' ? (float)atof(argv[6]) : CHUTE_AUTO_OPEN_M);
    }
    if (!strcmp(mode, "run")) {                           /* run OUT.bin SCRIPT [ARMED] [CROUCH] [AIM]: see run_run */
        if (argc < 5) { fprintf(stderr, "usage: run OUT.bin SECS:DEG:STICK,... [ARMED] [CROUCH] [AIM] [-v]\n"); return 2; }
        int o[3] = { 0, 0, 0 };
        for (int i = 0; i < 3 && 5 + i < argc && argv[5 + i][0] != '-'; ++i) o[i] = atoi(argv[5 + i]) != 0;
        return run_run(argv[3], argv[4], o[0], o[1], o[2]);
    }
    if (!strcmp(mode, "walk") && argc > 6) return run_walk(&s_world, (float)atof(argv[3]), (float)atof(argv[4]), (float)atof(argv[5]), (float)atof(argv[6]));
    if (!strcmp(mode, "path") && argc > 6) {             /* path X Z  YAW SECS  YAW SECS ...: chained walk, end state per leg (SECS < 0: jump first) */
        Player p;
        memset(&p, 0, sizeof p);
        p.x = p.px = (float)atof(argv[3]); p.z = p.pz = (float)atof(argv[4]);
        p.y = p.py = world_height(&s_world, p.x, p.z); p.on_ground = 1;
        for (int a = 5; a + 1 < argc; a += 2) {
            const float yaw = (float)atof(argv[a]), arg = (float)atof(argv[a + 1]);
            const int jump = arg < 0.0f;                    /* negative time: jump at the start of the leg */
            const float secs = jump ? -arg : arg;
            GameInput in;
            memset(&in, 0, sizeof in);
            in.move_y = -1.0f;
            int blk = 0;
            for (int f = 0; f < (int)(secs * 60.0f); ++f) {
                in.jump_pressed = jump && f == 0;
                player_step(&p, &s_world, &in, 1.0f / 60.0f, yaw);
                blk += p.blocked;
            }
            for (int f = 0; f < 30; ++f) { memset(&in, 0, sizeof in); player_step(&p, &s_world, &in, 1.0f / 60.0f, yaw); }
            printf("leg yaw %4.0f %4.1f s -> pos %7.2f %6.2f %7.2f ground %d blocked frames %d\n", yaw, secs, p.x, p.y, p.z, p.on_ground, blk);
        }
        return 0;
    }
    if (!load_actors()) { fprintf(stderr, "actors.bin missing or bad\n"); return 1; }
    run_sweep(s_verbose);
    return 0;
}
