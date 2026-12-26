/* Survive Royale - bots (see bots.h). */
#include "game/bots.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "platform/log.h"
#include "game/weapons.h"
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
    bs->player_killed_by = -1;
    bs->hunt = -1;
    bs->next_hunt = BOT_HUNT_START_S;
    bs->next_hint = BOT_HINT_FIRST_S;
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
        b->target = -1;
        b->duel_with = -1;
        health_reset(&b->health);
        inv_reset(&b->inv);
    }
}

int bots_alive(const Bots *bs)
{
    int n = 0;
    for (int i = 0; i < bs->n; ++i) n += bs->b[i].state == BS_WAIT || bot_active(&bs->b[i]);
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

/* How much a bot wants an item (0 = not at all): a gun first, then its ammo, armour, meds. */
static float loot_want(const Bot *b, int item)
{
    const ItemDef *d = &k_items[item];
    const Inventory *v = &b->inv;
    switch (d->kind) {
    case IK_WEAPON: return !v->weapon[0] && !v->weapon[1] ? 6.0f : (v->weapon[0] && v->weapon[1] ? 0.0f : 2.0f);
    case IK_AMMO:
        for (int s = 0; s < 2; ++s)
            if (v->weapon[s] && k_items[v->weapon[s]].ammo == item) return v->count[item] < 60 ? 5.0f : 0.5f;
        return 0.0f;
    case IK_HELMET: return item > v->helmet ? 2.5f : 0.0f;
    case IK_VEST:   return item > v->vest ? 2.5f : 0.0f;
    case IK_PACK:   return item > v->pack ? 1.5f : 0.0f;
    case IK_MED:    return v->count[ITEM_BANDAGE] + v->count[ITEM_FIRSTAID] + v->count[ITEM_HEALTHSHOT] + v->count[ITEM_ELECTROLYTE] < 4 ? 1.2f : 0.0f;
    default:        return 0.0f;                         /* sights: not yet */
    }
}

static int pick_loot(Bots *bs, Bot *b, const GameState *g, const World *w)
{
    const LootState *l = &g->loot;
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < l->n; ++i) {
        const LootItem *it = &l->items[i];
        if ((it->flags & LOOT_TAKEN) || bs->claimed[i]) continue;
        if (it->y - world_height(w, it->x, it->z) > 1.5f) continue;     /* upstairs: not yet */
        if (inv_room_for(&b->inv, it->item, 1) < 1) continue;
        const float want = loot_want(b, it->item);
        if (want <= 0.0f) continue;
        const float dx = it->x - b->p.x, dz = it->z - b->p.z, dd = dx * dx + dz * dz;
        if (dd > BOT_LOOT_RADIUS_M * BOT_LOOT_RADIUS_M) continue;
        const float score = sqrtf(dd) / want;                  /* nearer and more wanted first */
        if (score < bd) { bd = score; best = i; }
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
    } else if (state == BS_INVEST || state == BS_CHASE) {
        release_claim(bs, b);
        b->scanning = 0;
        b->state_len = state == BS_CHASE ? BOT_CHASE_S : BOT_INVEST_S + 20.0f;
        const float *p = state == BS_CHASE ? b->last_seen : b->alert;
        set_goal(b, p[0], p[1], p[2]);
    } else if (state == BS_ATTACK) {
        release_claim(bs, b);
        b->react_t = BOT_REACT_MIN_S + frand(bs) * (BOT_REACT_MAX_S - BOT_REACT_MIN_S);
        b->burst_left = 0;
        b->pause_t = 0.0f;
        b->strafe_dir = frand(bs) < 0.5f ? -1.0f : 1.0f;
    } else if (state == BS_FLEE) {
        release_claim(bs, b);
        b->state_len = BOT_FLEE_S;
        float dx = b->p.x - b->last_seen[0], dz = b->p.z - b->last_seen[2];
        const float l = sqrtf(dx * dx + dz * dz);
        if (l > 0.1f) { dx /= l; dz /= l; } else { dx = 1.0f; dz = 0.0f; }
        float gx = b->p.x + dx * BOT_FLEE_M, gz = b->p.z + dz * BOT_FLEE_M;
        gx = gx < 20.0f ? 20.0f : (gx > 980.0f ? 980.0f : gx);
        gz = gz < 20.0f ? 20.0f : (gz > 980.0f ? 980.0f : gz);
        set_goal(b, gx, b->p.y, gz);
    }
}

/* ---- combat (M25) ---- */

static int target_pos(const Bots *bs, const BotCtx *ctx, int t, float out[3], float *crouch)
{
    if (t == BOT_PLAYER) {
        if (!ctx->player_alive) return 0;
        memcpy(out, ctx->player, sizeof ctx->player);
        *crouch = ctx->player_crouch;
        return 1;
    }
    if (t < 0 || t >= bs->n || !bot_active(&bs->b[t])) return 0;
    out[0] = bs->b[t].p.x; out[1] = bs->b[t].p.y; out[2] = bs->b[t].p.z;
    *crouch = 0.0f;
    return 1;
}

