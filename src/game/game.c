/* Survive Royale - game state (see game.h). */
#include "game/game.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "world/collide.h"

void game_reset(GameState *g)
{
    memset(g, 0, sizeof *g);
    g->bar_dir = 1.0f;
    g->px = g->px_prev = DISPLAY_REF_W * 0.5f;
    g->py = g->py_prev = DISPLAY_REF_H * 0.75f;
}

void game_step(GameState *g, float dt_s, const GameInput *in)
{
    const float max_x = 1.0f - M1_BAR_WIDTH_FRAC;
    g->bar_x_prev = g->bar_x;
    g->bar_x += g->bar_dir * M1_BAR_SPEED * dt_s;
    if (g->bar_x > max_x) { g->bar_x = 2.0f * max_x - g->bar_x; g->bar_dir = -1.0f; }
    if (g->bar_x < 0.0f)  { g->bar_x = -g->bar_x;              g->bar_dir = 1.0f; }

    g->px_prev = g->px;
    g->py_prev = g->py;
    g->px += in->move_x * M3_PLAYER_SPEED * dt_s;
    g->py += in->move_y * M3_PLAYER_SPEED * dt_s;
    if (g->px < 12.0f) g->px = 12.0f;
    if (g->px > DISPLAY_REF_W - 12.0f) g->px = DISPLAY_REF_W - 12.0f;
    if (g->py < 12.0f) g->py = 12.0f;
    if (g->py > DISPLAY_REF_H - 12.0f) g->py = DISPLAY_REF_H - 12.0f;

    g->firing = in->fire_held;
    if (in->jump_pressed) g->jump_t = 0.3f;
    if (g->jump_t > 0.0f) g->jump_t -= dt_s;
    g->ticks++;
}

/* ---- Player (M9) ----------------------------------------------------------- */

static int on_map(float x, float z) { return x >= 1.0f && z >= 1.0f && x <= 999.0f && z <= 999.0f; }

void player_spawn(Player *p, const World *w)
{
    memset(p, 0, sizeof *p);
    float x = PLAYER_SPAWN_X, z = PLAYER_SPAWN_Z;
    /* Walk outward in rings until the ground is dry. */
    for (float r = 0.0f; r < 500.0f; r += 8.0f) {
        int found = 0;
        for (int k = 0; k < 16 && !found; ++k) {
            const float a = (float)k * 0.3926991f;
            const float tx = PLAYER_SPAWN_X + cosf(a) * r, tz = PLAYER_SPAWN_Z + sinf(a) * r;
            if (on_map(tx, tz) && world_height(w, tx, tz) > MAP_SEA_LEVEL_M + 0.5f) { x = tx; z = tz; found = 1; }
        }
        if (found) break;
    }
    collide_resolve(w, &x, &z, world_height(w, x, z), PLAYER_HEIGHT_M, PLAYER_RADIUS_M);   /* not inside a trunk */
    p->x = p->px = x;
    p->z = p->pz = z;
    p->y = p->py = world_height(w, x, z);
    p->on_ground = 1;
}

/* May the player step from (x0,z0) to (x1,z1)? Map edge, deep water, steep uphill. */
static int step_ok(const World *w, const Player *p, float x1, float z1)
{
    if (!on_map(x1, z1)) return 0;
    const float h1 = world_height(w, x1, z1);
    if (MAP_SEA_LEVEL_M - h1 > PLAYER_WADE_MAX_M) return 0;
    if (p->on_ground) {
        const float dx = x1 - p->x, dz = z1 - p->z, d = sqrtf(dx * dx + dz * dz);
        const float h0 = world_height(w, p->x, p->z);
        if (d > 1e-5f && (h1 - h0) / d > PLAYER_SLOPE_MAX_TAN) return 0;
    }
    return 1;
}

void player_step(Player *p, const World *w, const GameInput *in, float dt, float yaw_deg)
{
    p->px = p->x; p->py = p->y; p->pz = p->z;
    const float yaw = yaw_deg * 3.14159265f / 180.0f;
    const float f = -in->move_y, s = in->move_x;                  /* stick up = forward */
    const float vx = (sinf(yaw) * f + cosf(yaw) * s) * PLAYER_RUN_SPEED;
    const float vz = (-cosf(yaw) * f + sinf(yaw) * s) * PLAYER_RUN_SPEED;

    /* Horizontal: full step, else slide along one axis, else stop. */
    p->blocked = 0;
    if (vx != 0.0f || vz != 0.0f) {
        const float nx = p->x + vx * dt, nz = p->z + vz * dt;
        if (step_ok(w, p, nx, nz)) { p->x = nx; p->z = nz; }
        else if (step_ok(w, p, nx, p->z)) { p->x = nx; p->blocked = 1; }
        else if (step_ok(w, p, p->x, nz)) { p->z = nz; p->blocked = 1; }
        else p->blocked = 1;
    }

    /* Trees, rocks, walls (M12): push out of MOVE colliders; the push itself
     * must not land on a too-steep or too-deep spot. */
    float cx = p->x, cz = p->z;
    if (collide_resolve(w, &cx, &cz, p->y, PLAYER_HEIGHT_M, PLAYER_RADIUS_M)) {
        p->blocked = 1;
        p->x = p->px; p->z = p->pz;                /* origin for the step check */
        if (step_ok(w, p, cx, cz)) { p->x = cx; p->z = cz; }
    }

    /* Vertical: ground snap, jump, gravity. */
    const float ground = world_height(w, p->x, p->z);
    if (p->on_ground && in->jump_pressed) { p->vy = PLAYER_JUMP_V; p->on_ground = 0; }
    if (p->on_ground) {
        p->y = ground;
    } else {
        p->vy -= GRAVITY * dt;
        p->y += p->vy * dt;
        if (p->y <= ground) { p->y = ground; p->vy = 0.0f; p->on_ground = 1; }
    }
}

