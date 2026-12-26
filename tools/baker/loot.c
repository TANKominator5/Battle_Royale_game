/* Survive Royale baker - stage 12: loot points (M16, PLAN.md 6.1 / Q5).
 * Positions, a quality tier (1..3) and a category hint are baked; the game
 * rolls the concrete item per match. Own stream FEAT_LOOT.
 *   indoor:   1 per building floor (+1 in bunkers and big houses), on the
 *             floor, clear of walls, stairs and door swings;
 *   compound: points in the walled yard (tier 3);
 *   outdoor:  around farms and beside roads (tier 1).
 * Every point is tested against the baked MOVE colliders (a 0.3 m disc from
 * the floor to 1.2 m) and must lie above the water. */
#include <math.h>
#include <string.h>

#include "baker.h"

#define LOOT_R          0.30       /* clearance radius around an item */
#define LOOT_DOOR_R     1.10       /* keep door swings free */
#define LOOT_SPACING    1.6
#define YARD_POINTS     10
#define OUTDOOR_POINTS  24

typedef struct CBox { double x0, y0, z0, x1, y1, z1; int cyl, flags; } CBox;
static CBox s_box[MAP_MAX_COLLIDERS];
static int s_nbox;

static void load_colliders(const Bytes *coll, uint32_t n)
{
    s_nbox = 0;
    for (uint32_t i = 0; i < n && i < MAP_MAX_COLLIDERS; ++i) {
        const uint8_t *e = coll->p + i * MAP_COLLIDER_SIZE;
        CBox *b = &s_box[s_nbox++];
        b->x0 = (int16_t)le_rd16(e + MCL_MINX) / 16.0; b->y0 = (int16_t)le_rd16(e + MCL_MINY) / 16.0;
        b->z0 = (int16_t)le_rd16(e + MCL_MINZ) / 16.0; b->x1 = (int16_t)le_rd16(e + MCL_MAXX) / 16.0;
        b->y1 = (int16_t)le_rd16(e + MCL_MAXY) / 16.0; b->z1 = (int16_t)le_rd16(e + MCL_MAXZ) / 16.0;
        b->cyl = e[MCL_TYPE] == MAP_COLL_CYL;
        b->flags = e[MCL_FLAGS];
    }
}

/* 1 = the item disc at (x, z) from floor y up to y + 1.2 m touches nothing solid. */
static int clear_at(double x, double y, double z)
{
    for (int i = 0; i < s_nbox; ++i) {
        const CBox *b = &s_box[i];
        if (!(b->flags & MAP_COLL_MOVE)) continue;
        if (b->y1 <= y + 0.05 || b->y0 >= y + 1.2) continue;
        const double r = (b->flags & MAP_COLL_DOOR) ? LOOT_DOOR_R : LOOT_R;
        if (b->cyl) {
            const double cx = 0.5 * (b->x0 + b->x1), cz = 0.5 * (b->z0 + b->z1), rr = 0.5 * (b->x1 - b->x0) + r;
            if ((x - cx) * (x - cx) + (z - cz) * (z - cz) < rr * rr) return 0;
        } else if (x > b->x0 - r && x < b->x1 + r && z > b->z0 - r && z < b->z1 + r) {
            return 0;
        }
    }
    return 1;
}

/* Top of the FLOOR collider under (x, z) near height y_expect, or -1e9. */
static double floor_at(double x, double z, double y_expect)
{
    double best = -1e9;
    for (int i = 0; i < s_nbox; ++i) {
        const CBox *b = &s_box[i];
        if (!(b->flags & MAP_COLL_FLOOR)) continue;
        if (x < b->x0 + 0.2 || x > b->x1 - 0.2 || z < b->z0 + 0.2 || z > b->z1 - 0.2) continue;
        if (fabs(b->y1 - y_expect) < 0.35 && b->y1 > best) best = b->y1;
    }
    return best;
}

static int far_from(const LootPt *pts, int n, double x, double y, double z, double d)
{
    for (int i = 0; i < n; ++i)
        if (fabs(pts[i].y - y) < 1.5 && (pts[i].x - x) * (pts[i].x - x) + (pts[i].z - z) * (pts[i].z - z) < d * d) return 0;
    return 1;
}

static int pick_category(uint64_t *rs)
{
    const double u = rng_unit(rs);
    if (u < 0.40) return MAP_LOOT_CAT_ANY;
    if (u < 0.60) return MAP_LOOT_CAT_WEAPON;
    if (u < 0.75) return MAP_LOOT_CAT_ARMOUR;
    if (u < 0.90) return MAP_LOOT_CAT_MED;
    return MAP_LOOT_CAT_AMMO;
}

/* 13 lighthouse, 14 hangar, 15 warehouse, 16 factory hall, 17 factory office, 18 command tower,
 * 19 / 22 HQ wings, 18 HQ tower, 20 barracks, 21 guard post (milestone 2 landmarks). */
static const int k_house_tier[MAP_HOUSE_TYPES] = { 1, 1, 2, 2, 1, 1, 3, 3, 2, 1, 2, 2, 2,
                                                   2, 3, 2, 2, 2, 3, 3, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1 };