static int has_gun(const Bot *b)
{
    for (int s = 0; s < 2; ++s)
        if (b->inv.weapon[s] && (b->inv.mag[s] || b->inv.count[k_items[b->inv.weapon[s]].ammo])) return 1;
    return 0;
}

/* Take a usable gun in hand. */
static void ready_gun(Bot *b)
{
    Inventory *v = &b->inv;
    if (v->active != INV_NO_SLOT && v->weapon[v->active] &&
        (v->mag[v->active] || v->count[k_items[v->weapon[v->active]].ammo])) return;
    for (int s = 0; s < 2; ++s)
        if (v->weapon[s] && (v->mag[s] || v->count[k_items[v->weapon[s]].ammo])) { v->active = (uint8_t)s; return; }
}

/* Line of sight from the bot's eye to a soldier at feet t (chest height). */
static int los(Bots *bs, const World *w, const Bot *b, const float t[3], float crouch, float *dist)
{
    const float o[3] = { b->p.x, b->p.y + BOT_EYE_Y, b->p.z };
    float d[3] = { t[0] - o[0], t[1] + 1.25f - 0.45f * crouch - o[1], t[2] - o[2] };
    const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    *dist = l;
    if (l < 0.01f) return 1;
    for (int i = 0; i < 3; ++i) d[i] /= l;
    RayHit h;
    bs->rays++;
    return world_raycast(w, o, d, l - 0.4f, MAP_COLL_SHOT, 1, &h) == RAY_HIT_NONE;
}

static int in_view(const Bot *b, const float t[3], float dist)
{
    if (dist < BOT_SEE_ALWAYS_M || b->hurt_t > 0.0f) return 1;
    const float a = b->yaw * 0.017453293f;
    const float fx = sinf(a), fz = -cosf(a), dx = (t[0] - b->p.x) / dist, dz = (t[2] - b->p.z) / dist;
    return fx * dx + fz * dz >= BOT_CONE_COS;
}

/* Keeps or finds a visible enemy (at most 2 rays). Sets b->target / sees / last_seen. */
static void perceive(Bots *bs, Bot *b, const World *w, const BotCtx *ctx)
{
    float tp[3], cr, dist;
    b->sees = 0;
    if (b->target >= 0 && target_pos(bs, ctx, b->target, tp, &cr)) {
        if (los(bs, w, b, tp, cr, &dist) && dist < BOT_SEE_M * 1.2f) {
            b->sees = 1;
            memcpy(b->last_seen, tp, sizeof tp);
            b->seen_age = 0.0f;
            return;
        }
    } else {
        b->target = -1;
    }
    /* the nearest candidate in view: the player or another bot */
    int best = -1;
    float bd = BOT_SEE_M;
    if (target_pos(bs, ctx, BOT_PLAYER, tp, &cr)) {
        const float dx = tp[0] - b->p.x, dz = tp[2] - b->p.z, d = sqrtf(dx * dx + dz * dz);
        if (d < bd && in_view(b, tp, d)) { bd = d; best = BOT_PLAYER; }
    }
    for (int i = 0; i < bs->n; ++i) {
        const Bot *o = &bs->b[i];
        if (o == b || !bot_active(o) || i == b->target) continue;
        const float dx = o->p.x - b->p.x, dz = o->p.z - b->p.z, d2 = dx * dx + dz * dz;
        if (d2 >= bd * bd) continue;
        const float tq[3] = { o->p.x, o->p.y, o->p.z };
        if (!in_view(b, tq, sqrtf(d2))) continue;
        bd = sqrtf(d2);
        best = i;
    }
    if (best < 0 || !target_pos(bs, ctx, best, tp, &cr)) return;
    if (!los(bs, w, b, tp, cr, &dist)) return;
    b->target = best;
    b->sees = 1;
    memcpy(b->last_seen, tp, sizeof tp);
    b->seen_age = 0.0f;
}

static void record_shot(Bots *bs, const float from[3], const float to[3], const RayHit *hit, int surface, int weapon, int first)
{
    BotShot *e = &bs->shots[bs->shot_count % BOT_SHOTS];
    e->weapon = (uint8_t)weapon;
    e->first = (uint8_t)first;
    memcpy(e->from, from, sizeof e->from);
    memcpy(e->to, to, sizeof e->to);
    e->hit = hit != NULL;
    if (hit) memcpy(e->normal, hit->normal, sizeof e->normal);
    e->surface = (uint8_t)surface;
    bs->shot_count++;
}

static void bot_damage_player(Bots *bs, const Bot *b, const BotCtx *ctx, float dmg, int zone)
{
    if (ctx->god || !ctx->player_health) return;
    const float bearing = atan2f(b->p.x - ctx->player[0], -(b->p.z - ctx->player[2])) * 57.29578f;
    damage_take(ctx->player_health, ctx->player_inv, dmg, zone, bearing);
    if (ctx->player_health->hp <= 0.0f && bs->player_killed_by < 0) bs->player_killed_by = (int)(b - bs->b);
}

