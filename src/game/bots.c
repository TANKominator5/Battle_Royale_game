/* Survive Royale - bots (see bots.h). */
#include "game/bots.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "world/collide.h"

static float frand(Bots *bs)
{
    uint32_t x = bs->rng ? bs->rng : 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    bs->rng = x;
    return (float)(x >> 8) / 16777216.0f;
}

void bots_new_match(Bots *bs, const World *w, uint32_t seed)
{
    memset(bs, 0, sizeof *bs);
    bs->rng = seed ^ 0xB07B07u;
    nav_build(&bs->nav, w);
    int order[MAP_LANDING_COUNT];
    const int nl = w->nlanding;
    for (int i = 0; i < nl; ++i) order[i] = i;
    for (int i = nl - 1; i > 0; --i) {                     /* shuffle: 20 of the 40 landing points */
        const int j = (int)(frand(bs) * (float)(i + 1)) % (i + 1);
        const int t = order[i]; order[i] = order[j]; order[j] = t;
    }
    bs->n = nl < BOT_MAX ? nl : BOT_MAX;
    for (int i = 0; i < bs->n; ++i) {
        Bot *b = &bs->b[i];
        b->state = BS_WAIT;
        b->land = order[i];
        b->spawn_t = BOT_LAND_MIN_S + frand(bs) * (BOT_LAND_MAX_S - BOT_LAND_MIN_S);
        b->tick = (uint8_t)i;
        b->goal_loot = -1;
        health_reset(&b->health);
        inv_reset(&b->inv);
    }
}

int bots_alive(const Bots *bs)
{
    int n = 0;
    for (int i = 0; i < bs->n; ++i) n += bs->b[i].state == BS_WAIT || bs->b[i].state == BS_LOOT || bs->b[i].state == BS_ROAM;
    return n;
}

/* ---- goals ---- */

static void release_claim(Bots *bs, Bot *b)
{
    if (b->goal_loot >= 0 && b->goal_loot < GAME_MAX_LOOT && bs->claimed[b->goal_loot] == (uint8_t)(1 + (b - bs->b)))
        bs->claimed[b->goal_loot] = 0;
    b->goal_loot = -1;
}

/* The building whose footprint holds (x, z), or -1. */
static int house_at(const World *w, float x, float z)
{
    for (int i = 0; i < w->nhouses; ++i) {
        const MapHouse *h = &w->houses[i];
        const float hw = (h->rot & 1) ? h->half_d : h->half_w, hd = (h->rot & 1) ? h->half_w : h->half_d;
        if (fabsf(x - h->x) < hw && fabsf(z - h->z) < hd) return i;
    }
    return -1;
}

static void set_goal(Bot *b, float x, float y, float z)
{
    b->goal[0] = x; b->goal[1] = y; b->goal[2] = z;
    b->prog_x = b->p.x; b->prog_z = b->p.z; b->prog_t = 0.0f;
    b->prog_best = 1e9f;
    b->path_len = b->path_i = 0;
}

/* Where the bot walks now: the next road node of its route, else the goal. */
static void target(const Bots *bs, const Bot *b, float *x, float *z)
{
    if (b->path_i < b->path_len) {
        *x = bs->nav.x[b->path[b->path_i]];
        *z = bs->nav.z[b->path[b->path_i]];
    } else {
        *x = b->goal[0];
        *z = b->goal[2];
    }
}

static int pick_loot(Bots *bs, Bot *b, const GameState *g, const World *w)
{
    const LootState *l = &g->loot;
    int best = -1;
    float bd = BOT_LOOT_RADIUS_M * BOT_LOOT_RADIUS_M;
    for (int i = 0; i < l->n; ++i) {
        const LootItem *it = &l->items[i];
        if ((it->flags & LOOT_TAKEN) || bs->claimed[i]) continue;
        if (it->y - world_height(w, it->x, it->z) > 1.5f) continue;     /* upstairs: not yet */
        if (inv_room_for(&b->inv, it->item, 1) < 1) continue;
        const ItemDef *d = &k_items[it->item];
        if (d->kind == IK_WEAPON && b->inv.weapon[0] && b->inv.weapon[1]) continue;
        if ((d->kind == IK_HELMET && b->inv.helmet >= it->item) || (d->kind == IK_VEST && b->inv.vest >= it->item) ||
            (d->kind == IK_PACK && b->inv.pack >= it->item)) continue;
        const float dx = it->x - b->p.x, dz = it->z - b->p.z, dd = dx * dx + dz * dz;
        if (dd < bd) { bd = dd; best = i; }
    }
    release_claim(bs, b);
    if (best < 0) return 0;
    b->goal_loot = best;
    bs->claimed[best] = (uint8_t)(1 + (b - bs->b));
    const LootItem *it = &l->items[best];
    const int h = house_at(w, it->x, it->z);
    if (h >= 0 && house_at(w, b->p.x, b->p.z) != h) {      /* indoors: through the door */
        b->phase = 0;
        set_goal(b, w->houses[h].door_x, it->y, w->houses[h].door_z);
    } else {
        b->phase = 1;
        set_goal(b, it->x, it->y, it->z);
    }
    return 1;
}

