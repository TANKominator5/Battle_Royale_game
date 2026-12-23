/* Survive Royale baker - stage 11: colliders + collision grid (PLAN.md 6.1).
 * Pines: trunk cylinder (radius = trunk half-width + 5 cm, ground to the top,
 * so a shot through the middle of a pine hits the trunk); blocks movement and
 * shots. Rocks: cylinder of 0.85 x radius; blocks shots, and movement only if
 * taller than 0.45 m (small rocks are stepped over). Houses / walls / bunkers
 * append boxes in M13-M14. Grid: 32 x 32 cells of 31.25 m, each collider
 * listed in every cell its xz bounds touch. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

static int16_t cq(double v)
{
    v *= MAP_COLL_UNITS;
    v = v < 0.0 ? v - 0.5 : v + 0.5;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)v;
}

static void put_collider(Bytes *b, double x0, double y0, double z0, double x1, double y1, double z1,
                         uint8_t type, uint8_t flags, uint16_t owner)
{
    uint8_t *e = bytes_grow(b, MAP_COLLIDER_SIZE);
    le_wr16(e + MCL_MINX, (uint16_t)cq(x0)); le_wr16(e + MCL_MINY, (uint16_t)cq(y0)); le_wr16(e + MCL_MINZ, (uint16_t)cq(z0));
    le_wr16(e + MCL_MAXX, (uint16_t)cq(x1)); le_wr16(e + MCL_MAXY, (uint16_t)cq(y1)); le_wr16(e + MCL_MAXZ, (uint16_t)cq(z1));
    e[MCL_TYPE] = type;
    e[MCL_FLAGS] = flags;
    le_wr16(e + MCL_OWNER, owner);
}

/* Centre and radius are quantised once, so the x and z extents are exactly equal. */
static void put_cylinder(Bytes *b, double x, double z, double r, double y0, double y1, uint8_t flags)
{
    const int16_t cx = cq(x), cz = cq(z);
    int16_t rr = cq(r);
    if (rr < 1) rr = 1;
    uint8_t *e = bytes_grow(b, MAP_COLLIDER_SIZE);
    le_wr16(e + MCL_MINX, (uint16_t)(int16_t)(cx - rr)); le_wr16(e + MCL_MINY, (uint16_t)cq(y0));
    le_wr16(e + MCL_MINZ, (uint16_t)(int16_t)(cz - rr));
    le_wr16(e + MCL_MAXX, (uint16_t)(int16_t)(cx + rr)); le_wr16(e + MCL_MAXY, (uint16_t)cq(y1));
    le_wr16(e + MCL_MAXZ, (uint16_t)(int16_t)(cz + rr));
    e[MCL_TYPE] = MAP_COLL_CYL;
    e[MCL_FLAGS] = flags;
    le_wr16(e + MCL_OWNER, MAP_COLL_OWNER_NONE);
}

static int cell_of(double v)
{
    int c = (int)(v / MAP_GRID_CELL_M);
    return c < 0 ? 0 : (c >= (int)MAP_GRID_COUNT ? (int)MAP_GRID_COUNT - 1 : c);
}