void game_apply_look(GameState *g, float dx_ref, float dy_ref)
{
    g->yaw_deg += dx_ref * LOOK_DEG_PER_UNIT;
    while (g->yaw_deg >= 360.0f) g->yaw_deg -= 360.0f;
    while (g->yaw_deg < 0.0f) g->yaw_deg += 360.0f;
    g->pitch_deg -= dy_ref * LOOK_DEG_PER_UNIT;          /* drag up = look up */
    if (g->pitch_deg > LOOK_PITCH_LIMIT) g->pitch_deg = LOOK_PITCH_LIMIT;
    if (g->pitch_deg < -LOOK_PITCH_LIMIT) g->pitch_deg = -LOOK_PITCH_LIMIT;
}

/* ---- Dev self-test (M10): slope and wading limits on synthetic terrain ---------- */
#if SR_DEV_TOOLS
#include "platform/log.h"

static uint16_t s_test_hm[MAP_HM_RES * MAP_HM_RES];   /* 526 KB, dev builds only */

/* Ramp rising towards -Z from z = 600 m: h = base + tan * (600 - z). */
static void test_ramp(float base_m, float tan_a)
{
    const float step = 1000.0f / (float)(MAP_HM_RES - 1);
    for (int zi = 0; zi < (int)MAP_HM_RES; ++zi) {
        const float z = (float)zi * step;
        float h = base_m + (z < 600.0f ? tan_a * (600.0f - z) : 0.0f);
        if (h > 250.0f) h = 250.0f;
        if (h < 0.0f) h = 0.0f;
        for (int xi = 0; xi < (int)MAP_HM_RES; ++xi) s_test_hm[zi * MAP_HM_RES + xi] = (uint16_t)(h * MAP_HEIGHT_UNITS + 0.5f);
    }
}

/* Walks forward (-Z) for 4 s from (x0, 610); returns metres moved towards -Z. */
static float test_walk_x(const World *w, float x0, int *blocked)
{
    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = x0; p.z = p.pz = 610.0f;
    p.y = p.py = world_height(w, p.x, p.z);
    p.on_ground = 1;
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    *blocked = 0;
    for (int i = 0; i < 240; ++i) {
        player_step(&p, w, &in, 1.0f / 60.0f, 0.0f);
        if (p.blocked) *blocked = 1;
    }
    return 610.0f - p.z;
}

static float test_walk(const World *w, int *blocked) { return test_walk_x(w, 500.0f, blocked); }

static int check(int ok, const char *what, float v)
{
    LOGI("player selftest  %-34s %8.2f -> %s", what, v, ok ? "PASS" : "FAIL");
    return !ok;
}