static void pick_site(Bots *bs, Bot *b, const World *w)
{
    if (!w->nsites) return;
    int s = (int)(frand(bs) * (float)w->nsites) % w->nsites;
    for (int k = 0; k < 4 && s == b->goal_site; ++k) s = (int)(frand(bs) * (float)w->nsites) % w->nsites;
    b->goal_site = s;
    const MapSite *si = &w->sites[s];
    const float a = frand(bs) * 6.2831853f, r = frand(bs) * 10.0f;
    set_goal(b, si->x + cosf(a) * r, si->y, si->z + sinf(a) * r);
    /* Long trips follow the roads (round lakes and steep ground). */
    const float dx = b->goal[0] - b->p.x, dz = b->goal[2] - b->p.z;
    if (dx * dx + dz * dz > 60.0f * 60.0f) {
        const int n0 = nav_nearest(&bs->nav, b->p.x, b->p.z), n1 = bs->nav.site_node[s];
        b->path_len = (uint8_t)nav_path(&bs->nav, n0, n1, b->path, NAV_PATH_MAX);
        b->path_i = 0;
    }
}

static void enter(Bots *bs, Bot *b, int state, const GameState *g, const World *w)
{
    b->state = (uint8_t)state;
    b->state_t = 0.0f;
    b->stuck_t = b->side_t = 0.0f;
    if (state == BS_LOOT) {
        b->state_len = BOT_LOOT_MIN_S + frand(bs) * (BOT_LOOT_MAX_S - BOT_LOOT_MIN_S);
        if (!pick_loot(bs, b, g, w)) { b->state = BS_ROAM; pick_site(bs, b, w); }
    } else if (state == BS_ROAM) {
        release_claim(bs, b);
        pick_site(bs, b, w);
    }
}

/* ---- movement ---- */

static int ray_clear(const World *w, const Bot *b, float yaw_deg, float len)
{
    const float a = yaw_deg * 0.017453293f;
    const float o[3] = { b->p.x, b->p.y + 1.0f, b->p.z }, d[3] = { sinf(a), 0.0f, -cosf(a) };
    RayHit h;
    return world_raycast(w, o, d, len, MAP_COLL_MOVE, 0, &h) == RAY_HIT_NONE;
}

/* Opens a closed door the bot is standing at. */
static void open_doors(GameState *g, const World *w, const Bot *b)
{
    for (int i = 0; i < w->ndoors; ++i) {
        const MapDoor *d = &w->doors[i];
        const float dx = d->hx - b->p.x, dz = d->hz - b->p.z;
        if (dx * dx + dz * dz > 2.2f * 2.2f || fabsf(d->y - b->p.y) > 1.5f) continue;
        if (!g->door_open[i]) door_toggle(g, w, i);
    }
}

