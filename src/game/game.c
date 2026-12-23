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

/* ---- Doors (M13b) ------------------------------------------------------------ */

static void dir_vec(int code, float *x, float *z)
{
    *x = code == 0 ? 1.0f : (code == 2 ? -1.0f : 0.0f);
    *z = code == 1 ? 1.0f : (code == 3 ? -1.0f : 0.0f);
}

void door_leaf_dir(const MapDoor *d, float angle_deg, float *dx, float *dz)
{
    float cx, cz, ox, oz;
    dir_vec(d->dir_closed, &cx, &cz);
    dir_vec(d->dir_open, &ox, &oz);
    const float a = angle_deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    *dx = cx * c + ox * s;
    *dz = cz * c + oz * s;
}

static void door_centre(const MapDoor *d, float *x, float *z)
{
    float cx, cz;
    dir_vec(d->dir_closed, &cx, &cz);
    *x = d->hx + cx * d->w * 0.5f;
    *z = d->hz + cz * d->w * 0.5f;
}

void doors_step(GameState *g, const World *w, float dt)
{
    for (int i = 0; i < w->ndoors; ++i) {
        const float target = g->door_open[i] ? 90.0f : 0.0f, stepd = DOOR_SPEED_DEG * dt;
        float *a = &g->door_angle[i];
        if (*a < target) { *a += stepd; if (*a > target) *a = target; }
        else if (*a > target) { *a -= stepd; if (*a < target) *a = target; }
        g->coll_off[w->doors[i].coll] = (uint8_t)(*a > 2.0f);
    }
}

int door_nearest(const GameState *g, const World *w, float x, float y, float z)
{
    (void)g;
    int best = -1;
    float bd = DOOR_REACH_M * DOOR_REACH_M;
    for (int i = 0; i < w->ndoors; ++i) {
        const MapDoor *d = &w->doors[i];
        if (y < d->y - 1.0f || y > d->y + 1.5f) continue;
        float cx, cz;
        door_centre(d, &cx, &cz);
        const float dx = cx - x, dz = cz - z, d2 = dx * dx + dz * dz;
        if (d2 < bd) { bd = d2; best = i; }
    }
    return best;
}

int door_toggle(GameState *g, const World *w, int i)
{
    if (i < 0 || i >= w->ndoors) return 0;
    if (g->door_open[i]) {                                /* closing: not onto the player */
        float cx, cz;
        door_centre(&w->doors[i], &cx, &cz);
        const float dx = g->player.x - cx, dz = g->player.z - cz;
        if (dx * dx + dz * dz < 0.85f * 0.85f) return 0;
    }
    g->door_open[i] = (uint8_t)!g->door_open[i];
    return 1;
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
    /* A walkable floor in reach (bridge deck, upper floor) wins over the ground below it. */
    const float ft = collide_floor_top(w, x1, z1, p->y + COLL_STEP_M);
    if (ft > MAP_SEA_LEVEL_M - PLAYER_WADE_MAX_M && ft > p->y - 1.0f) return 1;
    const float h1 = world_height(w, x1, z1);
    if (MAP_SEA_LEVEL_M - h1 > PLAYER_WADE_MAX_M) return 0;
    if (p->on_ground) {
        const float dx = x1 - p->x, dz = z1 - p->z, d = sqrtf(dx * dx + dz * dz);
        const float h0 = world_height(w, p->x, p->z);
        if (p->y > h0 + 0.05f) {                      /* stepping off a floor (deck end): measured from the feet */
            if (h1 - p->y > COLL_STEP_M) return 0;
        } else if (d > 1e-5f && (h1 - h0) / d > PLAYER_SLOPE_MAX_TAN) {
            return 0;
        }
    }
    return 1;
}

int player_can_vault(const Player *p, const World *w, float yaw_deg)
{
    WindowHit wh;
    return p->on_ground && !p->vaulting && collide_find_window(w, p->x, p->y, p->z, yaw_deg, &wh);
}

float player_vault_u(const Player *p)
{
    if (!p->vaulting) return 0.0f;
    const float u = p->vault_t / VAULT_S;
    return u > 1.0f ? 1.0f : u;
}

void player_vault_hand(const Player *p, float out[2])
{
    const float s = (p->x - p->vault_from[0]) * p->vault_nx + (p->z - p->vault_from[2]) * p->vault_nz;
    out[0] = p->vault_key[2] - s;
    out[1] = p->vault_sill + VAULT_HOLD_UP_M - p->y;
}

