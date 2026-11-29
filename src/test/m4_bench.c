/* Survive Royale - M4 CPU micro-benchmarks (see m4_bench.h). Dev builds only. */
#include "config.h"

#if SR_DEV_TOOLS

#include "test/m4_bench.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "core/mat4.h"
#include "platform/clock.h"
#include "platform/log.h"

#define MAP_M      1000.0f
#define HM_RES     513
#define HM_STEP    (MAP_M / (HM_RES - 1))
#define GRID_N     32
#define CELL_M     (MAP_M / GRID_N)
#define N_COLL     4000
#define MAX_REFS   12000

/* Planned packed collider: int16 at 1/16 m, type, flags, owner = 16 bytes. */
typedef struct Collider16 { int16_t min[3], max[3]; uint8_t type, flags; uint16_t owner; } Collider16;
enum { COL_BOX = 0, COL_CYL = 1 };
_Static_assert(sizeof(Collider16) == 16, "Collider16 must be 16 bytes");

static uint16_t   s_hm[HM_RES * HM_RES];
static Collider16 s_col[N_COLL];
static uint16_t   s_cell_first[GRID_N * GRID_N], s_cell_count[GRID_N * GRID_N];
static uint16_t   s_refs[MAX_REFS];
static uint32_t   s_stamp[N_COLL], s_ray_id;
static volatile float s_sink;

static uint32_t s_rng = 0x9E3779B9u;
static float frand(void)
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (float)(s_rng >> 8) / 16777216.0f;
}

static float hm_sample(float x, float z)       /* bilinear, metres */
{
    float fx = x / HM_STEP, fz = z / HM_STEP;
    if (fx < 0.0f) fx = 0.0f;
    if (fz < 0.0f) fz = 0.0f;
    if (fx > HM_RES - 1.001f) fx = HM_RES - 1.001f;
    if (fz > HM_RES - 1.001f) fz = HM_RES - 1.001f;
    const int ix = (int)fx, iz = (int)fz;
    const float tx = fx - ix, tz = fz - iz;
    const uint16_t *r0 = &s_hm[iz * HM_RES + ix], *r1 = r0 + HM_RES;
    const float a = r0[0] + (r0[1] - r0[0]) * tx;
    const float b = r1[0] + (r1[1] - r1[0]) * tx;
    return (a + (b - a) * tz) * (1.0f / 256.0f);
}

static void build_world(void)
{
    for (int z = 0; z < HM_RES; ++z)
        for (int x = 0; x < HM_RES; ++x) {
            const float wx = x * HM_STEP, wz = z * HM_STEP;
            const float h = 20.0f + 12.0f * sinf(wx * 0.011f) * cosf(wz * 0.013f) + 4.0f * sinf((wx + wz) * 0.05f);
            s_hm[z * HM_RES + x] = (uint16_t)(h * 256.0f);
        }
    for (int i = 0; i < N_COLL; ++i) {
        Collider16 *c = &s_col[i];
        const float x = 5.0f + frand() * (MAP_M - 10.0f), z = 5.0f + frand() * (MAP_M - 10.0f);
        const float y = hm_sample(x, z);
        float hw, hd, ht;
        if (i % 4 == 0) { c->type = COL_BOX; hw = 1.0f + frand() * 4.0f; hd = 0.15f + frand() * 2.0f; ht = 3.0f; }
        else            { c->type = COL_CYL; hw = hd = 0.3f + frand() * 0.6f; ht = 8.0f; }
        c->min[0] = (int16_t)((x - hw) * 16.0f); c->max[0] = (int16_t)((x + hw) * 16.0f);
        c->min[2] = (int16_t)((z - hd) * 16.0f); c->max[2] = (int16_t)((z + hd) * 16.0f);
        c->min[1] = (int16_t)((y - 0.5f) * 16.0f); c->max[1] = (int16_t)((y + ht) * 16.0f);
        c->flags = 0;
        c->owner = (uint16_t)i;
    }
    /* Cell lists: each collider in every cell its footprint overlaps (counting pass + fill pass). */
    memset(s_cell_count, 0, sizeof s_cell_count);
    for (int pass = 0; pass < 2; ++pass) {
        uint32_t n = 0;
        if (pass == 1) {
            for (int c = 0; c < GRID_N * GRID_N; ++c) { s_cell_first[c] = (uint16_t)n; n += s_cell_count[c]; s_cell_count[c] = 0; }
        }
        for (int i = 0; i < N_COLL; ++i) {
            const int x0 = (int)(s_col[i].min[0] / 16.0f / CELL_M), x1 = (int)(s_col[i].max[0] / 16.0f / CELL_M);
            const int z0 = (int)(s_col[i].min[2] / 16.0f / CELL_M), z1 = (int)(s_col[i].max[2] / 16.0f / CELL_M);
            for (int cz = z0; cz <= z1; ++cz)
                for (int cx = x0; cx <= x1; ++cx) {
                    if (cx < 0 || cz < 0 || cx >= GRID_N || cz >= GRID_N) continue;
                    const int cell = cz * GRID_N + cx;
                    if (pass == 1 && s_cell_first[cell] + s_cell_count[cell] < MAX_REFS)
                        s_refs[s_cell_first[cell] + s_cell_count[cell]] = (uint16_t)i;
                    s_cell_count[cell]++;
                }
        }
    }
}