static void decide(Bots *bs, Bot *b, GameState *g, const World *w, const float player[3])
{
    const float dx = b->goal[0] - b->p.x, dz = b->goal[2] - b->p.z, dist = sqrtf(dx * dx + dz * dz);
    if (b->state == BS_LOOT) {
        const LootItem *it = b->goal_loot >= 0 ? &g->loot.items[b->goal_loot] : NULL;
        if (!it || (it->flags & LOOT_TAKEN)) { if (!pick_loot(bs, b, g, w)) enter(bs, b, BS_ROAM, g, w); return; }
        if (b->phase == 0 && dist < BOT_ARRIVE_M + 0.6f) {
            open_doors(g, w, b);
            b->phase = 1;
            set_goal(b, it->x, it->y, it->z);
        } else if (b->phase == 1 && dist < BOT_PICK_M && fabsf(it->y - b->p.y) < 1.5f) {
            const float pos[3] = { b->p.x, b->p.y, b->p.z };
            const int idx = b->goal_loot;
            release_claim(bs, b);
            if (inv_pickup(&b->inv, &g->loot, idx, pos, b->yaw) != PICK_NONE) b->pickups++;
            if (b->pickups >= BOT_LOOT_PICKUPS || b->state_t > b->state_len) enter(bs, b, BS_ROAM, g, w);
            else if (!pick_loot(bs, b, g, w)) enter(bs, b, BS_ROAM, g, w);
            return;
        }
        if (b->state_t > b->state_len) { enter(bs, b, BS_ROAM, g, w); return; }
    } else if (b->state == BS_ROAM && dist < 6.0f) {
        pick_site(bs, b, w);
    }
    if (dist < 4.0f) open_doors(g, w, b);
    /* Stuck: side-step -> new goal -> hidden teleport (one step each). */
    if (b->escalate == 3) {
        const float px = player[0] - b->p.x, pz = player[2] - b->p.z;
        if (px * px + pz * pz > BOT_TELEPORT_HIDE_M * BOT_TELEPORT_HIDE_M && w->nlanding) {
            const MapLanding *L = &w->landing[(int)(frand(bs) * (float)w->nlanding) % w->nlanding];
            b->p.x = b->p.px = L->x; b->p.z = b->p.pz = L->z; b->p.y = b->p.py = L->y;
            b->p.vy = 0.0f; b->p.on_ground = 1;
            bs->teleports++;
        }
        b->stuck_t = 0.0f;
        b->escalate = 0;
        enter(bs, b, BS_ROAM, g, w);
    } else if (b->escalate == 2) {
        b->escalate = 4;                                   /* done: wait for the teleport stage */
        if (b->state == BS_LOOT) { if (!pick_loot(bs, b, g, w)) enter(bs, b, BS_ROAM, g, w); }
        else pick_site(bs, b, w);
    }
}

static void move(Bots *bs, Bot *b, GameState *g, const World *w, float dt)
{
    float tx, tz;
    target(bs, b, &tx, &tz);
    float dx = tx - b->p.x, dz = tz - b->p.z, dist = sqrtf(dx * dx + dz * dz);
    while (b->path_i < b->path_len && dist < BOT_NODE_M) {   /* next road node */
        b->path_i++;
        b->prog_best = 1e9f;
        target(bs, b, &tx, &tz);
        dx = tx - b->p.x; dz = tz - b->p.z; dist = sqrtf(dx * dx + dz * dz);
    }
    GameInput in;
    memset(&in, 0, sizeof in);
    float want = atan2f(dx, -dz) * 57.29578f;
    const int arrive = b->path_i >= b->path_len && dist < (b->phase == 1 && b->state == BS_LOOT ? BOT_PICK_M * 0.6f : BOT_ARRIVE_M);
    if (b->side_t > 0.0f) {
        b->side_t -= dt;
        want += 90.0f * b->side_dir;
    } else if (!arrive && (bs->frame + b->tick) % 6 == 0) {   /* feelers, a few times a second */
        if (!ray_clear(w, b, want, BOT_FEELER_M)) {
            const int l = ray_clear(w, b, want - 30.0f, BOT_FEELER_M), r = ray_clear(w, b, want + 30.0f, BOT_FEELER_M);
            if (l && !r) want -= 35.0f;
            else if (r && !l) want += 35.0f;
            else if (l && r) want += (b->tick & 1) ? 35.0f : -35.0f;
            else want += 70.0f * ((b->tick & 1) ? 1.0f : -1.0f);
        }
    }
    /* turn towards the wanted heading */
    float dy = want - b->yaw;
    while (dy > 180.0f) dy -= 360.0f;
    while (dy < -180.0f) dy += 360.0f;
    const float turn = BOT_TURN_DPS * dt;
    b->yaw += dy > turn ? turn : (dy < -turn ? -turn : dy);
    if (!arrive) in.move_y = fabsf(dy) > 100.0f ? -0.3f : (b->state == BS_LOOT && dist < 6.0f ? -0.5f : -1.0f);
    player_step(&b->p, w, &in, dt, b->yaw);
    (void)g;
    /* progress check every second */
    b->prog_t += dt;
    if (b->prog_t >= 1.0f) {
        /* progress = getting closer to the target (wobbling in place counts as stuck) */
        const int fresh = b->prog_best > 1e8f;           /* a new target: this check only sets the baseline */
        const int closer = dist < b->prog_best - BOT_STUCK_MOVE_M;
        if (dist < b->prog_best) b->prog_best = dist;
        if (fresh) {
            /* keep the stuck clock as it is */
        } else if (b->side_t > 0.0f) {                            /* side-stepping: the clock keeps running */
            b->stuck_t += b->prog_t;
        } else if (!arrive && !closer) {
            b->stuck_t += b->prog_t;
            if (b->escalate == 0 && b->stuck_t >= BOT_STUCK_SIDE_S) {
                b->escalate = 1;
                b->side_t = 1.0f;
                b->side_dir = frand(bs) < 0.5f ? -1.0f : 1.0f;
                bs->stuck_events++;
            } else if (b->escalate == 1 && b->stuck_t >= BOT_STUCK_NEWGOAL_S) {
                b->escalate = 2;
            } else if (b->escalate == 4 && b->stuck_t >= BOT_STUCK_TELEPORT_S) {
                b->escalate = 3;
            }
        } else {
            b->stuck_t = 0.0f;
            b->escalate = 0;
        }
        b->prog_t = 0.0f;
        b->prog_x = b->p.x;
        b->prog_z = b->p.z;
    }
}