int loot_place(const Map *m, const Bytes *coll, uint32_t ncoll, LootPt *pts, int cap, MapStats *st)
{
    load_colliders(coll, ncoll);
    uint64_t rs = baker_stream_seed(m->seed, FEAT_LOOT);
    int n = 0;

    /* Indoor: candidate grid per floor, tried in a random order (fixed draws per house). */
    for (int hi = 0; hi < m->nhouses && n < cap; ++hi) {
        const House *h = &m->houses[hi];
        const BType *bt = &k_btypes[h->type];
        const uint32_t salt = (uint32_t)rng_next(&rs);
        const double up_draw = rng_unit(&rs), cat_seed = rng_unit(&rs);
        (void)cat_seed;
        for (int fl = 0; fl < bt->storeys && n < cap; ++fl) {
            int want = 1;
            if (fl == 0 && h->type == 6) want = 2;                         /* bunkers */
            if (h->type == 7 && fl == 0) want = 0;                     /* watchtower: loot upstairs */
            const double area = h->w * h->d;
            if (area > 150.0) want = 1 + (int)(area / 140.0);         /* big halls and hotels: more per floor */
            const double fy = fl == 0 ? h->y : floor_at(h->x, h->z, h->y + fl * bt->h);
            /* candidates every 0.8 m inside the walls (sparser in big buildings, so they cover the floor) */
            double cx[96], cz[96];
            int nc = 0;
            double step = 0.8;
            while ((h->w / step) * (h->d / step) > 96.0) step += 0.4;
            for (double lx = -h->w / 2 + 0.75; lx <= h->w / 2 - 0.75 && nc < 96; lx += step)
                for (double lz = -h->d / 2 + 0.75; lz <= h->d / 2 - 0.75 && nc < 96; lz += step) {
                    /* Keep pickups in the salons and out of the stair approaches. */
                    if (h->type == HOUSE_CROWNMERE && fabs(lx) < 7) continue;
                    house_to_world(h, lx, lz, &cx[nc], &cz[nc]);
                    ++nc;
                }
            uint32_t r = salt ^ (uint32_t)(fl * 0x9E3779B9u);
            for (int got = 0, tries = 0; got < want && tries < nc && n < cap; ++tries) {
                r = r * 1664525u + 1013904223u;
                const int k = (int)((r >> 8) % (uint32_t)nc);
                double y = fy;
                if (fl > 0 || h->type == HOUSE_CROWNMERE) y = floor_at(cx[k], cz[k], h->y + fl * bt->h);
                if (y < -1e8) continue;
                if (!clear_at(cx[k], y, cz[k]) || !far_from(pts, n, cx[k], y, cz[k], LOOT_SPACING)) continue;
                LootPt *p = &pts[n++];
                p->x = cx[k]; p->z = cz[k]; p->y = y;
                int tier = k_house_tier[h->type];
                if (up_draw < 0.15 && tier < 3) ++tier;
                if (fl > 0 && tier < 3 && ((r >> 4) & 7) == 0) ++tier;
                if (m->design) {                                     /* milestone 3: the place sets the quality */
                    const int pt = m->sites[h->site].tier;
                    if (pt >= 3) tier = 3;                                    /* Military Base: best */
                    else if (pt == 2) tier = tier < 2 ? 2 : tier;            /* landmarks: good, upper floors may be best */
                    else if (pt == 1) tier = tier > 2 ? 2 : tier;            /* towns: normal */
                    else tier = 1;                                            /* farms: basic */
                }
                p->tier = tier;
                p->cat = pick_category(&rs);
                p->kind = 0;
                ++got;
            }
        }
    }
    st->loot_indoor = n;

    /* Compound yard: tier 3, scattered inside the walls. */
    for (int si = 0; si < m->nsites; ++si) {
        const Site *s = &m->sites[si];
        if (s->type != MAP_SITE_COMPOUND) continue;
        for (int k = 0, got = 0; k < 80 && got < YARD_POINTS && n < cap; ++k) {
            const int rect = m->wall_rect[2] > m->wall_rect[0];
            const double ccx = rect ? 0.5 * (m->wall_rect[0] + m->wall_rect[2]) : s->x, ccz = rect ? 0.5 * (m->wall_rect[1] + m->wall_rect[3]) : s->z;
            const double chx = rect ? 0.5 * (m->wall_rect[2] - m->wall_rect[0]) : COMP_WALL_HALF, chz = rect ? 0.5 * (m->wall_rect[3] - m->wall_rect[1]) : COMP_WALL_HALF;
            const double x = ccx + (rng_unit(&rs) * 2.0 - 1.0) * (chx - 3.0);
            const double z = ccz + (rng_unit(&rs) * 2.0 - 1.0) * (chz - 3.0);
            const double y = hm_bilinear(m, x, z);
            if (!clear_at(x, y, z) || !far_from(pts, n, x, y, z, 5.0)) continue;
            LootPt *p = &pts[n++];
            p->x = x; p->z = z; p->y = y; p->tier = 3; p->cat = pick_category(&rs); p->kind = 1;
            ++got;
        }
    }
    st->loot_compound = n - st->loot_indoor;

    /* Design maps: loot lying round the landmark places with few buildings (ruins, quarry, cliffs), at their quality. */
    if (m->design)
        for (int si = 0; si < m->nsites; ++si) {
            const Site *s = &m->sites[si];
            if (!s->special || s->tier < 2) continue;
            int houses = 0;
            for (int hi = 0; hi < m->nhouses; ++hi) houses += m->houses[hi].site == si;
            const int want = houses >= 6 ? 3 : 10;
            for (int k = 0, got = 0; k < 400 && got < want && n < cap; ++k) {
                const double a = rng_unit(&rs) * 6.2831853, d = rng_unit(&rs), up = rng_unit(&rs);
                const double x = s->x + cos(a) * s->r * 0.85 * sqrt(d), z = s->z + sin(a) * s->r * 0.85 * sqrt(d);
                if (x < 30.0 || z < 30.0 || x > 970.0 || z > 970.0) continue;
                const double y = hm_bilinear(m, x, z);
                if (y < MAP_SEA_LEVEL_M + 0.4 || !reach_ok(x, z)) continue;
                const double gx = hm_bilinear(m, x + 1.0, z) - hm_bilinear(m, x - 1.0, z);
                const double gz = hm_bilinear(m, x, z + 1.0) - hm_bilinear(m, x, z - 1.0);
                if (gx * gx + gz * gz > 0.6 * 0.6) continue;
                if (!clear_at(x, y, z) || !far_from(pts, n, x, y, z, 6.0)) continue;
                LootPt *p = &pts[n++];
                p->x = x; p->z = z; p->y = y; p->tier = (s->tier >= 3 || up < 0.2) ? 3 : 2; p->cat = pick_category(&rs); p->kind = 1;
                ++got;
            }
        }
    st->loot_site = n - st->loot_indoor - st->loot_compound;

    /* Outdoor: around farms and beside roads (tier 1). Fixed draws per candidate. */
    for (int k = 0, got = 0; k < 1500 && got < OUTDOOR_POINTS && n < cap; ++k) {
        const double u = rng_unit(&rs), a = rng_unit(&rs) * 6.2831853, d = rng_unit(&rs);
        const int cat = pick_category(&rs);
        double x, z;
        if (u < 0.5) {                                           /* near a farm */
            int farms[MAP_MAX_SITES], nf = 0;
            for (int si = 0; si < m->nsites; ++si) if (m->sites[si].type == MAP_SITE_FARM) farms[nf++] = si;
            if (!nf) continue;
            const Site *s = &m->sites[farms[(int)(d * 1000.0) % nf]];
            x = s->x + cos(a) * (8.0 + d * 12.0);
            z = s->z + sin(a) * (8.0 + d * 12.0);
        } else {                                                 /* beside a road */
            if (!m->nroads) continue;
            const int pool = m->loot_roads > 0 && m->loot_roads < m->nroads ? m->loot_roads : m->nroads;
            const Road *rd = &m->roads[(int)(d * 997.0) % pool];
            const int i = (int)(u * 2.0 * 0.999 * (double)rd->n) % (rd->n > 0 ? rd->n : 1);
            const double side = cos(a) >= 0.0 ? 1.0 : -1.0;
            const int j = i + 1 < rd->n ? i + 1 : i - 1;
            double tx = rd->x[j] - rd->x[i], tz = rd->z[j] - rd->z[i];
            const double tl = sqrt(tx * tx + tz * tz);
            if (tl < 1e-6) continue;
            tx /= tl; tz /= tl;
            x = rd->x[i] - tz * side * (4.0 + d * 3.0);
            z = rd->z[i] + tx * side * (4.0 + d * 3.0);
        }
        if (x < 30.0 || z < 30.0 || x > 970.0 || z > 970.0) continue;
        const double y = hm_bilinear(m, x, z);
        if (y < MAP_SEA_LEVEL_M + 0.4) continue;
        const double gx = hm_bilinear(m, x + 1.0, z) - hm_bilinear(m, x - 1.0, z);
        const double gz = hm_bilinear(m, x, z + 1.0) - hm_bilinear(m, x, z - 1.0);
        if (gx * gx + gz * gz > 0.6 * 0.6) continue;             /* steeper than ~17 deg */
        if (!clear_at(x, y, z) || !far_from(pts, n, x, y, z, 12.0)) continue;
        LootPt *p = &pts[n++];
        p->x = x; p->z = z; p->y = y; p->tier = 1; p->cat = cat; p->kind = 2;
        ++got;
    }
    st->loot_outdoor = n - st->loot_indoor - st->loot_compound - st->loot_site;

    /* Audit: every point clear of colliders and above water. */
    st->loot_bad = 0;
    for (int i = 0; i < n; ++i) {
        st->loot_t3 += pts[i].tier == 3;
        st->loot_t2 += pts[i].tier == 2;
        st->loot_t1 += pts[i].tier == 1;
        if (!clear_at(pts[i].x, pts[i].y, pts[i].z) || pts[i].y < MAP_SEA_LEVEL_M + 0.2) st->loot_bad++;
    }
    st->loot = n;
    return n;
}