/* Segment o + t*d, t in [0, len] vs collider; returns hit t or -1. */
static float ray_collider(const Collider16 *c, const float o[3], const float d[3], float len)
{
    const float mn[3] = { c->min[0] / 16.0f, c->min[1] / 16.0f, c->min[2] / 16.0f };
    const float mx[3] = { c->max[0] / 16.0f, c->max[1] / 16.0f, c->max[2] / 16.0f };
    if (c->type == COL_CYL) {
        const float cx = (mn[0] + mx[0]) * 0.5f, cz = (mn[2] + mx[2]) * 0.5f, r = (mx[0] - mn[0]) * 0.5f;
        const float ox = o[0] - cx, oz = o[2] - cz;
        const float a = d[0] * d[0] + d[2] * d[2], b = ox * d[0] + oz * d[2], cc = ox * ox + oz * oz - r * r;
        const float disc = b * b - a * cc;
        if (a < 1e-9f || disc < 0.0f) return -1.0f;
        const float t = (-b - sqrtf(disc)) / a;
        if (t < 0.0f || t > len) return -1.0f;
        const float y = o[1] + d[1] * t;
        return (y >= mn[1] && y <= mx[1]) ? t : -1.0f;
    }
    float t0 = 0.0f, t1 = len;
    for (int k = 0; k < 3; ++k) {
        if (fabsf(d[k]) < 1e-9f) {
            if (o[k] < mn[k] || o[k] > mx[k]) return -1.0f;
            continue;
        }
        const float inv = 1.0f / d[k];
        float ta = (mn[k] - o[k]) * inv, tb = (mx[k] - o[k]) * inv;
        if (ta > tb) { const float tmp = ta; ta = tb; tb = tmp; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return -1.0f;
    }
    return t0;
}

/* Grid DDA (xz) through the cells the segment crosses, nearest-hit first,
 * plus terrain occlusion every 4 m. Returns 1 if blocked. */
static int raycast(const float o[3], const float target[3], int terrain)
{
    float d[3] = { target[0] - o[0], target[1] - o[1], target[2] - o[2] };
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1e-4f) return 0;
    d[0] /= len; d[1] /= len; d[2] /= len;
    ++s_ray_id;

    int cx = (int)(o[0] / CELL_M), cz = (int)(o[2] / CELL_M);
    const int sx = d[0] > 0.0f ? 1 : -1, sz = d[2] > 0.0f ? 1 : -1;
    const float dtx = fabsf(d[0]) > 1e-9f ? CELL_M / fabsf(d[0]) : 1e30f;
    const float dtz = fabsf(d[2]) > 1e-9f ? CELL_M / fabsf(d[2]) : 1e30f;
    float tmx = fabsf(d[0]) > 1e-9f ? (((sx > 0 ? cx + 1 : cx) * CELL_M) - o[0]) / d[0] : 1e30f;
    float tmz = fabsf(d[2]) > 1e-9f ? (((sz > 0 ? cz + 1 : cz) * CELL_M) - o[2]) / d[2] : 1e30f;
    float t_cell = 0.0f;
    while (t_cell <= len && cx >= 0 && cz >= 0 && cx < GRID_N && cz < GRID_N) {
        const int cell = cz * GRID_N + cx;
        for (uint32_t k = 0; k < s_cell_count[cell]; ++k) {
            const uint16_t ci = s_refs[s_cell_first[cell] + k];
            if (s_stamp[ci] == s_ray_id) continue;
            s_stamp[ci] = s_ray_id;
            if (ray_collider(&s_col[ci], o, d, len) >= 0.0f) return 1;
        }
        if (tmx < tmz) { t_cell = tmx; tmx += dtx; cx += sx; }
        else           { t_cell = tmz; tmz += dtz; cz += sz; }
    }
    if (terrain) {
        for (float t = 4.0f; t < len; t += 4.0f)
            if (o[1] + d[1] * t < hm_sample(o[0] + d[0] * t, o[2] + d[2] * t)) return 1;
    }
    return 0;
}