void bots_step(Bots *bs, GameState *g, const World *w, float match_t, float dt, const float player[3])
{
    bs->frame++;
    for (int i = 0; i < bs->n; ++i) {
        Bot *b = &bs->b[i];
        if (b->state == BS_GONE) continue;
        if (b->state == BS_WAIT) {
            if (match_t < b->spawn_t || b->land >= w->nlanding) continue;
            const MapLanding *L = &w->landing[b->land];
            memset(&b->p, 0, sizeof b->p);
            b->p.x = b->p.px = L->x; b->p.z = b->p.pz = L->z; b->p.y = b->p.py = L->y;
            b->p.on_ground = 1;
            b->yaw = frand(bs) * 360.0f;
            anim_init(&b->anim, b->yaw);
            enter(bs, b, BS_LOOT, g, w);
            continue;
        }
        if (b->state == BS_DEAD) {
            b->dead_t += dt;
            if (b->dead_t > BOT_BODY_S) b->state = BS_GONE;
            continue;
        }
        b->state_t += dt;
        const float px = player[0] - b->p.x, pz = player[2] - b->p.z;
        const int near = px * px + pz * pz < BOT_NEAR_M * BOT_NEAR_M;
        const uint32_t period = near ? 6u : 30u;               /* 10 Hz near, 2 Hz far */
        if (!bs->hold && (bs->frame + b->tick) % period == 0) decide(bs, b, g, w, player);
        if (!bs->hold && (b->state == BS_LOOT || b->state == BS_ROAM)) move(bs, b, g, w, dt);
        if (bs->hold) { b->p.px = b->p.x; b->p.py = b->p.y; b->p.pz = b->p.z; }
        health_step(&b->health, &b->inv, dt);
        AnimInput ai;
        memset(&ai, 0, sizeof ai);
        ai.vx = (b->p.x - b->p.px) / dt;
        ai.vz = (b->p.z - b->p.pz) / dt;
        ai.on_ground = b->p.on_ground;
        ai.view_yaw = b->yaw;
        anim_step(&b->anim, &ai, dt);
    }
}

int bots_hit(Bots *bs, int i, GameState *g, float dmg, int zone)
{
    Bot *b = &bs->b[i];
    if (b->state != BS_LOOT && b->state != BS_ROAM) return 0;
    damage_take(&b->health, &b->inv, dmg, zone, -1000.0f);
    if (b->health.hp > 0.0f) return 0;
    /* Death: everything it carried drops where it fell. */
    const float pos[3] = { b->p.x, b->p.y, b->p.z };
    for (int s = 0; s < 2; ++s) inv_drop_weapon(&b->inv, &g->loot, s, pos, b->yaw + 60.0f * (float)s);
    inv_drop_gear(&b->inv, &g->loot, IK_HELMET, pos, b->yaw);
    inv_drop_gear(&b->inv, &g->loot, IK_VEST, pos, b->yaw + 120.0f);
    for (int it = 1; it < ITEM_COUNT; ++it) if (b->inv.count[it]) inv_drop_stack(&b->inv, &g->loot, it, pos, b->yaw + 30.0f * (float)it);
    inv_drop_gear(&b->inv, &g->loot, IK_PACK, pos, b->yaw + 200.0f);
    release_claim(bs, b);
    b->state = BS_DEAD;
    b->dead_t = 0.0f;
    return 1;
}