/* One shot (all pellets) at the current target. */
static void fire(Bots *bs, Bot *b, GameState *g, const World *w, const BotCtx *ctx, const float tp[3], float crouch,
                 int moving)
{
    Inventory *v = &b->inv;
    const int wi = item_weapon_index(v->weapon[v->active]);
    const WeaponDef *d = &k_weapons[wi];
    v->mag[v->active]--;
    const float o[3] = { b->p.x, b->p.y + BOT_EYE_Y, b->p.z };
    const float aim[3] = { tp[0] - o[0], tp[1] + 1.2f - 0.45f * crouch - o[1], tp[2] - o[2] };
    const float dist = sqrtf(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
    const float f[3] = { aim[0] / dist, aim[1] / dist, aim[2] / dist };
    float rt[3] = { -f[2], 0.0f, f[0] };
    const float rl = sqrtf(rt[0] * rt[0] + rt[2] * rt[2]);
    if (rl > 1e-4f) { rt[0] /= rl; rt[2] /= rl; } else { rt[0] = 1.0f; }
    const float up[3] = { f[1] * rt[2] - f[2] * rt[1], f[2] * rt[0] - f[0] * rt[2], f[0] * rt[1] - f[1] * rt[0] };
    float sp_deg = (dist > BOT_ADS_M ? d->spread_aim : d->spread_hip) * BOT_SPREAD_MUL;
    if (sp_deg < BOT_MIN_SPREAD_DEG) sp_deg = BOT_MIN_SPREAD_DEG;          /* user: bots killed too fast (snipers) */
    const float spread = (sp_deg * (moving ? 1.5f : 1.0f) + BOT_AIM_ERR_DEG) * 0.017453293f;
    const float mz[3] = { o[0] + f[0] * 0.6f + rt[0] * 0.2f, o[1] - 0.2f, o[2] + f[2] * 0.6f + rt[2] * 0.2f };
    for (int k = 0; k < d->pellets; ++k) {
        const float rr = spread * sqrtf(frand(bs)), an = 6.2831853f * frand(bs);
        const float ox = tanf(rr) * cosf(an), oy = tanf(rr) * sinf(an);
        float dir[3] = { f[0] + rt[0] * ox + up[0] * oy, f[1] + rt[1] * ox + up[1] * oy, f[2] + rt[2] * ox + up[2] * oy };
        const float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        for (int i = 0; i < 3; ++i) dir[i] /= l;
        RayHit h;
        const int kind = world_raycast(w, o, dir, SHOT_RANGE_M, MAP_COLL_SHOT, 1, &h);
        const float wall_t = kind != RAY_HIT_NONE ? h.t : SHOT_RANGE_M;
        float t;
        int zone;
        float to[3];
        if (soldier_ray(o, dir, tp, crouch, wall_t, &t, &zone)) {
            const float dmg = damage_base(wi, t, zone) * BOT_DMG_MULT;
            if (b->target == BOT_PLAYER) bot_damage_player(bs, b, ctx, dmg, zone);
            else bots_hit(bs, b->target, g, dmg, zone, (int)(b - bs->b), o);
            for (int i = 0; i < 3; ++i) to[i] = o[i] + dir[i] * t;
            if (k < 2) record_shot(bs, mz, to, NULL, b->target == BOT_PLAYER ? IMPACT_NONE : IMPACT_CLOTH, wi, k == 0);
        } else {
            for (int i = 0; i < 3; ++i) to[i] = o[i] + dir[i] * wall_t;
            if (k < 2) record_shot(bs, mz, to, kind ? &h : NULL, kind ? impact_surface(w, &h) : IMPACT_NONE, wi, k == 0);
        }
    }
    bots_noise(bs, o, (int)(b - bs->b));
}

/* ATTACK, every step: face the enemy, react, shoot in bursts, strafe, reload, close in. */
static void attack_step(Bots *bs, Bot *b, GameState *g, const World *w, const BotCtx *ctx, float dt)
{
    float tp[3], cr;
    GameInput in;
    memset(&in, 0, sizeof in);
    if (!target_pos(bs, ctx, b->target, tp, &cr)) { b->sees = 0; player_step(&b->p, w, &in, dt, b->yaw); return; }
    if (!b->sees) memcpy(tp, b->last_seen, sizeof tp);
    const float dx = tp[0] - b->p.x, dz = tp[2] - b->p.z, dist = sqrtf(dx * dx + dz * dz);
    float dy = atan2f(dx, -dz) * 57.29578f - b->yaw;
    while (dy > 180.0f) dy -= 360.0f;
    while (dy < -180.0f) dy += 360.0f;
    const float turn = BOT_AIM_TURN_DPS * dt;
    b->yaw += dy > turn ? turn : (dy < -turn ? -turn : dy);
    ready_gun(b);
    Inventory *v = &b->inv;
    const int s = v->active;
    const int have = s != INV_NO_SLOT && v->weapon[s];
    const WeaponDef *d = have ? &k_weapons[item_weapon_index(v->weapon[s])] : NULL;
    if (b->react_t > 0.0f) b->react_t -= dt;
    if (b->shot_cd > 0.0f) b->shot_cd -= dt;
    if (b->reload_t > 0.0f) {                              /* reloading */
        b->reload_t -= dt;
        if (b->reload_t <= 0.0f && have) {
            const int ammo = k_items[v->weapon[s]].ammo;
            int n = d->mag - v->mag[s];
            if (n > v->count[ammo]) n = v->count[ammo];
            v->mag[s] = (uint8_t)(v->mag[s] + n);
            v->count[ammo] = (uint16_t)(v->count[ammo] - n);
        }
    } else if (have && !v->mag[s] && v->count[k_items[v->weapon[s]].ammo]) {
        b->reload_t = d->reload_s;
    }
    int firing = 0;
    if (have && b->sees && b->duel_with < 0 && b->react_t <= 0.0f && b->reload_t <= 0.0f && v->mag[s] && fabsf(dy) < 8.0f &&
        dist < d->range_zero * 1.1f) {
        if (b->pause_t > 0.0f) {
            b->pause_t -= dt;
        } else {
            if (!b->burst_left) {
                b->burst_left = (uint8_t)(d->mode == WM_AUTO ? 3 + (int)(frand(bs) * 4.0f)
                                                               : (d->mode == WM_PUMP ? 1 : 1 + (int)(frand(bs) * 3.0f)));
            }
            firing = 1;
            if (b->shot_cd <= 0.0f) {
                fire(bs, b, g, w, ctx, tp, cr, 0);
                b->shot_cd = 60.0f / d->rpm + (d->mode == WM_AUTO ? 0.0f : BOT_SEMI_EXTRA_S);
                if (--b->burst_left == 0) {
                    b->pause_t = BOT_PAUSE_MIN_S + frand(bs) * (BOT_PAUSE_MAX_S - BOT_PAUSE_MIN_S);
                    if (frand(bs) < 0.35f) b->strafe_dir = -b->strafe_dir;
                }
            }
        }
    }
    if (!firing) {                                         /* between bursts: strafe, close in if far */
        in.move_x = b->strafe_dir * 0.8f;
        const float close = bs->hunt == (int)(b - bs->b) ? BOT_HUNT_CLOSE_M : (d ? d->range_full * BOT_CLOSE_IN : 30.0f);
        if (!b->sees || dist > close) in.move_y = -1.0f;   /* the hunter comes right in */
        else if (dist < 6.0f) in.move_y = 0.6f;
    }
    player_step(&b->p, w, &in, dt, b->yaw);
    if (b->p.blocked && !firing) b->strafe_dir = -b->strafe_dir;
}

void bots_noise(Bots *bs, const float pos[3], int source)
{
    for (int i = 0; i < bs->n; ++i) {
        Bot *b = &bs->b[i];
        if (i == source || !bot_active(b) || b->state == BS_ATTACK || b->state == BS_FLEE) continue;
        if (!has_gun(b)) continue;                         /* unarmed: keep looting, do not walk into a fight */
        const float dx = pos[0] - b->p.x, dz = pos[2] - b->p.z;
        if (dx * dx + dz * dz > BOT_HEAR_M * BOT_HEAR_M || dx * dx + dz * dz < 1.0f) continue;
        if (b->state == BS_INVEST && b->state_t < 3.0f) continue;   /* already on its way */
        b->alert[0] = pos[0] + (frand(bs) - 0.5f) * 16.0f;
        b->alert[1] = pos[1];
        b->alert[2] = pos[2] + (frand(bs) - 0.5f) * 16.0f;
        b->state = BS_INVEST;                              /* entered at its next decision */
        b->state_t = 0.0f;
        b->scanning = 0;
        b->state_len = BOT_INVEST_S + 20.0f;
        release_claim(bs, b);
        set_goal(b, b->alert[0], b->alert[1], b->alert[2]);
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

static void route(Bots *bs, Bot *b);

static void decide(Bots *bs, Bot *b, GameState *g, const World *w, const BotCtx *ctx)
{
    const float *player = ctx->player;
    /* M25: who can I see, should I fight or run? */
    const int64_t p0 = ctx->clock_ns ? ctx->clock_ns() : 0;
    perceive(bs, b, w, ctx);
    if (ctx->clock_ns) bs->perc_ns += ctx->clock_ns() - p0;
    const int armed = has_gun(b), hunting = bs->hunt == (int)(b - bs->b);
    const int low = b->health.hp < BOT_FLEE_HP && !hunting;   /* the hunter never flees */
    if (b->sees) {
        const float sx = b->last_seen[0] - b->p.x, sz = b->last_seen[2] - b->p.z, sd = sqrtf(sx * sx + sz * sz);
        if ((low && b->state != BS_FLEE) || (!armed && sd < BOT_UNARMED_FLEE_M && b->state != BS_FLEE)) {
            enter(bs, b, BS_FLEE, g, w);
            return;
        }
        if (armed && b->state != BS_FLEE && b->state != BS_ATTACK) {
            enter(bs, b, BS_ATTACK, g, w);
            /* M26: two bots far from the player settle it in an abstract duel */
            if (b->target >= 0 && b->target < bs->n && b->duel_with < 0) {
                Bot *o = &bs->b[b->target];
                const float pdx = b->p.x - ctx->player[0], pdz = b->p.z - ctx->player[2];
                const float odx = o->p.x - ctx->player[0], odz = o->p.z - ctx->player[2];
                if (o->duel_with < 0 && pdx * pdx + pdz * pdz > BOT_FAR_M * BOT_FAR_M &&
                    odx * odx + odz * odz > BOT_FAR_M * BOT_FAR_M) {
                    b->duel_with = b->target;
                    o->duel_with = (int)(b - bs->b);
                    b->duel_t = o->duel_t = BOT_DUEL_MIN_S + frand(bs) * (BOT_DUEL_MAX_S - BOT_DUEL_MIN_S);
                    o->target = (int)(b - bs->b);
                    if (o->state != BS_ATTACK) { o->state = BS_ATTACK; o->state_t = 0.0f; o->react_t = 0.5f; }
                }
            }
            return;
        }
    } else if (b->state == BS_ATTACK) {
        enter(bs, b, low ? BS_FLEE : BS_CHASE, g, w);
        return;
    }
    if (b->state == BS_ATTACK && !armed) {                 /* out of ammo: break off */
        enter(bs, b, b->sees ? BS_FLEE : BS_LOOT, g, w);
        return;
    }
    if (b->state == BS_ATTACK) return;
    if ((b->state == BS_INVEST || b->state == BS_CHASE || b->state == BS_FLEE) && b->escalate == 2) {
        b->escalate = 4;                                   /* stuck on the way: take the roads */
        route(bs, b);
    } else if ((b->state == BS_INVEST || b->state == BS_CHASE || b->state == BS_FLEE) && b->escalate == 3) {
        const float px = player[0] - b->p.x, pz = player[2] - b->p.z;
        if (px * px + pz * pz > BOT_TELEPORT_HIDE_M * BOT_TELEPORT_HIDE_M && w->nlanding) {
            /* hidden teleport; the hunter goes to the landing point nearest the player that is still out of view */
            int li = (int)(frand(bs) * (float)w->nlanding) % w->nlanding;
            if (hunting) {
                float bd = 1e30f;
                for (int i = 0; i < w->nlanding; ++i) {
                    const float lx = w->landing[i].x - player[0], lz = w->landing[i].z - player[2], dd = lx * lx + lz * lz;
                    if (dd > BOT_TELEPORT_HIDE_M * BOT_TELEPORT_HIDE_M && dd < bd) { bd = dd; li = i; }
                }
            }
            const MapLanding *L = &w->landing[li];
            b->p.x = b->p.px = L->x; b->p.z = b->p.pz = L->z; b->p.y = b->p.py = L->y;
            b->p.vy = 0.0f; b->p.on_ground = 1;
            bs->teleports++;
            route(bs, b);
        }
        b->stuck_t = 0.0f;
        b->escalate = 0;
        if (!hunting) { enter(bs, b, BS_ROAM, g, w); return; }
    }
    if (b->state == BS_FLEE) {
        const float fx = b->goal[0] - b->p.x, fz = b->goal[2] - b->p.z;
        if (b->state_t > b->state_len || fx * fx + fz * fz < 9.0f) {
            if (!b->sees && !b->health.med) health_use(&b->health, &b->inv);   /* out of sight: heal */
            if (!b->health.med) enter(bs, b, BS_ROAM, g, w);
        }
        return;
    }
    if (hunting && !b->sees && b->health.hp < BOT_HUNT_HEAL_HP && !b->health.med) health_use(&b->health, &b->inv);
    if (b->state == BS_INVEST || b->state == BS_CHASE) {
        const float ix = b->goal[0] - b->p.x, iz = b->goal[2] - b->p.z;
        if (!b->scanning && ix * ix + iz * iz < 16.0f) { b->scanning = 1; b->state_t = 0.0f; b->state_len = BOT_INVEST_S; }
        if (b->state_t > b->state_len) enter(bs, b, has_gun(b) ? BS_ROAM : BS_LOOT, g, w);
        return;
    }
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
    } else if (b->state == BS_ROAM && (dist < 6.0f || (b->state_t > BOT_RELOOT_S && b->path_i >= b->path_len))) {
        /* PLAN 7.3: under-equipped (no gun, no ammo for it, no armour) -> loot again where it is */
        if (!armed || (!b->inv.vest && b->state_t > BOT_RELOOT_S)) { enter(bs, b, BS_LOOT, g, w); return; }
        if (dist < 6.0f) pick_site(bs, b, w);
    }
    if (dist < 4.0f) open_doors(g, w, b);
    /* Stuck: side-step -> new goal -> hidden teleport (one step each). */
    if (b->escalate == 3) {
        const float px = player[0] - b->p.x, pz = player[2] - b->p.z;
        if (px * px + pz * pz > BOT_TELEPORT_HIDE_M * BOT_TELEPORT_HIDE_M && w->nlanding && b->state != BS_ATTACK) {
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
    in.sprint = (uint8_t)(b->state == BS_FLEE && !arrive && fabsf(dy) < 60.0f);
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

/* Long trips follow the roads: plan a road route to the current goal. */
static void route(Bots *bs, Bot *b)
{
    const float dx = b->goal[0] - b->p.x, dz = b->goal[2] - b->p.z;
    b->path_len = b->path_i = 0;
    if (dx * dx + dz * dz < 60.0f * 60.0f) return;
    const int n0 = nav_nearest(&bs->nav, b->p.x, b->p.z), n1 = nav_nearest(&bs->nav, b->goal[0], b->goal[2]);
    b->path_len = (uint8_t)nav_path(&bs->nav, n0, n1, b->path, NAV_PATH_MAX);
}

/* M26: how a bot does in an abstract duel (HP, armour, gun, luck). */
static float duel_strength(Bots *bs, const Bot *b)
{
    const Inventory *v = &b->inv;
    float gun = 0.3f;
    for (int s = 0; s < 2; ++s)
        if (v->weapon[s]) {
            const WeaponDef *d = &k_weapons[item_weapon_index(v->weapon[s])];
            const float dps = d->dmg * (float)d->pellets * d->rpm / 600.0f;
            if (dps / 30.0f > gun) gun = dps / 30.0f;
        }
    const float armour = 1.0f + 0.35f * (float)inv_level(v->vest) + 0.2f * (float)inv_level(v->helmet);
    return (b->health.hp / 100.0f) * armour * (gun > 2.0f ? 2.0f : gun) * (0.6f + 0.8f * frand(bs));
}

static void duel_step(Bots *bs, Bot *b, GameState *g, const BotCtx *ctx, float dt)
{
    if (b->duel_with < 0) return;
    Bot *o = &bs->b[b->duel_with];
    const int me = (int)(b - bs->b);
    const float pdx = b->p.x - ctx->player[0], pdz = b->p.z - ctx->player[2];
    const float odx = o->p.x - ctx->player[0], odz = o->p.z - ctx->player[2];
    if (!bot_active(o) || o->duel_with != me || pdx * pdx + pdz * pdz < BOT_FAR_M * BOT_FAR_M * 0.8f ||
        odx * odx + odz * odz < BOT_FAR_M * BOT_FAR_M * 0.8f) {
        b->duel_with = -1;                                 /* the player came near (or the other left): a real fight */
        if (o->duel_with == me) o->duel_with = -1;
        return;
    }
    if (me > b->duel_with) return;                         /* the lower index decides for both */
    b->duel_t -= dt;
    o->duel_t = b->duel_t;
    if (b->duel_t > 0.0f) return;
    const int win = duel_strength(bs, b) >= duel_strength(bs, o);
    Bot *wb = win ? b : o, *lb = win ? o : b;
    const float from[3] = { wb->p.x, wb->p.y, wb->p.z };
    b->duel_with = o->duel_with = -1;
    wb->health.hp -= BOT_DUEL_COST_MIN + frand(bs) * (BOT_DUEL_COST_MAX - BOT_DUEL_COST_MIN);
    if (wb->health.hp < 5.0f) wb->health.hp = 5.0f;          /* the winner always lives */
    for (int s = 0; s < 2; ++s) {                            /* and spent some ammo */
        if (!wb->inv.weapon[s]) continue;
        const int a = k_items[wb->inv.weapon[s]].ammo;
        wb->inv.count[a] = (uint16_t)(wb->inv.count[a] > 12 ? wb->inv.count[a] - 12 : 0);
    }
    bots_hit(bs, (int)(lb - bs->b), g, 10000.0f, ZONE_TORSO, (int)(wb - bs->b), from);
    bs->duels_done++;
    wb->target = -1;
}

/* M26: hints (bots get told roughly where the player is) and the last bot's HUNT. */
static void director(Bots *bs, GameState *g, const World *w, float match_t, const BotCtx *ctx, float dt)
{
    int alive = 0, last = -1, waiting = 0;
    for (int i = 0; i < bs->n; ++i) {
        if (bot_active(&bs->b[i])) { ++alive; last = i; }
        else if (bs->b[i].state == BS_WAIT) ++waiting;
    }
    if (!ctx->player_alive) return;
    /* HUNT: the last bot; before that (user after milestone 3) one armed bot at a time from BOT_HUNT_START_S,
     * the nearest to the player; the next is sent a while after the hunter dies, sooner as the match goes on. */
    const int final_one = alive == 1 && !waiting;
    int h = -1;
    if (final_one) h = last;
    else {
        if (bs->hunt >= 0 && !bot_active(&bs->b[bs->hunt])) {
            float gap = BOT_HUNT_GAP_S - (match_t - BOT_HUNT_START_S) * ((BOT_HUNT_GAP_S - BOT_HUNT_GAP_MIN_S) / 480.0f);
            if (gap < BOT_HUNT_GAP_MIN_S) gap = BOT_HUNT_GAP_MIN_S;
            bs->next_hunt = match_t + gap;
            bs->hunt = -1;
        }
        if (bs->hunt < 0 && match_t >= bs->next_hunt) {
            float bd = 1e30f;
            for (int i = 0; i < bs->n; ++i) {
                const Bot *c = &bs->b[i];
                if (!bot_active(c) || !has_gun(c)) continue;
                const float dx = c->p.x - ctx->player[0], dz = c->p.z - ctx->player[2], d2 = dx * dx + dz * dz;
                if (d2 < bd) { bd = d2; h = i; }
            }
            if (h < 0) bs->next_hunt = match_t + 5.0f;            /* nobody armed yet: look again soon */
        } else {
            h = bs->hunt;
        }
    }
    if (h >= 0) {
        Bot *b = &bs->b[h];
        if (bs->hunt != h) {
            bs->hunt = h; bs->hunt_t = 0.0f; bs->hunt_loot_t = 0.0f; b->duel_with = -1;
            LOGI("bots: bot %d hunts the player (t %.0f s, %d alive)", h, match_t, alive);
        }
        bs->hunt_t -= dt;
        if (!has_gun(b)) {                                   /* arm up first; a fallback gun after 30 s */
            bs->hunt_loot_t += dt;
            if (bs->hunt_loot_t > BOT_HUNT_LOOT_S) {
                Inventory *v = &b->inv;
                const int s = v->weapon[0] ? (v->weapon[1] ? 0 : 1) : 0;
                v->weapon[s] = ITEM_RIFLE;
                v->mag[s] = k_weapons[ITEM_RIFLE - ITEM_WEAPON_FIRST].mag;
                v->count[ITEM_AMMO_MEDIUM] = (uint16_t)(v->count[ITEM_AMMO_MEDIUM] + 90);
                v->active = (uint8_t)s;
                bs->hunt_guns++;
            } else if (b->state != BS_LOOT) {
                enter(bs, b, BS_LOOT, g, w);
            }
            if (final_one) return;
        }
        if (bs->hunt_t <= 0.0f && b->state != BS_ATTACK) {    /* the exact position, every 3 s */
            bs->hunt_t = BOT_HUNT_PERIOD_S;
            const float mx = ctx->player[0] - b->goal[0], mz = ctx->player[2] - b->goal[2];
            const int fresh = b->state != BS_INVEST || mx * mx + mz * mz > 15.0f * 15.0f;
            memcpy(b->alert, ctx->player, sizeof b->alert);
            b->state = BS_INVEST;
            b->state_t = 0.0f;
            b->scanning = 0;
            b->state_len = BOT_INVEST_S + 20.0f;
            b->target = BOT_PLAYER;
            release_claim(bs, b);
            if (fresh) {                                     /* re-plan only when the player has moved on */
                const uint8_t esc = b->escalate;
                const float st = b->stuck_t;
                set_goal(b, ctx->player[0], ctx->player[1], ctx->player[2]);
                route(bs, b);
                b->escalate = esc;
                b->stuck_t = st;
            }
        }
        if (final_one) return;
    }
    /* hints */
    if (match_t < bs->next_hint) return;
    const int k = 2 + (int)(match_t / 120.0f);
    bs->next_hint = match_t + (alive + waiting <= 3 ? BOT_HINT_LATE_S
                                                    : BOT_HINT_PERIOD_S + (frand(bs) * 2.0f - 1.0f) * BOT_HINT_JITTER_S);
    for (int n = 0, tries = 0; n < k && tries < bs->n * 2; ++tries) {
        Bot *b = &bs->b[(int)(frand(bs) * (float)bs->n) % bs->n];
        if (!bot_active(b) || !has_gun(b) || b->state == BS_ATTACK || b->state == BS_FLEE || b->state == BS_INVEST) continue;
        const float a = frand(bs) * 6.2831853f, rr = BOT_HINT_MIN_M + frand(bs) * (BOT_HINT_MAX_M - BOT_HINT_MIN_M);
        b->alert[0] = ctx->player[0] + cosf(a) * rr;
        b->alert[1] = ctx->player[1];
        b->alert[2] = ctx->player[2] + sinf(a) * rr;
        b->state = BS_INVEST;
        b->state_t = 0.0f;
        b->scanning = 0;
        b->state_len = BOT_INVEST_S + 40.0f;
        release_claim(bs, b);
        set_goal(b, b->alert[0], b->alert[1], b->alert[2]);
        route(bs, b);                                        /* long way: along the roads */
        ++n;
        bs->hints_sent++;
    }
}

void bots_step(Bots *bs, GameState *g, const World *w, float match_t, float dt, const BotCtx *ctx)
{
    const float *player = ctx->player;
    bs->frame++;
    director(bs, g, w, match_t, ctx, dt);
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
        if (b->hurt_t > 0.0f) b->hurt_t -= dt;
        b->seen_age += dt;
        const uint32_t per = b->state == BS_ATTACK ? 6u : period;   /* fights always decide at 10 Hz */
        if (!bs->hold && (bs->frame + b->tick) % per == 0) decide(bs, b, g, w, ctx);
        duel_step(bs, b, g, ctx, dt);
        if (!bot_active(b)) continue;
        /* M26 AI LOD: far from the player, move every other step with twice the time */
        const int lod_skip = !near && b->state != BS_ATTACK && ((bs->frame + b->tick) & 1u);
        const float mdt = !near && b->state != BS_ATTACK ? dt * 2.0f : dt;
        if (!bs->hold && !lod_skip) {
            if (b->state == BS_ATTACK) attack_step(bs, b, g, w, ctx, dt);
            else if (b->state == BS_INVEST || b->state == BS_CHASE) {
                if (b->scanning) {                             /* look round */
                    GameInput in;
                    memset(&in, 0, sizeof in);
                    b->yaw += BOT_SCAN_DPS * mdt;
                    player_step(&b->p, w, &in, mdt, b->yaw);
                } else {
                    move(bs, b, g, w, mdt);
                }
            } else if (bot_active(b)) move(bs, b, g, w, mdt);
        }
        if (bs->hold) { b->p.px = b->p.x; b->p.py = b->p.y; b->p.pz = b->p.z; }
        health_step(&b->health, &b->inv, dt);
        AnimInput ai;
        memset(&ai, 0, sizeof ai);
        ai.vx = (b->p.x - b->p.px) / dt;
        ai.vz = (b->p.z - b->p.pz) / dt;
        ai.vy = b->p.vy;
        ai.on_ground = b->p.on_ground;
        ai.view_yaw = b->yaw;
        ai.aim = (uint8_t)(b->state == BS_ATTACK);
        ai.heal = (uint8_t)(b->health.med == ITEM_BANDAGE ? ANIM_HEAL_BANDAGE : b->health.med == ITEM_FIRSTAID ? ANIM_HEAL_FIRSTAID
                            : b->health.med == ITEM_HEALTHSHOT ? ANIM_HEAL_SHOT : b->health.med == ITEM_ELECTROLYTE ? ANIM_HEAL_DRINK : ANIM_HEAL_NONE);
        ai.face_view = (uint8_t)(b->state == BS_ATTACK || b->scanning);
        anim_step(&b->anim, &ai, dt);
    }
}

int bots_hit(Bots *bs, int i, GameState *g, float dmg, int zone, int attacker, const float from[3])
{
    Bot *b = &bs->b[i];
    if (!bot_active(b)) return 0;
    damage_take(&b->health, &b->inv, dmg, zone, -1000.0f);
    if (b->health.hp > 0.0f) {                             /* turn on the attacker */
        b->hurt_t = BOT_HURT_ALERT_S;
        memcpy(b->alert, from, sizeof b->alert);
        if (!has_gun(b) && b->state != BS_FLEE) {           /* nothing to fight with: run */
            b->target = attacker;
            memcpy(b->last_seen, from, sizeof b->last_seen);
            enter(bs, b, BS_FLEE, g, NULL);
            return 0;
        }
        if (b->state != BS_ATTACK && b->state != BS_FLEE) {
            b->target = attacker;
            memcpy(b->last_seen, from, sizeof b->last_seen);
            b->state = BS_INVEST;
            b->state_t = 0.0f;
            b->scanning = 0;
            b->state_len = BOT_INVEST_S + 20.0f;
            release_claim(bs, b);
            set_goal(b, from[0], from[1], from[2]);
        }
        return 0;
    }
    if (attacker == BOT_PLAYER) bs->kills_by_player++;
    else bs->kills_by_bots++;
    /* Death: everything it carried drops where it fell. */
    const float pos[3] = { b->p.x, b->p.y, b->p.z };
    const int crate = loot_crate_new(&g->loot, pos, b->yaw);       /* user after milestone 3: a death crate */
    g->loot.drop_crate = (uint8_t)(crate + 1);
    for (int s = 0; s < 2; ++s) inv_drop_weapon(&b->inv, &g->loot, s, pos, b->yaw + 60.0f * (float)s);
    inv_drop_gear(&b->inv, &g->loot, IK_HELMET, pos, b->yaw);
    inv_drop_gear(&b->inv, &g->loot, IK_VEST, pos, b->yaw + 120.0f);
    for (int it = 1; it < ITEM_COUNT; ++it) if (b->inv.count[it]) inv_drop_stack(&b->inv, &g->loot, it, pos, b->yaw + 30.0f * (float)it);
    inv_drop_gear(&b->inv, &g->loot, IK_PACK, pos, b->yaw + 200.0f);
    g->loot.drop_crate = 0;
    release_claim(bs, b);
    b->state = BS_DEAD;
    b->dead_t = 0.0f;
    return 1;
}