/* Circle (r) vs colliders in the 3x3 cells around (x,z): push out. */
static void collide(float *x, float *z, float r)
{
    const int cx = (int)(*x / CELL_M), cz = (int)(*z / CELL_M);
    ++s_ray_id;
    for (int gz = cz - 1; gz <= cz + 1; ++gz)
        for (int gx = cx - 1; gx <= cx + 1; ++gx) {
            if (gx < 0 || gz < 0 || gx >= GRID_N || gz >= GRID_N) continue;
            const int cell = gz * GRID_N + gx;
            for (uint32_t k = 0; k < s_cell_count[cell]; ++k) {
                const uint16_t ci = s_refs[s_cell_first[cell] + k];
                if (s_stamp[ci] == s_ray_id) continue;
                s_stamp[ci] = s_ray_id;
                const Collider16 *c = &s_col[ci];
                const float mnx = c->min[0] / 16.0f, mxx = c->max[0] / 16.0f, mnz = c->min[2] / 16.0f, mxz = c->max[2] / 16.0f;
                const float qx = *x < mnx ? mnx : (*x > mxx ? mxx : *x);
                const float qz = *z < mnz ? mnz : (*z > mxz ? mxz : *z);
                const float dx = *x - qx, dz = *z - qz, d2 = dx * dx + dz * dz;
                if (d2 < r * r && d2 > 1e-8f) {
                    const float dd = sqrtf(d2), push = (r - dd) / dd;
                    *x += dx * push;
                    *z += dz * push;
                }
            }
        }
}

typedef struct Agent { float x, z, heading, speed; } Agent;

static void sim_step(Agent *a, int n, float dt)
{
    for (int i = 0; i < n; ++i) {
        Agent *b = &a[i];
        const float y = hm_sample(b->x, b->z) + 1.0f;
        int blocked = 0;
        for (int f = -1; f <= 1; f += 2) {                 /* 2 feelers, 4 m at +-30 deg */
            const float h = b->heading + f * 0.52f;
            const float o[3] = { b->x, y, b->z };
            const float t[3] = { b->x + sinf(h) * 4.0f, y, b->z + cosf(h) * 4.0f };
            if (raycast(o, t, 0)) blocked |= (f < 0 ? 1 : 2);
        }
        if (blocked == 1) b->heading += 1.2f * dt;
        else if (blocked == 2) b->heading -= 1.2f * dt;
        b->x += sinf(b->heading) * b->speed * dt;
        b->z += cosf(b->heading) * b->speed * dt;
        collide(&b->x, &b->z, 0.35f);
        if (b->x < 10.0f || b->x > MAP_M - 10.0f || b->z < 10.0f || b->z > MAP_M - 10.0f) b->heading += 3.14159f;
        s_sink += hm_sample(b->x, b->z);
    }
}