void colliders_build(const Map *m, Bytes *coll, uint32_t *ncoll, Bytes *grid, uint32_t *nidx, MapStats *s,
                     DoorRec *doors, int *ndoors)
{
    for (int i = 0; i < m->ntrees; ++i) {
        const Tree *t = &m->trees[i];
        put_cylinder(coll, t->x, t->z, 0.035 * t->h + 0.05, t->y - 0.3, t->y + t->h, MAP_COLL_MOVE | MAP_COLL_SHOT);
    }
    for (int i = 0; i < m->nrocks; ++i) {
        const Rock *r = &m->rocks[i];
        put_cylinder(coll, r->x, r->z, 0.85 * r->r, r->y - 0.25, r->y + r->h,
                     (uint8_t)(MAP_COLL_SHOT | (r->h >= 0.45 ? MAP_COLL_MOVE : 0)));
    }
    /* Buildings: walls around real gaps, partitions, upper floors, stairs, roofs, door blockers. */
    building_colliders(m, coll, doors, ndoors);
    bridge_colliders(m, coll);                                  /* design maps */
    for (int i = 0; i < m->ndecos; ++i) {
        const Deco *d = &m->decos[i];
        if (!d->flags) continue;
        if (d->shape == DECO_CYL) {
            /* a cone or heap blocks at its mean radius; a column at its full radius */
            const double r = d->r1 < 0.6 * d->r0 ? 0.5 * (d->r0 + d->r1) : (d->r0 > d->r1 ? d->r0 : d->r1);
            put_cylinder(coll, d->x0, d->z0, r, d->y0, d->y1, d->flags);
        } else if (d->shape == DECO_OBOX) {
            double tx = d->x1 - d->x0, tz = d->z1 - d->z0;
            const double l = sqrt(tx * tx + tz * tz);
            tx = l > 1e-6 ? tx / l : 1.0; tz = l > 1e-6 ? tz / l : 0.0;
            const double px = fabs(tz) * d->r0, pz = fabs(tx) * d->r0;
            const double ax = d->x0 < d->x1 ? d->x0 : d->x1, bx = d->x0 < d->x1 ? d->x1 : d->x0;
            const double az = d->z0 < d->z1 ? d->z0 : d->z1, bz = d->z0 < d->z1 ? d->z1 : d->z0;
            put_collider(coll, ax - px, d->y0, az - pz, bx + px, d->y1, bz + pz, MAP_COLL_BOX, d->flags, MAP_COLL_OWNER_NONE);
        } else if (d->shape == DECO_WEDGE && (d->flags & MAP_COLL_FLOOR)) {
            /* walkable slope: nested boxes rising in steps of at most 0.28 m from the low edge to the high edge */
            const int dir = d->nseg & 3, ax = dir & 1;
            const double rise = d->y1 - d->y0, L = ax ? d->x1 - d->x0 : d->z1 - d->z0;
            int n = (int)(rise / 0.28 + 0.999);
            if (n < 1) n = 1;
            for (int q = 0; q < n; ++q) {
                const double t = L * q / n, y = d->y0 + rise * (q + 1) / n;
                double x0 = d->x0, x1 = d->x1, z0 = d->z0, z1 = d->z1;
                if (dir == 0) z1 = d->z1 - t; else if (dir == 2) z0 = d->z0 + t; else if (dir == 1) x0 = d->x0 + t; else x1 = d->x1 - t;
                put_collider(coll, x0, d->y0 - 0.3, z0, x1, y, z1, MAP_COLL_BOX, d->flags, MAP_COLL_OWNER_NONE);
            }
        } else if (d->shape == DECO_WEDGE) {
            put_collider(coll, d->x0, d->y0, d->z0, d->x1, 0.5 * (d->y0 + d->y1), d->z1, MAP_COLL_BOX, d->flags, MAP_COLL_OWNER_NONE);
        } else if (d->shape == DECO_BEAM) {
            /* Wheels run horizontally along their axle. Two overlapping boxes
             * follow the tyre flats without filling the space between wheels. */
            if (d->finish != FINISH_WHEEL) continue;
            const double dx = d->x1-d->x0, dz = d->z1-d->z0, len = sqrt(dx*dx+dz*dz);
            const double x = (d->x0+d->x1)*0.5, z = (d->z0+d->z1)*0.5;
            const double r = d->r0*cos(3.14159265358979/8);
            for (int k = 0; k < 2; ++k) {
                const double w = k ? r*0.62 : r, h = k ? r : r*0.62;
                const double hx = fabs(dx)*0.5 + w*fabs(dz)/len;
                const double hz = fabs(dz)*0.5 + w*fabs(dx)/len;
                put_collider(coll,x-hx,d->y0-h,z-hz,x+hx,d->y0+h,z+hz,MAP_COLL_BOX,d->flags,MAP_COLL_OWNER_NONE);
            }
        } else if (d->shape == DECO_STAIR) {
            int ax;
            double t0, sg, L, u0, u1;
            stair_frame(d, &ax, &t0, &sg, &L, &u0, &u1);
            const int n = d->nseg ? d->nseg : 1;
            for (int q = 0; q < n; ++q) {                      /* one walkable box per step */
                double xa, za, xb, zb;
                stair_pt(ax, t0, sg, L * q / n, u0, &xa, &za);
                stair_pt(ax, t0, sg, L * (q + 1) / n, u1, &xb, &zb);
                put_collider(coll, xa < xb ? xa : xb, d->y0 - 0.3, za < zb ? za : zb, xa < xb ? xb : xa,
                             d->y0 + (d->y1 - d->y0) * (q + 1) / n, za < zb ? zb : za, MAP_COLL_BOX, d->flags, MAP_COLL_OWNER_NONE);
            }
        } else {                                                   /* boxes (and collider-only boxes): sorted bounds */
            double r[4];
            deco_aabb(d, r);
            if (d->shape == DECO_HIDDEN && d->r0 > 0.0) {          /* a hidden oriented box: its bounding box */
                Deco t = *d;
                t.shape = DECO_OBOX;
                deco_aabb(&t, r);
            }
            put_collider(coll, r[0], d->y0, r[1], r[2], d->y1, r[3], MAP_COLL_BOX, d->flags, MAP_COLL_OWNER_NONE);
        }
    }
    *ncoll = coll->size / MAP_COLLIDER_SIZE;
    if (*ncoll > MAP_MAX_COLLIDERS) { fprintf(stderr, "too many colliders: %u\n", *ncoll); exit(10); }

    /* Two passes: count per cell, then fill. */
    static uint32_t count[MAP_GRID_COUNT * MAP_GRID_COUNT], first[MAP_GRID_COUNT * MAP_GRID_COUNT];
    memset(count, 0, sizeof count);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            uint32_t acc = 0;
            for (uint32_t c = 0; c < MAP_GRID_COUNT * MAP_GRID_COUNT; ++c) { first[c] = acc; acc += count[c]; count[c] = 0; }
            *nidx = acc;
            if (acc > MAP_MAX_GRID_INDICES) { fprintf(stderr, "too many grid indices: %u\n", acc); exit(10); }
            uint8_t *hdr = bytes_grow(grid, MAP_GRID_HEADER_SIZE + acc * 2u);
            for (uint32_t c = 0; c < MAP_GRID_COUNT * MAP_GRID_COUNT; ++c) {
                le_wr16(hdr + c * 4u, (uint16_t)first[c]);
                le_wr16(hdr + c * 4u + 2u, 0);
            }
        }
        for (uint32_t i = 0; i < *ncoll; ++i) {
            const uint8_t *e = coll->p + i * MAP_COLLIDER_SIZE;
            const double x0 = (int16_t)le_rd16(e + MCL_MINX) / MAP_COLL_UNITS, x1 = (int16_t)le_rd16(e + MCL_MAXX) / MAP_COLL_UNITS;
            const double z0 = (int16_t)le_rd16(e + MCL_MINZ) / MAP_COLL_UNITS, z1 = (int16_t)le_rd16(e + MCL_MAXZ) / MAP_COLL_UNITS;
            for (int cz = cell_of(z0); cz <= cell_of(z1); ++cz)
                for (int cx = cell_of(x0); cx <= cell_of(x1); ++cx) {
                    const uint32_t c = (uint32_t)cz * MAP_GRID_COUNT + (uint32_t)cx;
                    if (pass == 1) le_wr16(grid->p + MAP_GRID_HEADER_SIZE + (first[c] + count[c]) * 2u, (uint16_t)i);
                    count[c]++;
                }
        }
    }
    uint32_t cmax = 0;
    for (uint32_t c = 0; c < MAP_GRID_COUNT * MAP_GRID_COUNT; ++c) {
        le_wr16(grid->p + c * 4u + 2u, (uint16_t)count[c]);
        if (count[c] > cmax) cmax = count[c];
    }
    s->colliders = *ncoll;
    s->grid_indices = *nidx;
    s->grid_cell_max = cmax;
}