/* Cubic Hermite between (u0, a) and (u1, b) with slopes ma, mb (per unit u). */
static float hermite(float u, float u0, float a, float ma, float u1, float b, float mb)
{
    const float h = u1 - u0, t = (u - u0) / h, t2 = t * t, t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * a + (t3 - 2.0f * t2 + t) * h * ma + (-2.0f * t3 + 3.0f * t2) * b +
           (t3 - t2) * h * mb;
}

/* Vault (reworked after M31): one scripted move through the opening.
 *   0 .. VAULT_PLANT_U  hands onto the sill (feet still down);
 *   .. VAULT_UP_U       the hop: the feet rise to just above the sill
 *                       while the body closes in on the wall and squares up to the opening;
 *   .. VAULT_DROP_U     over the sill, bent double under the lintel;
 *   .. 1                drop to the floor beyond and land (a deep drop leaves falling).
 * Along the climb direction the body follows a smooth curve through
 * start -> VAULT_NEAR_M before the near face -> VAULT_FAR_M past the far face -> landing. */
static void vault_step(Player *p, float dt)
{
    p->vault_t += dt;
    const float u = player_vault_u(p);
    const float nx = p->vault_nx, nz = p->vault_nz, lx = -nz, lz = nx;   /* across / along the wall */
    const float dx = p->vault_to[0] - p->vault_from[0], dz = p->vault_to[2] - p->vault_from[2];
    const float sl = dx * nx + dz * nz, latl = dx * lx + dz * lz;
    const float sa = p->vault_key[0], sb = p->vault_key[1];
    const float m1 = sb / VAULT_DROP_U, m2 = (sl - sa) / (1.0f - VAULT_UP_U);
    float s;
    if (u < VAULT_UP_U) s = hermite(u, 0.0f, 0.0f, 0.0f, VAULT_UP_U, sa, m1);
    else if (u < VAULT_DROP_U) s = hermite(u, VAULT_UP_U, sa, m1, VAULT_DROP_U, sb, m2);
    else s = hermite(u, VAULT_DROP_U, sb, m2, 1.0f, sl, 0.0f);
    float k = u / VAULT_UP_U > 1.0f ? 1.0f : u / VAULT_UP_U;               /* square up to the opening */
    k = k * k * (3.0f - 2.0f * k);
    p->x = p->vault_from[0] + nx * s + lx * latl * k;
    p->z = p->vault_from[2] + nz * s + lz * latl * k;
    const float top = p->vault_sill + VAULT_CLEAR_M, y0 = p->vault_from[1], land = p->vault_to[1];
    const float td = (1.0f - VAULT_DROP_U) * VAULT_S;
    if (u < VAULT_PLANT_U) {
        p->y = y0;                                                     /* hands go onto the sill */
    } else if (u < VAULT_UP_U) {
        const float t = 1.0f - (u - VAULT_PLANT_U) / (VAULT_UP_U - VAULT_PLANT_U);
        p->y = y0 + (top - y0) * (1.0f - t * t);                       /* the hop: fast off the ground */
    } else if (u < VAULT_DROP_U) {
        p->y = top + 0.03f * sinf((u - VAULT_UP_U) / (VAULT_DROP_U - VAULT_UP_U) * 3.14159265f);
    } else {
        const float t = (u - VAULT_DROP_U) / (1.0f - VAULT_DROP_U);
        p->y = p->vault_long ? top - 0.5f * GRAVITY * (t * td) * (t * td) : top + (land - top) * t * (0.3f + 0.7f * t);
    }
    if (u >= 1.0f) {
        p->vaulting = 0;
        if (p->vault_long) {                                           /* keep falling to the ground below */
            p->on_ground = 0;
            p->vy = -GRAVITY * td;
        } else {
            p->y = land;
            p->on_ground = 1;
            p->vy = 0.0f;
        }
    }
}