void m4_bench_run(void)
{
    const int64_t t_build = clock_now_ns();
    build_world();
    uint32_t refs = 0, max_cell = 0;
    for (int c = 0; c < GRID_N * GRID_N; ++c) {
        refs += s_cell_count[c];
        if (s_cell_count[c] > max_cell) max_cell = s_cell_count[c];
    }
    LOGP("bench: world built in %.1f ms: %d colliders, %u cell refs (max %u per cell)",
         ns_to_ms(clock_now_ns() - t_build), N_COLL, refs, max_cell);

    /* 1. mat4 multiply */
    Mat4 a = mat4_perspective(60.0f, 1.78f, 0.5f, 250.0f), b = mat4_rotate_y(10.0f);
    int64_t c0 = clock_thread_cpu_ns();
    for (int i = 0; i < 20000; ++i) { a = mat4_mul(&a, &b); a.m[15] = 1.0f; }
    s_sink += a.m[0];
    const float ns_mat = (float)(clock_thread_cpu_ns() - c0) / 20000.0f;

    /* 2. frustum test of 256 chunk AABBs against 6 planes */
    static float boxes[256][6], planes[6][4];
    for (int i = 0; i < 256; ++i)
        for (int k = 0; k < 6; ++k) boxes[i][k] = frand() * 1000.0f;
    for (int p = 0; p < 6; ++p)
        for (int k = 0; k < 4; ++k) planes[p][k] = frand() * 2.0f - 1.0f;
    c0 = clock_thread_cpu_ns();
    int visible = 0;
    for (int it = 0; it < 200; ++it)
        for (int i = 0; i < 256; ++i) {
            int in = 1;
            for (int p = 0; p < 6 && in; ++p) {
                const float *pl = planes[p], *bx = boxes[i];
                const float px = pl[0] > 0.0f ? bx[3] : bx[0], py = pl[1] > 0.0f ? bx[4] : bx[1], pz = pl[2] > 0.0f ? bx[5] : bx[2];
                if (pl[0] * px + pl[1] * py + pl[2] * pz + pl[3] < 0.0f) in = 0;
            }
            visible += in;
        }
    s_sink += (float)visible;
    const float us_frustum = (float)(clock_thread_cpu_ns() - c0) / 200.0f / 1000.0f;

    /* 3. heightmap bilinear samples */
    c0 = clock_thread_cpu_ns();
    float acc = 0.0f;
    for (int i = 0; i < 200000; ++i) acc += hm_sample(frand() * MAP_M, frand() * MAP_M);
    s_sink += acc;
    const float ns_hm = (float)(clock_thread_cpu_ns() - c0) / 200000.0f;

    /* 4. perception rays: 30-150 m, eye to chest, grid DDA + terrain occlusion */
    c0 = clock_thread_cpu_ns();
    int hits = 0;
    const int RAYS = 3000;
    for (int i = 0; i < RAYS; ++i) {
        const float ox = 160.0f + frand() * 680.0f, oz = 160.0f + frand() * 680.0f;
        const float ang = frand() * 6.2831853f, dist = 30.0f + frand() * 120.0f;
        const float tx = ox + sinf(ang) * dist, tz = oz + cosf(ang) * dist;
        const float o[3] = { ox, hm_sample(ox, oz) + 1.6f, oz };
        const float t[3] = { tx, hm_sample(tx, tz) + 1.2f, tz };
        hits += raycast(o, t, 1);
    }
    const float us_ray = (float)(clock_thread_cpu_ns() - c0) / RAYS / 1000.0f;

    /* 5. simulation step proxy: player + 20 bots (feelers, collision, heightmap) */
    static Agent ag[21];
    for (int i = 0; i < 21; ++i) {
        ag[i].x = 100.0f + frand() * 800.0f; ag[i].z = 100.0f + frand() * 800.0f;
        ag[i].heading = frand() * 6.28f; ag[i].speed = 4.5f;
    }
    c0 = clock_thread_cpu_ns();
    const int STEPS = 1200;
    for (int s = 0; s < STEPS; ++s) sim_step(ag, 21, 1.0f / 60.0f);
    const float us_step = (float)(clock_thread_cpu_ns() - c0) / STEPS / 1000.0f;

    LOGP("bench: mat4_mul %.0f ns | frustum 256 AABBs %.1f us | heightmap sample %.0f ns", ns_mat, us_frustum, ns_hm);
    LOGP("bench: perception ray (30-150 m, grid DDA + terrain) %.1f us, %d/%d blocked -> %.0f rays per ms",
         us_ray, hits, RAYS, 1000.0f / us_ray);
    LOGP("bench: sim step (player + 20 bots: 2 feelers, 3x3-cell collision, heightmap) %.1f us = %.3f ms per step, %.1f ms per second at 60 Hz",
         us_step, us_step / 1000.0f, us_step * 60.0f / 1000.0f);
}

#endif /* SR_DEV_TOOLS */