/* Bridge decks as walkable slabs: axis-aligned pieces 1.5 m long along the deck
 * (a diagonal deck is covered by a staircase of boxes slightly wider than it). */
void bridge_colliders(const Map *m, Bytes *coll)
{
    for (int i = 0; i < m->nbridges; ++i) {
        const Bridge *b = &m->bridges[i];
        double tx = b->x1 - b->x0, tz = b->z1 - b->z0;
        const double l = sqrt(tx * tx + tz * tz);
        if (l < 1e-6) continue;
        tx /= l; tz /= l;
        const double ext = b->foot ? 0.5 : 2.0, total = l + 2.0 * ext;
        const double px = -tz * (b->half_w - 0.2), pz = tx * (b->half_w - 0.2);
        const double thick = b->foot ? 0.25 : 0.6, top = b->y - (b->foot ? 0.0 : 0.02);
        const int pieces = (int)(total / 1.5) + 1;
        for (int k = 0; k < pieces; ++k) {
            const double s0 = -ext + total * k / pieces, s1 = -ext + total * (k + 1) / pieces;
            const double ax = b->x0 + tx * s0, az = b->z0 + tz * s0, bx = b->x0 + tx * s1, bz = b->z0 + tz * s1;
            double x0 = ax + px, x1 = x0, z0 = az + pz, z1 = z0;
            const double cxs[3] = { ax - px, bx + px, bx - px }, czs[3] = { az - pz, bz + pz, bz - pz };
            for (int c = 0; c < 3; ++c) {
                if (cxs[c] < x0) x0 = cxs[c];
                if (cxs[c] > x1) x1 = cxs[c];
                if (czs[c] < z0) z0 = czs[c];
                if (czs[c] > z1) z1 = czs[c];
            }
            put_collider(coll, x0, top - thick, z0, x1, top, z1, MAP_COLL_BOX,
                         MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_FLOOR, MAP_COLL_OWNER_NONE);
        }
        /* Rails: thin walls along both edges. Pieces short enough that a diagonal
         * rail's boxes reach at most 0.25 m onto the deck (one box when axis-aligned). */
        const double rt = b->foot ? 0.08 : 0.15, rh = b->foot ? 0.95 : 1.0;
        const double sn = fabs(tx) < fabs(tz) ? fabs(tx) : fabs(tz);
        double plen = sn > 1e-3 ? 0.25 / sn : total;
        if (plen < 0.5) plen = 0.5;
        const int rp = (int)(total / plen) + 1;
        const double qx = -tz * (b->half_w - rt), qz = tx * (b->half_w - rt);
        for (int side = -1; side <= 1; side += 2)
            for (int k = 0; k < rp; ++k) {
                const double s0 = -ext + total * k / rp, s1 = -ext + total * (k + 1) / rp;
                const double ax = b->x0 + tx * s0 + qx * side, az = b->z0 + tz * s0 + qz * side;
                const double bx = b->x0 + tx * s1 + qx * side, bz = b->z0 + tz * s1 + qz * side;
                const double x0 = (ax < bx ? ax : bx) - rt, x1 = (ax > bx ? ax : bx) + rt;
                const double z0 = (az < bz ? az : bz) - rt, z1 = (az > bz ? az : bz) + rt;
                put_collider(coll, x0, top, z0, x1, top + rh, z1, MAP_COLL_BOX, MAP_COLL_MOVE, MAP_COLL_OWNER_NONE);
            }
    }
}