void player_step(Player *p, const World *w, const GameInput *in, float dt, float yaw_deg)
{
    p->px = p->x; p->py = p->y; p->pz = p->z;
    if (p->vaulting) { vault_step(p, dt); return; }
    if (p->on_ground && in->jump_pressed) {
        WindowHit wh;
        if (collide_find_window(w, p->x, p->y, p->z, yaw_deg, &wh)) {
            const Collider *c = &w->colliders[wh.pane];
            const float half_t = 0.5f * (fabsf(wh.nx) > 0.5f ? c->x1 - c->x0 : c->z1 - c->z0);
            const float plane = (0.5f * (c->x0 + c->x1) - p->x) * wh.nx + (0.5f * (c->z0 + c->z1) - p->z) * wh.nz;
            p->vaulting = 1;
            p->vault_t = 0.0f;
            p->vault_from[0] = p->x; p->vault_from[1] = p->y; p->vault_from[2] = p->z;
            memcpy(p->vault_to, wh.to, sizeof p->vault_to);
            p->vault_sill = wh.sill;
            p->vault_top = wh.top;
            p->vault_nx = wh.nx;
            p->vault_nz = wh.nz;
            p->vault_yaw = atan2f(wh.nx, -wh.nz) * 57.29578f;
            p->vault_pane = wh.pane;
            p->vault_long = (uint8_t)(wh.sill - wh.to[1] > VAULT_DROP_MAX_M);
            p->vault_key[0] = plane - half_t - VAULT_NEAR_M;
            if (p->vault_key[0] < 0.0f) p->vault_key[0] = 0.0f;
            p->vault_key[1] = plane + half_t + VAULT_FAR_M;
            p->vault_key[2] = plane - half_t + VAULT_HOLD_M;
            p->blocked = 0;
            vault_step(p, dt);
            return;
        }
    }
    const float yaw = yaw_deg * 3.14159265f / 180.0f;
    const float f = -in->move_y, s = in->move_x;                  /* stick up = forward */
    /* PUBG-style: the body faces the camera; strafing is a little slower and
     * backpedalling slower still (sprint is forward only). */
    float speed = in->sprint ? PLAYER_SPRINT_SPEED : PLAYER_RUN_SPEED;
    if (in->crouch && !in->sprint) speed *= PLAYER_CROUCH_FACTOR;
    if (in->healing) speed *= MED_MOVE_FACTOR;
    const float len = sqrtf(f * f + s * s);
    if (len > 1e-4f) {
        const float fw = f / len;                                 /* 1 forward, 0 sideways, -1 back */
        speed *= fw >= 0.0f ? PLAYER_SIDE_FACTOR + (1.0f - PLAYER_SIDE_FACTOR) * fw
                            : PLAYER_SIDE_FACTOR + (PLAYER_BACK_FACTOR - PLAYER_SIDE_FACTOR) * -fw;
    }
    const float vx = (sinf(yaw) * f + cosf(yaw) * s) * speed;
    const float vz = (-cosf(yaw) * f + sinf(yaw) * s) * speed;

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

    /* Vertical: ground = terrain or the highest floor / stair step within step height (M13b);
     * walking off an edge (more than a step down) starts a fall. */
    float ground = world_height(w, p->x, p->z);
    const float floor_top = collide_floor_top(w, p->x, p->z, p->y + COLL_STEP_M);
    if (floor_top > ground) ground = floor_top;
    if (p->on_ground && in->jump_pressed) { p->vy = PLAYER_JUMP_V; p->on_ground = 0; }
    if (p->on_ground && ground < p->y - PLAYER_STEP_DOWN_M) { p->on_ground = 0; p->vy = 0.0f; }
    if (p->on_ground) {
        p->y = ground;
    } else {
        p->vy -= GRAVITY * dt;
        p->y += p->vy * dt;
        if (p->y <= ground) { p->impact = -p->vy; p->y = ground; p->vy = 0.0f; p->on_ground = 1; }
    }
}

/* Ease towards t: at most acc m/s2, slowing down into it over tau seconds. */
static float ease_to(float v, float t, float tau, float acc, float dt)
{
    const float d = (t - v) * (dt < tau ? dt / tau : 1.0f), m = acc * dt;
    return v + (d > m ? m : (d < -m ? -m : d));
}

static float ground_under(const World *w, float x, float y, float z)
{
    float g = world_height(w, x, z);
    const float f = collide_floor_top(w, x, z, y + COLL_STEP_M);
    return f > g ? f : g;
}

void descent_start(Descent *d, const Player *p, const World *w)
{
    memset(d, 0, sizeof *d);
    d->vh = FALL_GLIDE_MPS;
    d->vy = -4.0f;                                         /* leaving the door */
    d->start_h = p->y - ground_under(w, p->x, p->y, p->z);
    d->height = d->start_h;
}