/* Collision + raycasts on flat ground (20 m) with a trunk, a wall and a low rock. */
static int collision_selftest(World *w)
{
    static Collider c[3];
    static uint16_t first[MAP_GRID_COUNT * MAP_GRID_COUNT], count[MAP_GRID_COUNT * MAP_GRID_COUNT], idx[64];
    static uint16_t rfirst[WORLD_RGRID_N * WORLD_RGRID_N], rcount[WORLD_RGRID_N * WORLD_RGRID_N], ridx[64];
    static float block_max[WORLD_BLOCK_N * WORLD_BLOCK_N], block_slope[WORLD_BLOCK_N * WORLD_BLOCK_N];
    memset(c, 0, sizeof c);
    /* trunk r 0.4 at (500, 600) */
    c[0].x0 = 499.6f; c[0].x1 = 500.4f; c[0].z0 = 599.6f; c[0].z1 = 600.4f; c[0].y0 = 19.7f; c[0].y1 = 30.0f;
    c[0].type = MAP_COLL_CYL; c[0].flags = MAP_COLL_MOVE | MAP_COLL_SHOT;
    /* wall x 480..490, z 595..596 */
    c[1].x0 = 480.0f; c[1].x1 = 490.0f; c[1].z0 = 595.0f; c[1].z1 = 596.0f; c[1].y0 = 19.0f; c[1].y1 = 23.0f;
    c[1].type = MAP_COLL_BOX; c[1].flags = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA;
    /* low rock (top 0.3 m above ground) at (470, 600) */
    c[2].x0 = 469.5f; c[2].x1 = 470.5f; c[2].z0 = 599.5f; c[2].z1 = 600.5f; c[2].y0 = 19.8f; c[2].y1 = 20.3f;
    c[2].type = MAP_COLL_CYL; c[2].flags = MAP_COLL_MOVE | MAP_COLL_SHOT;
    for (int i = 0; i < 3; ++i) collider_finish(&c[i]);
    const int n = collide_build_grid(c, 3, first, count, idx, 64);
    collide_block_max(w->heights, block_max, block_slope);
    w->colliders = c; w->ncolliders = 3;
    w->grid_first = first; w->grid_count = count; w->grid_idx = idx; w->grid_nidx = (uint32_t)n;
    collide_build_ray_grid(c, 3, rfirst, rcount, ridx, 64);
    w->rgrid_first = rfirst; w->rgrid_count = rcount; w->rgrid_idx = ridx;
    w->block_max = block_max;
    w->block_slope = block_slope;

    int f = 0, blocked = 0;
    float d = test_walk_x(w, 500.0f, &blocked);          /* head-on into the trunk */
    f += check(blocked && d > 8.9f && d < 9.4f, "trunk head-on: stop distance (m)", d);
    d = test_walk_x(w, 500.5f, &blocked);                /* off-centre: slides past */
    f += check(d > 21.0f, "trunk off-centre: slides past (m)", d);
    d = test_walk_x(w, 485.0f, &blocked);                /* wall: stops at 596 + radius */
    f += check(blocked && fabsf((610.0f - d) - (596.0f + PLAYER_RADIUS_M)) < 0.05f, "wall: stop z (m)", 610.0f - d);
    d = test_walk_x(w, 470.0f, &blocked);                /* low rock: stepped over */
    f += check(d > 21.0f, "low rock: stepped over (m)", d);

    RayHit h;
    const float o1[3] = { 500.0f, 21.0f, 620.0f }, dz[3] = { 0.0f, 0.0f, -1.0f };
    world_raycast(w, o1, dz, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind == RAY_HIT_COLLIDER && fabsf(h.t - 19.6f) < 0.01f, "ray -> trunk at 19.6 m", h.t);
    const float o2[3] = { 485.0f, 21.0f, 620.0f };
    world_raycast(w, o2, dz, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind == RAY_HIT_COLLIDER && fabsf(h.t - 24.0f) < 0.01f && h.normal[2] > 0.99f, "ray -> wall at 24 m", h.t);
    const float o3[3] = { 530.0f, 25.0f, 600.0f }, dn[3] = { 0.0f, -1.0f, 0.0f };
    world_raycast(w, o3, dn, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind == RAY_HIT_TERRAIN && fabsf(h.t - 5.0f) < 0.02f, "ray down -> ground at 5 m", h.t);
    const float o4[3] = { 300.0f, 21.0f, 300.0f };
    const float l = sqrtf(1.0f + 0.01f), dd[3] = { 1.0f / l, -0.1f / l, 0.0f };
    world_raycast(w, o4, dd, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind == RAY_HIT_TERRAIN && fabsf(h.t - 10.05f) < 0.05f, "ray shallow -> ground at 10.05 m", h.t);
    w->colliders = NULL; w->ncolliders = 0;
    w->rgrid_first = w->rgrid_count = w->rgrid_idx = NULL;
    return f;
}

int player_selftest(void)
{
    static World w;
    memset(&w, 0, sizeof w);
    w.heights = s_test_hm;
    int failures = 0, blocked = 0;

    test_ramp(20.0f, 0.5774f);                       /* 30 deg: must climb */
    float d = test_walk(&w, &blocked);
    const int ok30 = d > 9.0f && !blocked;
    LOGI("player selftest  30 deg ramp: moved %.2f m, blocked %d -> %s", d, blocked, ok30 ? "PASS" : "FAIL");
    failures += !ok30;

    test_ramp(20.0f, 1.0f);                          /* 45 deg: must stop at the foot */
    d = test_walk(&w, &blocked);
    const int ok45 = d < 10.5f && d > 9.0f && blocked;   /* walks the 10 m flat, then stops */
    LOGI("player selftest  45 deg ramp: moved %.2f m, blocked %d -> %s", d, blocked, ok45 ? "PASS" : "FAIL");
    failures += !ok45;

    /* Water: flat shore at 10.5 m to z = 600, then the bed drops 0.5 m per metre (wade limit 1.2 m). */
    test_ramp(10.5f, -0.5f);
    d = test_walk(&w, &blocked);
    const float stop_depth = MAP_SEA_LEVEL_M - world_height(&w, 500.0f, 610.0f - d);
    const int okw = blocked && stop_depth <= PLAYER_WADE_MAX_M + 0.05f && stop_depth > PLAYER_WADE_MAX_M - 0.4f;
    LOGI("player selftest  shore:       moved %.2f m, stopped at depth %.2f m, blocked %d -> %s", d, stop_depth,
         blocked, okw ? "PASS" : "FAIL");
    failures += !okw;

    test_ramp(20.0f, 0.0f);                          /* flat ground for the collision cases */
    failures += collision_selftest(&w);
    LOGI("player selftest: %d failure(s)", failures);
    return failures;
}
#else
int player_selftest(void) { return 0; }
#endif
