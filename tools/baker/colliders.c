/* Survive Royale baker - stage 11: colliders + collision grid (PLAN.md 6.1).
 * Pines: trunk cylinder (radius = trunk half-width + 5 cm, ground to the top,
 * so a shot through the middle of a pine hits the trunk); blocks movement and
 * shots. Rocks: cylinder of 0.85 x radius; blocks shots, and movement only if
 * taller than 0.45 m (small rocks are stepped over). Houses / walls / bunkers
 * append boxes in M13-M14. Grid: 32 x 32 cells of 31.25 m, each collider
 * listed in every cell its xz bounds touch. */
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

void colliders_build(const Map *m, Bytes *coll, uint32_t *ncoll, Bytes *grid, uint32_t *nidx, MapStats *s)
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
    /* Houses: wall pieces around the real door / window gaps (MOVE | SHOT | CAMERA);
     * roof as two stacked boxes (SHOT | CAMERA: also the ceiling for the camera). */
    for (int i = 0; i < m->nhouses; ++i) {
        const House *h = &m->houses[i];
        HouseWall w[4];
        house_walls(h, w);
        for (int k = 0; k < 4; ++k) {
            double sol[4][4];
            const int n = wall_solids(&w[k], sol);
            const double tx = (w[k].bx - w[k].ax) / w[k].len, tz = (w[k].bz - w[k].az) / w[k].len;
            for (int j = 0; j < n; ++j) {
                /* local corners: start/end along the wall, outer face and inner face */
                const double lx0 = w[k].ax + tx * sol[j][0], lz0 = w[k].az + tz * sol[j][0];
                const double lx1 = w[k].ax + tx * sol[j][1] - w[k].nx * HOUSE_WALL_T, lz1 = w[k].az + tz * sol[j][1] - w[k].nz * HOUSE_WALL_T;
                double ax, az, bx, bz;
                house_to_world(h, lx0, lz0, &ax, &az);
                house_to_world(h, lx1, lz1, &bx, &bz);
                put_collider(coll, ax < bx ? ax : bx, h->y + sol[j][2], az < bz ? az : bz, ax < bx ? bx : ax,
                             h->y + sol[j][3], az < bz ? bz : az, MAP_COLL_BOX,
                             MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)i);
            }
        }
        double hx, hz;
        house_half(h, 1, &hx, &hz);
        const double rise = HOUSE_RISE * h->d * 0.5;
        put_collider(coll, h->x - hx, h->y + HOUSE_WALL_H, h->z - hz, h->x + hx, h->y + HOUSE_WALL_H + rise * 0.5,
                     h->z + hz, MAP_COLL_BOX, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)i);
        double nhx = hx, nhz = hz;                       /* upper box: half the depth (ridge side) */
        if (h->rot & 1) nhx *= 0.5; else nhz *= 0.5;
        put_collider(coll, h->x - nhx, h->y + HOUSE_WALL_H + rise * 0.5, h->z - nhz, h->x + nhx, h->y + HOUSE_WALL_H + rise,
                     h->z + nhz, MAP_COLL_BOX, MAP_COLL_SHOT | MAP_COLL_CAMERA, (uint16_t)i);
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