int descent_step(Descent *d, Player *p, const World *w, const GameInput *in, float dt, float yaw_deg, float pitch_deg)
{
    p->px = p->x; p->py = p->y; p->pz = p->z;
    const float f = -in->move_y, s = in->move_x;           /* stick: forward / sideways */
    const float fwd = f > 0.0f ? f : 0.0f, back = f < 0.0f ? -f : 0.0f, side = fabsf(s);
    float look = (-pitch_deg - FALL_LOOK_LEVEL_DEG) / (FALL_LOOK_DIVE_DEG - FALL_LOOK_LEVEL_DEG);
    look = look < 0.0f ? 0.0f : (look > 1.0f ? 1.0f : look);
    look = look * look * (3.0f - 2.0f * look);
    d->dive = look * (fwd > 0.85f * side ? fwd : 0.85f * side);
    if (!d->chute) {
        const float sink = FALL_SINK_MPS + (FALL_DIVE_SINK_MPS - FALL_SINK_MPS) * d->dive - (FALL_SINK_MPS - FALL_BRAKE_SINK_MPS) * back;
        float glide = FALL_GLIDE_MPS + (FALL_FWD_MPS - FALL_GLIDE_MPS) * fwd - FALL_GLIDE_MPS * 0.6f * back;
        glide += (FALL_DIVE_GLIDE_MPS - glide) * look * fwd;
        const int loss = glide < d->vh;
        d->vy = ease_to(d->vy, -sink, FALL_SINK_TAU, FALL_SINK_ACC, dt);
        d->vh = ease_to(d->vh, glide, loss ? FALL_FWD_LOSS_TAU : FALL_FWD_TAU, loss ? FALL_FWD_LOSS_ACC : FALL_FWD_ACC, dt);
        d->vs = ease_to(d->vs, s * FALL_SIDE_MPS, FALL_FWD_TAU, FALL_FWD_ACC, dt);
        if (d->height <= CHUTE_AUTO_OPEN_M) d->chute = 1;  /* opens by itself */
    } else {
        d->open = d->open + dt / CHUTE_OPEN_S > 1.0f ? 1.0f : d->open + dt / CHUTE_OPEN_S;
        const float sink = CHUTE_SINK_MPS + (CHUTE_FWD_SINK_MPS - CHUTE_SINK_MPS) * fwd + (CHUTE_DIVE_SINK_MPS - CHUTE_FWD_SINK_MPS) * look * fwd;
        const float glide = CHUTE_FWD_MPS + (CHUTE_FWD_MAX_MPS - CHUTE_FWD_MPS) * fwd - (CHUTE_FWD_MAX_MPS - CHUTE_DIVE_FWD_MPS) * look * fwd
                          - CHUTE_FWD_MPS * 0.7f * back;
        const float bite = d->open < 0.5f ? 2.0f * d->open : 1.0f;             /* brakes as the canopy fills */
        d->vy = ease_to(d->vy, -sink, d->vy < -sink ? CHUTE_SLOW_TAU : CHUTE_FAST_TAU, CHUTE_BRAKE_ACC * bite, dt);
        d->vh = ease_to(d->vh, glide, FALL_FWD_TAU, FALL_FWD_ACC, dt);
        d->vs = ease_to(d->vs, s * CHUTE_SIDE_MPS, FALL_FWD_TAU, FALL_FWD_ACC, dt);
    }
    const float yaw = yaw_deg * 3.14159265f / 180.0f;
    p->x += (sinf(yaw) * d->vh + cosf(yaw) * d->vs) * dt;
    p->z += (-cosf(yaw) * d->vh + sinf(yaw) * d->vs) * dt;
    if (p->x < 2.0f) p->x = 2.0f;
    if (p->z < 2.0f) p->z = 2.0f;
    if (p->x > 998.0f) p->x = 998.0f;
    if (p->z > 998.0f) p->z = 998.0f;
    {   /* walls push the falling player away (M21) */
        float cx = p->x, cz = p->z;
        collide_resolve(w, &cx, &cz, p->y, PLAYER_HEIGHT_M, PLAYER_RADIUS_M);
        p->x = cx; p->z = cz;
    }
    p->vy = d->vy;
    p->y += d->vy * dt;
    p->on_ground = 0;
    /* Gable roofs: slide down and off (no standing on a slope); hitting one from the side blocks. */
    {
        float rt, rdx, rdz;
        if (collide_gable_roof(w, p->x, p->z, &rt, &rdx, &rdz) && p->y < rt) {
            if (p->py >= rt - 1.0f) {
                p->y = rt;
                p->x += rdx * ROOF_SLIDE_MPS * dt;
                p->z += rdz * ROOF_SLIDE_MPS * dt;
            } else {
                p->x = p->px;
                p->z = p->pz;
            }
        }
    }
    float ground = ground_under(w, p->x, p->y, p->z);
    if (ground < MAP_SEA_LEVEL_M - PLAYER_WADE_MAX_M) ground = MAP_SEA_LEVEL_M - PLAYER_WADE_MAX_M;   /* deep water: float */
    d->height = p->y - ground;
    if (p->y <= ground) {
        /* No swimming yet: a landing in deep water moves to the nearest wadeable ground. */
        if (MAP_SEA_LEVEL_M - world_height(w, p->x, p->z) > PLAYER_WADE_MAX_M) {
            int found = 0;
            for (float r = 4.0f; r <= 400.0f && !found; r += 4.0f)
                for (int k = 0; k < 24 && !found; ++k) {
                    const float a = (float)k * 0.2618f, x = p->x + cosf(a) * r, z = p->z + sinf(a) * r;
                    if (x < 2.0f || z < 2.0f || x > 998.0f || z > 998.0f) continue;
                    if (MAP_SEA_LEVEL_M - world_height(w, x, z) <= PLAYER_WADE_MAX_M * 0.8f) { p->x = x; p->z = z; found = 1; }
                }
            ground = world_height(w, p->x, p->z);
        }
        p->y = ground;
        p->vy = 0.0f;
        p->on_ground = 1;
        d->height = 0.0f;
        float cx = p->x, cz = p->z;                      /* not inside a wall or a trunk */
        collide_resolve(w, &cx, &cz, p->y, PLAYER_HEIGHT_M, PLAYER_RADIUS_M);
        p->x = cx; p->z = cz;
        return 1;
    }
    return 0;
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

/* Walks forward (-Z) for 6 s from (x0, 610) tracking the highest feet height and the final one
 * (long enough to climb, cross the landing and finish the fall). */
static void test_walk_track(const World *w, float x0, float *max_y, float *end_y)
{
    Player p;
    memset(&p, 0, sizeof p);
    p.x = p.px = x0; p.z = p.pz = 610.0f;
    p.y = p.py = world_height(w, p.x, p.z);
    p.on_ground = 1;
    GameInput in;
    memset(&in, 0, sizeof in);
    in.move_y = -1.0f;
    *max_y = p.y;
    for (int i = 0; i < 360; ++i) {
        player_step(&p, w, &in, 1.0f / 60.0f, 0.0f);
        if (p.y > *max_y) *max_y = p.y;
    }
    *end_y = p.y;
}

static int check(int ok, const char *what, float v)
{
    LOGI("player selftest  %-34s %8.2f -> %s", what, v, ok ? "PASS" : "FAIL");
    return !ok;
}

/* Collision + raycasts on flat ground (20 m) with a trunk, a wall and a low rock. */
static int collision_selftest(World *w)
{
    enum { NC = 29, STEP0 = 3, SLAB = 15, DOOR = 16, FLAT = 17, GLO = 18, GUP = 19, WL = 20, WR = 21, WS = 22, PANE = 23,
           CEIL = 24, WL2 = 25 };
    static Collider c[NC];
    static uint16_t first[MAP_GRID_COUNT * MAP_GRID_COUNT], count[MAP_GRID_COUNT * MAP_GRID_COUNT], idx[128];
    static uint16_t rfirst[WORLD_RGRID_N * WORLD_RGRID_N], rcount[WORLD_RGRID_N * WORLD_RGRID_N], ridx[128];
    static RayEntry rent[128];
    static uint8_t off[NC];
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
    /* stairs at x 519.5..520.5 rising towards -z from z 600 (12 x 0.25 m), landing slab to z 590 */
    for (int i = 0; i < 12; ++i) {
        Collider *s = &c[STEP0 + i];
        s->x0 = 519.5f; s->x1 = 520.5f; s->z0 = 600.0f - (float)(i + 1) * 0.28f; s->z1 = 600.0f - (float)i * 0.28f;
        s->y0 = 20.0f; s->y1 = 20.0f + (float)(i + 1) * 0.25f;
        s->type = MAP_COLL_BOX; s->flags = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_FLOOR;
    }
    c[SLAB].x0 = 519.5f; c[SLAB].x1 = 520.5f; c[SLAB].z0 = 590.0f; c[SLAB].z1 = 600.0f - 12.0f * 0.28f;
    c[SLAB].y0 = 22.8f; c[SLAB].y1 = 23.0f; c[SLAB].type = MAP_COLL_BOX;
    c[SLAB].flags = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_FLOOR;
    /* door blocker at x 539.45..540.55, z 599.9..600.1 */
    c[DOOR].x0 = 539.45f; c[DOOR].x1 = 540.55f; c[DOOR].z0 = 599.9f; c[DOOR].z1 = 600.1f; c[DOOR].y0 = 19.95f;
    c[DOOR].y1 = 22.05f; c[DOOR].type = MAP_COLL_BOX;
    c[DOOR].flags = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_DOOR;
    /* flat roof slab x 560..570, z 590..600, top 26.15 (house 1); gable roof x 580..590, z 590..600,
     * span along z: eaves box 23..24 over the full footprint, ridge box 24..25 over z 592.5..597.5 (house 2) */
    c[FLAT].x0 = 560.0f; c[FLAT].x1 = 570.0f; c[FLAT].z0 = 590.0f; c[FLAT].z1 = 600.0f; c[FLAT].y0 = 26.0f;
    c[FLAT].y1 = 26.15f; c[FLAT].type = MAP_COLL_BOX; c[FLAT].flags = MAP_COLL_SHOT | MAP_COLL_CAMERA; c[FLAT].owner = 1;
    c[GLO].x0 = 580.0f; c[GLO].x1 = 590.0f; c[GLO].z0 = 590.0f; c[GLO].z1 = 600.0f; c[GLO].y0 = 23.0f; c[GLO].y1 = 24.0f;
    c[GLO].type = MAP_COLL_BOX; c[GLO].flags = MAP_COLL_SHOT | MAP_COLL_CAMERA; c[GLO].owner = 2;
    c[GUP].x0 = 580.0f; c[GUP].x1 = 590.0f; c[GUP].z0 = 592.5f; c[GUP].z1 = 597.5f; c[GUP].y0 = 24.0f; c[GUP].y1 = 25.0f;
    c[GUP].type = MAP_COLL_BOX; c[GUP].flags = MAP_COLL_SHOT | MAP_COLL_CAMERA; c[GUP].owner = 2;
    c[0].owner = c[1].owner = c[2].owner = MAP_COLL_OWNER_NONE;
    /* wall along x at z 640..640.2 with a window x 501.5..502.5, sill y 21, top y 22 (house 3) */
    {
        /* (after M31) plus an upper-floor slab 2.8 m over the room behind it (the flat block case: the
         * old vault ended in the air under it and was pushed back out), and a second wall whose window
         * pane lies just across the 31.25 m grid-cell border at z 625 from the player (house 4) */
        static const float k_wall[8][6] = {
            { 498.0f, 19.0f, 640.0f, 501.5f, 23.0f, 640.2f },     /* left of the window */
            { 502.5f, 19.0f, 640.0f, 506.0f, 23.0f, 640.2f },     /* right */
            { 501.5f, 19.0f, 640.0f, 502.5f, 21.0f, 640.2f },     /* below the sill */
            { 501.5f, 21.0f, 640.0f, 502.5f, 22.0f, 640.2f },     /* the pane */
            { 538.0f, 19.0f, 624.6f, 541.5f, 23.0f, 624.8f },     /* house 4: left */
            { 542.5f, 19.0f, 624.6f, 546.0f, 23.0f, 624.8f },     /* right */
            { 541.5f, 19.0f, 624.6f, 542.5f, 21.0f, 624.8f },     /* below the sill */
            { 541.5f, 21.0f, 624.6f, 542.5f, 22.0f, 624.8f },     /* the pane (cell row 19; the player stands in row 20) */
        };
        for (int i = 0; i < 8; ++i) {
            Collider *q = &c[i < 4 ? WL + i : WL2 + i - 4];
            q->x0 = k_wall[i][0]; q->y0 = k_wall[i][1]; q->z0 = k_wall[i][2];
            q->x1 = k_wall[i][3]; q->y1 = k_wall[i][4]; q->z1 = k_wall[i][5];
            q->type = MAP_COLL_BOX;
            q->flags = (i & 3) == 3 ? MAP_COLL_CAMERA : (MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA);
            q->owner = (uint16_t)(i < 4 ? 3 : 4);
        }
        c[CEIL].x0 = 498.0f; c[CEIL].x1 = 506.0f; c[CEIL].z0 = 634.0f; c[CEIL].z1 = 640.0f;
        c[CEIL].y0 = 22.8f; c[CEIL].y1 = 23.0f; c[CEIL].type = MAP_COLL_BOX;
        c[CEIL].flags = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_FLOOR; c[CEIL].owner = 3;
    }
    for (int i = 0; i < NC; ++i) { collider_finish(&c[i]); collider_mark_roof(&c[i]); }
    memset(off, 0, sizeof off);
    const int n = collide_build_grid(c, NC, first, count, idx, 128);
    collide_block_max(w->heights, block_max, block_slope);
    w->colliders = c; w->ncolliders = NC;
    w->coll_off = off;
    w->grid_first = first; w->grid_count = count; w->grid_idx = idx; w->grid_nidx = (uint32_t)n;
    collide_build_ray_grid(c, NC, NULL, NULL, 0, rfirst, rcount, ridx, rent, 128);
    w->rgrid_first = rfirst; w->rgrid_count = rcount; w->rgrid_ent = rent;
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

    /* M13b: stairs up to the landing, then off its far edge (fall back to the ground). */
    float top_y = 0.0f, end_y = 0.0f;
    test_walk_track(w, 520.0f, &top_y, &end_y);
    f += check(top_y > 22.95f && top_y < 23.05f, "stairs: reached the landing (y)", top_y);
    f += check(end_y > 19.95f && end_y < 20.05f, "stairs: fell off the far edge (y)", end_y);
    /* M13b: a closed door blocks, an open one (blocker switched off) lets you through. */
    d = test_walk_x(w, 540.0f, &blocked);
    f += check(blocked && fabsf((610.0f - d) - (600.1f + PLAYER_RADIUS_M)) < 0.05f, "closed door: stop z (m)", 610.0f - d);
    const float o5[3] = { 540.0f, 21.0f, 620.0f };
    world_raycast(w, o5, dz, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind == RAY_HIT_COLLIDER && h.collider == DOOR, "closed door: ray hits the door (m)", h.t);
    off[DOOR] = 1;
    d = test_walk_x(w, 540.0f, &blocked);
    f += check(d > 21.0f, "open door: walk through (m)", d);
    world_raycast(w, o5, dz, 100.0f, MAP_COLL_SHOT, 1, &h);
    f += check(h.kind != RAY_HIT_COLLIDER, "open door: ray passes (kind)", (float)h.kind);
    /* User request after M14b: the open leaf itself is solid. Hinge at (539.45, 600), leaf
     * swung 90 deg to lie along +x (x 539.45..540.55): walking into its face stops, past its end passes. */
    static float leaf_angle = 90.0f;
    w->ndoors = 1;
    memset(&w->doors[0], 0, sizeof w->doors[0]);
    w->doors[0].hx = 539.45f; w->doors[0].hz = 600.0f; w->doors[0].y = 19.95f;
    w->doors[0].w = 1.1f; w->doors[0].h = 2.1f;
    w->doors[0].dir_closed = 3; w->doors[0].dir_open = 0; w->doors[0].coll = DOOR;
    w->door_angle = &leaf_angle;
    d = test_walk_x(w, 540.0f, &blocked);
    f += check(blocked && fabsf((610.0f - d) - (600.0f + PLAYER_RADIUS_M + 0.5f * MAP_DOOR_THICK_M)) < 0.05f,
               "open leaf: stop z (m)", 610.0f - d);
    d = test_walk_x(w, 541.2f, &blocked);
    f += check(d > 21.0f, "open leaf: pass its end (m)", d);
    /* Window vault: blocked by the sill when walking; JUMP facing the window climbs through it. */
    {
        Player vp;
        GameInput in;
        memset(&vp, 0, sizeof vp);
        memset(&in, 0, sizeof in);
        vp.x = 502.0f; vp.z = 641.0f; vp.y = 20.0f; vp.on_ground = 1;
        const int can = player_can_vault(&vp, w, 0.0f);            /* facing -z: the window */
        const int cant_away = player_can_vault(&vp, w, 180.0f);
        in.move_y = -1.0f;
        for (int fr = 0; fr < 60; ++fr) player_step(&vp, w, &in, 1.0f / 60.0f, 0.0f);   /* walk into the wall */
        const float stop_z = vp.z;
        in.jump_pressed = 1;
        player_step(&vp, w, &in, 1.0f / 60.0f, 0.0f);
        in.jump_pressed = 0;
        in.move_y = 0.0f;
        for (int fr = 0; fr < 120; ++fr) player_step(&vp, w, &in, 1.0f / 60.0f, 0.0f);
        const int ok = can && !cant_away && stop_z > 640.2f && vp.z < 640.0f - PLAYER_RADIUS_M && vp.on_ground &&
                       fabsf(vp.y - 20.0f) < 0.05f;
        LOGI("player selftest  window vault: offered %d (back turned %d), wall stop z %.2f, after z %.2f y %.2f -> %s",
             can, cant_away, stop_z, vp.z, vp.y, ok ? "PASS" : "FAIL");
        f += !ok;
        /* After M31: back out from under the upper-floor slab, standing outside within VAULT_S;
         * then a window whose pane sits in the next grid cell (both were refused or failed before). */
        in.move_y = -1.0f;
        for (int fr = 0; fr < 30; ++fr) player_step(&vp, w, &in, 1.0f / 60.0f, 180.0f);   /* back to the wall, facing +z */
        in.move_y = 0.0f;
        in.jump_pressed = 1;
        int steps = 0;
        for (; steps < 120; ++steps) {
            player_step(&vp, w, &in, 1.0f / 60.0f, 180.0f);
            in.jump_pressed = 0;
            if (!vp.vaulting && vp.on_ground) break;
        }
        const int ok_out = vp.z > 640.2f + PLAYER_RADIUS_M && fabsf(vp.y - 20.0f) < 0.05f && steps <= (int)(VAULT_S * 60.0f) + 2;
        LOGI("player selftest  vault out under a slab: after z %.2f y %.2f in %d steps -> %s", vp.z, vp.y, steps + 1,
             ok_out ? "PASS" : "FAIL");
        f += !ok_out;
        memset(&vp, 0, sizeof vp);
        vp.x = 542.0f; vp.z = 625.5f; vp.y = 20.0f; vp.on_ground = 1;   /* grid row 20; the pane is in row 19 */
        const int can2 = player_can_vault(&vp, w, 0.0f);
        in.jump_pressed = 1;
        for (int fr = 0; fr < 90; ++fr) { player_step(&vp, w, &in, 1.0f / 60.0f, 0.0f); in.jump_pressed = 0; }
        const int ok_cell = can2 && vp.z < 624.6f - PLAYER_RADIUS_M && vp.on_ground && fabsf(vp.y - 20.0f) < 0.05f;
        LOGI("player selftest  vault across a grid-cell border: offered %d, after z %.2f -> %s", can2, vp.z,
             ok_cell ? "PASS" : "FAIL");
        f += !ok_cell;
    }
    /* M21 descent: a flat roof is landed on; a gable roof slides the player off to the ground. */
    {
        static const float drops[2][2] = { { 565.0f, 595.0f }, { 585.0f, 594.0f } };
        for (int t = 0; t < 2; ++t) {
            Player dp;
            Descent dsc;
            GameInput in;
            memset(&dp, 0, sizeof dp);
            memset(&in, 0, sizeof in);
            dp.x = drops[t][0]; dp.z = drops[t][1]; dp.y = 60.0f;
            descent_start(&dsc, &dp, w);
            dsc.chute = 1; dsc.open = 1.0f; dsc.vh = 0.0f; dsc.vy = -4.5f;
            int landed = 0;
            for (int fr = 0; fr < 60 * 40 && !landed; ++fr) {
                dsc.vh = 0.0f;                            /* straight down: test the roof, not the glide */
                landed = descent_step(&dsc, &dp, w, &in, 1.0f / 60.0f, 0.0f, 0.0f);
            }
            const int ok = t == 0 ? (landed && fabsf(dp.y - 26.15f) < 0.05f)
                                  : (landed && fabsf(dp.y - 20.0f) < 0.05f && dp.z < 590.0f);
            LOGI("player selftest  chute onto a %s roof: landed %d at y %.2f z %.2f -> %s", t ? "gable" : "flat", landed,
                 dp.y, dp.z, ok ? "PASS" : "FAIL");
            f += !ok;
        }
    }
    w->door_angle = NULL;
    w->ndoors = 0;
    w->coll_off = NULL;
    w->colliders = NULL; w->ncolliders = 0;
    w->rgrid_first = w->rgrid_count = NULL;
    w->rgrid_ent = NULL;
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
