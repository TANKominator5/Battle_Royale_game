/* Survive Royale - loot on the ground (see loot_markers.h). */
#include "render/loot_markers.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "platform/clock.h"
#include "render/fog.h"
#include "platform/log.h"
#include "weapon_shapes.h"

#define BOXES_PER_ITEM  WEAPON_SHAPE_BOXES   /* weapons: up to 8 boxes; other items 1-2 */
#define VERTS_PER_BOX   24
#define IDX_PER_BOX     36

/* Box in item space (x along the item, z across, y up; resting on y = 0):
 * half extents, centre offset, colour. */
typedef struct LBox { float hx, hy, hz, ox, oy, oz; uint8_t r, g, b; } LBox;
typedef struct LShape { int n; LBox b[BOXES_PER_ITEM]; } LShape;

/* Item models (user after M21c: "improve the loot"): a few boxes each, in
 * metres before LOOT_MARKER_SCALE. Colours by type and level. */
#define AMMO_BOX(r, g, b, lr, lg, lb) { 4, {                                                   \
    { 0.080f, 0.045f, 0.055f, 0.0f, 0.045f, 0.0f, r, g, b },              /* can */            \
    { 0.084f, 0.010f, 0.059f, 0.0f, 0.098f, 0.0f, 0x4A, 0x4C, 0x40 },     /* lid */            \
    { 0.081f, 0.016f, 0.056f, 0.0f, 0.048f, 0.0f, lr, lg, lb },           /* label band */     \
    { 0.030f, 0.008f, 0.012f, 0.0f, 0.114f, 0.0f, 0x30, 0x32, 0x2C } } }  /* handle */
#define HELMET(r, g, b) { 4, {                                                                 \
    { 0.125f, 0.045f, 0.140f, 0.0f, 0.050f, 0.0f, r, g, b },              /* shell */          \
    { 0.108f, 0.035f, 0.122f, 0.0f, 0.120f, 0.0f, r, g, b },                                   \
    { 0.074f, 0.022f, 0.088f, 0.0f, 0.170f, 0.0f, r, g, b },              /* crown */          \
    { 0.130f, 0.010f, 0.146f, 0.0f, 0.010f, 0.0f, 0x2E, 0x30, 0x2A } } }  /* rim */
#define VEST(r, g, b, pr, pg, pb) { 6, {                                                       \
    { 0.200f, 0.032f, 0.165f, 0.0f, 0.032f, 0.0f, r, g, b },              /* front plate */    \
    { 0.050f, 0.020f, 0.038f, 0.215f, 0.030f, -0.110f, r, g, b },         /* shoulder straps */ \
    { 0.050f, 0.020f, 0.038f, 0.215f, 0.030f, 0.110f, r, g, b },                               \
    { 0.040f, 0.026f, 0.046f, -0.090f, 0.086f, -0.112f, pr, pg, pb },     /* pouches */        \
    { 0.040f, 0.026f, 0.046f, -0.090f, 0.086f, 0.0f, pr, pg, pb },                             \
    { 0.040f, 0.026f, 0.046f, -0.090f, 0.086f, 0.112f, pr, pg, pb } } }
/* backpack (user: "can't see any bags in the loot"): standing upright like the one the soldier wears - tall bag,
 * top flap, front pocket, side pockets and two dark shoulder straps, so it does not read as a vest */
#define PACK(k, r, g, b, dr, dg, db) { 6, { \
    { 0.140f * k, 0.200f * k, 0.090f * k, 0.0f, 0.200f * k, 0.0f, r, g, b },          /* bag */ \
    { 0.146f * k, 0.045f * k, 0.096f * k, 0.0f, 0.375f * k, 0.0f, dr, dg, db },       /* top flap */ \
    { 0.090f * k, 0.085f * k, 0.026f * k, 0.0f, 0.140f * k, 0.105f * k, dr, dg, db }, /* front pocket */ \
    { 0.030f * k, 0.080f * k, 0.060f * k, -0.168f * k, 0.110f * k, 0.0f, dr, dg, db },/* side pockets */ \
    { 0.030f * k, 0.080f * k, 0.060f * k, 0.168f * k, 0.110f * k, 0.0f, dr, dg, db }, \
    { 0.110f * k, 0.170f * k, 0.012f * k, 0.0f, 0.220f * k, -0.098f * k, 0x26, 0x26, 0x24 } } }   /* straps */

static const LShape k_shapes[ITEM_COUNT] = {
    [ITEM_AMMO_LIGHT]  = AMMO_BOX(0xD8, 0xB8, 0x3C, 0xF2, 0xE6, 0xB0),
    [ITEM_AMMO_MEDIUM] = AMMO_BOX(0x6E, 0x9A, 0x48, 0xD8, 0xE8, 0xB8),
    [ITEM_AMMO_SHELL]  = AMMO_BOX(0xB8, 0x40, 0x34, 0xF0, 0xD0, 0xC0),
    [ITEM_HELMET1]     = HELMET(0x73, 0x7A, 0x59),
    [ITEM_HELMET2]     = HELMET(0x89, 0x7C, 0x5D),
    [ITEM_HELMET3]     = HELMET(0x5F, 0x64, 0x60),
    [ITEM_VEST1]       = VEST(0x85, 0x7A, 0x5D, 0x6E, 0x64, 0x4C),
    [ITEM_VEST2]       = VEST(0x5D, 0x6A, 0x4B, 0x4C, 0x58, 0x3E),
    [ITEM_VEST3]       = VEST(0x54, 0x58, 0x54, 0x40, 0x44, 0x40),
    [ITEM_PACK1]       = PACK(0.90f, 0x8A, 0x74, 0x54, 0x6C, 0x5A, 0x42),
    [ITEM_PACK2]       = PACK(1.00f, 0x6E, 0x7A, 0x56, 0x56, 0x60, 0x44),
    [ITEM_PACK3]       = PACK(1.10f, 0x5A, 0x5E, 0x66, 0x44, 0x48, 0x50),
    [ITEM_BANDAGE]     = { 3, {
        { 0.050f, 0.034f, 0.055f, 0.0f, 0.050f, 0.0f, 0xEC, 0xE6, 0xD8 },    /* roll (two boxes = rounded) */
        { 0.034f, 0.050f, 0.055f, 0.0f, 0.050f, 0.0f, 0xE2, 0xDC, 0xCE },
        { 0.060f, 0.003f, 0.048f, 0.075f, 0.003f, 0.0f, 0xEC, 0xE6, 0xD8 } } },  /* loose end */
    [ITEM_FIRSTAID]    = { 5, {
        { 0.150f, 0.060f, 0.100f, 0.0f, 0.060f, 0.0f, 0xEC, 0xEC, 0xE8 },    /* case */
        { 0.152f, 0.012f, 0.102f, 0.0f, 0.060f, 0.0f, 0xC8, 0x24, 0x24 },    /* red band */
        { 0.070f, 0.004f, 0.020f, 0.0f, 0.122f, 0.0f, 0xC8, 0x24, 0x24 },    /* cross */
        { 0.020f, 0.004f, 0.070f, 0.0f, 0.122f, 0.0f, 0xC8, 0x24, 0x24 },
        { 0.012f, 0.014f, 0.050f, 0.160f, 0.060f, 0.0f, 0x50, 0x50, 0x50 } } },  /* handle */
    [ITEM_HEALTHSHOT]  = { 6, {
        { 0.070f, 0.018f, 0.018f, 0.0f, 0.020f, 0.0f, 0xE4, 0xEA, 0xF0 },    /* barrel */
        { 0.045f, 0.020f, 0.020f, -0.012f, 0.020f, 0.0f, 0x3C, 0x82, 0xD8 }, /* dose */
        { 0.006f, 0.012f, 0.032f, 0.072f, 0.020f, 0.0f, 0xE4, 0xEA, 0xF0 },  /* finger flange */
        { 0.032f, 0.006f, 0.006f, 0.104f, 0.020f, 0.0f, 0x9A, 0x9E, 0xA4 },  /* plunger */
        { 0.006f, 0.024f, 0.024f, 0.138f, 0.024f, 0.0f, 0x9A, 0x9E, 0xA4 },  /* thumb rest */
        { 0.028f, 0.003f, 0.003f, -0.098f, 0.020f, 0.0f, 0xC8, 0xCC, 0xD0 } } },  /* needle */
    [ITEM_SCOPE_RD]    = { 3, {                                                /* small open housing on a mount */
        { 0.050f, 0.012f, 0.030f, 0.0f, 0.012f, 0.0f, 0x2E, 0x30, 0x32 },
        { 0.012f, 0.032f, 0.032f, 0.020f, 0.050f, 0.0f, 0x26, 0x28, 0x2A },
        { 0.006f, 0.022f, 0.022f, 0.026f, 0.050f, 0.0f, 0xC8, 0x30, 0x2C } } },   /* red lens */
    [ITEM_SCOPE_2X]    = { 4, {                                                /* short tube */
        { 0.090f, 0.024f, 0.024f, 0.0f, 0.032f, 0.0f, 0x2E, 0x30, 0x32 },
        { 0.020f, 0.030f, 0.030f, 0.075f, 0.036f, 0.0f, 0x24, 0x26, 0x28 },
        { 0.020f, 0.028f, 0.028f, -0.075f, 0.034f, 0.0f, 0x24, 0x26, 0x28 },
        { 0.040f, 0.008f, 0.020f, 0.0f, 0.008f, 0.0f, 0x3C, 0x3E, 0x40 } } },
    [ITEM_SCOPE_4X]    = { 5, {                                                /* long tube, big objective, turret */
        { 0.130f, 0.026f, 0.026f, 0.0f, 0.034f, 0.0f, 0x30, 0x34, 0x30 },
        { 0.028f, 0.036f, 0.036f, 0.120f, 0.040f, 0.0f, 0x26, 0x28, 0x26 },
        { 0.022f, 0.030f, 0.030f, -0.115f, 0.036f, 0.0f, 0x26, 0x28, 0x26 },
        { 0.012f, 0.014f, 0.014f, 0.0f, 0.070f, 0.0f, 0x3C, 0x3E, 0x40 },
        { 0.060f, 0.008f, 0.020f, 0.0f, 0.008f, 0.0f, 0x3C, 0x3E, 0x40 } } },
    [ITEM_ELECTROLYTE] = { 4, {                                                /* blue can standing up */
        { 0.034f, 0.062f, 0.034f, 0.0f, 0.062f, 0.0f, 0x2E, 0x6C, 0xC8 },
        { 0.035f, 0.016f, 0.035f, 0.0f, 0.070f, 0.0f, 0xF2, 0xF4, 0xF6 },      /* white band */
        { 0.030f, 0.006f, 0.030f, 0.0f, 0.128f, 0.0f, 0xC8, 0xCC, 0xD0 },      /* lid */
        { 0.024f, 0.006f, 0.024f, 0.0f, 0.004f, 0.0f, 0xA8, 0xAC, 0xB0 } } },  /* base */
    [ITEM_KNIFE]       = { 3, {                                                /* blade, guard, handle */
        { 0.090f, 0.004f, 0.016f, 0.060f, 0.006f, 0.0f, 0xC8, 0xCC, 0xD0 },
        { 0.008f, 0.010f, 0.030f, -0.034f, 0.010f, 0.0f, 0x3C, 0x3E, 0x40 },
        { 0.055f, 0.012f, 0.014f, -0.095f, 0.012f, 0.0f, 0x2E, 0x26, 0x20 } } },
};

/* Death crate (user after milestone 3): an olive ammunition chest with a lid, two straps and a latch
 * (sizes before LOOT_MARKER_SCALE: about 0.9 x 0.55 x 0.5 m as drawn). */
static const LShape k_crate = { 5, {
    { 0.333f, 0.185f, 0.200f, 0.0f, 0.185f, 0.0f, 0x56, 0x5E, 0x44 },
    { 0.340f, 0.022f, 0.207f, 0.0f, 0.372f, 0.0f, 0x46, 0x4C, 0x38 },
    { 0.022f, 0.190f, 0.205f, -0.20f, 0.186f, 0.0f, 0x2E, 0x30, 0x2A },
    { 0.022f, 0.190f, 0.205f, 0.20f, 0.186f, 0.0f, 0x2E, 0x30, 0x2A },
    { 0.040f, 0.040f, 0.008f, 0.0f, 0.300f, -0.205f, 0xB8, 0x9A, 0x40 } } };

#define VSTRIDE    16                                       /* float x, y, z + u8 rgba */
#define MAX_BOXES  2600                                     /* 62,400 vertices: 16-bit indices */
static uint8_t s_vb[MAX_BOXES * VERTS_PER_BOX * VSTRIDE];       /* build scratch, no malloc */

int loot_gl_init(LootGL *g)
{
    memset(g, 0, sizeof *g);
    static uint16_t idx[MAX_BOXES * IDX_PER_BOX];
    for (int b = 0; b < MAX_BOXES; ++b)
        for (int f = 0; f < 6; ++f) {
            const uint16_t v = (uint16_t)(b * VERTS_PER_BOX + f * 4);
            uint16_t *o = &idx[b * IDX_PER_BOX + f * 6];
            o[0] = v; o[1] = (uint16_t)(v + 1); o[2] = (uint16_t)(v + 2);
            o[3] = v; o[4] = (uint16_t)(v + 2); o[5] = (uint16_t)(v + 3);
        }
    glGenBuffers(1, &g->ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)sizeof idx, idx, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    g->ready = gl_check_errors("loot_gl_init") == 0;
    return g->ready;
}

void loot_gl_lost(LootGL *g) { memset(g, 0, sizeof *g); }

void loot_gl_shutdown(LootGL *g)
{
    for (int c = 0; c < LOOT_CELLS * LOOT_CELLS; ++c)
        if (g->vbo[c]) glDeleteBuffers(1, &g->vbo[c]);
    if (g->ibo) glDeleteBuffers(1, &g->ibo);
    memset(g, 0, sizeof *g);
}

/* One quad, flat-lit with the map sun (same look as the door leaves). */
static uint8_t *quad(uint8_t *v, const float p[4][3], const float n[3], const LBox *b)
{
    float ndl = n[0] * MAP_SUN_X + n[1] * MAP_SUN_Y + n[2] * MAP_SUN_Z;
    if (ndl < 0.0f) ndl = 0.0f;
    const float l = 0.66f + 0.62f * ndl;
    const float rgb[3] = { b->r * l, b->g * l, b->b * l };
    for (int k = 0; k < 4; ++k, v += VSTRIDE) {
        memcpy(v, p[k], 12);
        for (int c = 0; c < 3; ++c) v[12 + c] = (uint8_t)(rgb[c] > 255.0f ? 255.0f : rgb[c]);
        v[15] = 0;                                         /* no detail texture */
    }
    return v;
}

/* Box rotated by the item yaw, world space. ax, az = item x axis in world xz. */
static uint8_t *box(uint8_t *v, const LBox *bin, const float o[3], float ax, float az)
{
    LBox sb = *bin;                                         /* scaled up for readability on a small screen */
    sb.hx *= LOOT_MARKER_SCALE; sb.hy *= LOOT_MARKER_SCALE; sb.hz *= LOOT_MARKER_SCALE;
    sb.ox *= LOOT_MARKER_SCALE; sb.oy *= LOOT_MARKER_SCALE; sb.oz *= LOOT_MARKER_SCALE;
    const LBox *b = &sb;
    const float cx = o[0] + ax * b->ox - az * b->oz, cy = o[1] + b->oy, cz = o[2] + az * b->ox + ax * b->oz;
    const float ux[3] = { ax * b->hx, 0.0f, az * b->hx }, uy[3] = { 0.0f, b->hy, 0.0f }, uz[3] = { -az * b->hz, 0.0f, ax * b->hz };
    float c[8][3];
    for (int k = 0; k < 8; ++k) {
        const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 4) ? 1.0f : -1.0f, sz = (k & 2) ? 1.0f : -1.0f;
        for (int i = 0; i < 3; ++i) c[k][i] = (i == 0 ? cx : (i == 1 ? cy : cz)) + ux[i] * sx + uy[i] * sy + uz[i] * sz;
    }
#define P4(a, bb, cc, dd) { { c[a][0], c[a][1], c[a][2] }, { c[bb][0], c[bb][1], c[bb][2] }, { c[cc][0], c[cc][1], c[cc][2] }, { c[dd][0], c[dd][1], c[dd][2] } }
    const float fpx[4][3] = P4(1, 3, 7, 5), fnx[4][3] = P4(2, 0, 4, 6);
    const float fpz[4][3] = P4(3, 2, 6, 7), fnz[4][3] = P4(0, 1, 5, 4);
    const float fpy[4][3] = P4(4, 5, 7, 6), fny[4][3] = P4(0, 2, 3, 1);
#undef P4
    const float npx[3] = { ax, 0, az }, nnx[3] = { -ax, 0, -az }, npz[3] = { -az, 0, ax }, nnz[3] = { az, 0, -ax };
    const float npy[3] = { 0, 1, 0 }, nny[3] = { 0, -1, 0 };
    v = quad(v, fpx, npx, b); v = quad(v, fnx, nnx, b);
    v = quad(v, fpz, npz, b); v = quad(v, fnz, nnz, b);
    v = quad(v, fpy, npy, b); v = quad(v, fny, nny, b);
    return v;
}

static int cell_of(float x, float z)
{
    int cx = (int)(x / (1000.0f / LOOT_CELLS)), cz = (int)(z / (1000.0f / LOOT_CELLS));
    cx = cx < 0 ? 0 : (cx >= LOOT_CELLS ? LOOT_CELLS - 1 : cx);
    cz = cz < 0 ? 0 : (cz >= LOOT_CELLS ? LOOT_CELLS - 1 : cz);
    return cz * LOOT_CELLS + cx;
}

/* Shape of an item: weapons come from the shared side profiles (lying on their side). */
static const LShape *item_shape(int item, LShape *tmp)
{
    const int w = item_weapon_index(item);
    if (w < 0) return &k_shapes[item];
    const WeaponShape *ws = &k_weapon_shapes[w];
    tmp->n = ws->n;
    for (int i = 0; i < ws->n; ++i) {
        const WBox *b = &ws->b[i];
        LBox *o = &tmp->b[i];
        o->hx = (b->x1 - b->x0) * 0.5f; o->hz = (b->y1 - b->y0) * 0.5f; o->hy = b->t * 0.5f;
        o->ox = (b->x0 + b->x1) * 0.5f; o->oz = -(b->y0 + b->y1) * 0.5f; o->oy = b->t * 0.5f;
        o->r = b->r; o->g = b->g; o->b = b->b;
    }
    return tmp;
}

/* The plain box of an item: weapons (long, thin) use their models' bounding box; everything else its largest part
 * only (user: a backpack's bounding box read as a big crate, not a bag), in that part's colour. */
static void plain_box(const LShape *s, LBox *o, int whole)
{
    if (!whole) {
        int bi = 0;
        float big = -1.0f;
        for (int k = 0; k < s->n; ++k) {
            const float vol = s->b[k].hx * s->b[k].hy * s->b[k].hz;
            if (vol > big) { big = vol; bi = k; }
        }
        *o = s->b[bi];
        return;
    }
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f }, big = -1.0f;
    for (int k = 0; k < s->n; ++k) {
        const LBox *b = &s->b[k];
        const float c[3] = { b->ox, b->oy, b->oz }, e[3] = { b->hx, b->hy, b->hz };
        for (int i = 0; i < 3; ++i) {
            if (c[i] - e[i] < lo[i]) lo[i] = c[i] - e[i];
            if (c[i] + e[i] > hi[i]) hi[i] = c[i] + e[i];
        }
        const float vol = b->hx * b->hy * b->hz;
        if (vol > big) { big = vol; o->r = b->r; o->g = b->g; o->b = b->b; }
    }
    o->hx = (hi[0] - lo[0]) * 0.5f; o->hy = (hi[1] - lo[1]) * 0.5f; o->hz = (hi[2] - lo[2]) * 0.5f;
    o->ox = (hi[0] + lo[0]) * 0.5f; o->oy = (hi[1] + lo[1]) * 0.5f; o->oz = (hi[2] + lo[2]) * 0.5f;
}

/* One cell: the full models of its items on the ground, then one plain box each. */
static void build_cell(LootGL *g, const LootState *l, int c)
{
    int nd = 0, ns = 0;
    /* a crate is drawn once, as its first item still in it; the rest of its items are not drawn */
    int rep[LOOT_MAX_CRATES];
    for (int k = 0; k < LOOT_MAX_CRATES; ++k) rep[k] = -1;
    for (int i = 0; i < l->n; ++i)
        if (l->items[i].crate && !(l->items[i].flags & LOOT_TAKEN) && rep[l->items[i].crate - 1] < 0) rep[l->items[i].crate - 1] = i;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < l->n; ++i) {
            const LootItem *it = &l->items[i];
            if ((it->flags & LOOT_TAKEN) || cell_of(it->x, it->z) != c) continue;
            if (it->crate && rep[it->crate - 1] != i) { g->item_nbox[i] = 0; continue; }
            LShape tmp;
            const LShape *sh = it->crate ? &k_crate : item_shape(it->item, &tmp);
            if (!sh->n) continue;
            const float yd = it->crate ? l->crates[it->crate - 1].yaw_deg : it->yaw_deg;
            const float a = yd * 0.017453293f, ax = cosf(a), az = sinf(a);
            const float o[3] = { it->x, it->y + 0.005f, it->z };
            if (pass == 0) {
                if (nd + sh->n + l->n >= MAX_BOXES) { g->item_nbox[i] = 0; continue; }   /* never overflow */
                uint8_t *v = s_vb + (size_t)nd * VERTS_PER_BOX * VSTRIDE;
                for (int k = 0; k < sh->n; ++k) v = box(v, &sh->b[k], o, ax, az);
                g->item_box[i] = (uint16_t)nd;
                g->item_nbox[i] = (uint8_t)sh->n;
                nd += sh->n;
            } else if (g->item_nbox[i]) {
                LBox pb;
                plain_box(sh, &pb, item_weapon_index(it->item) >= 0);
                box(s_vb + (size_t)(nd + ns) * VERTS_PER_BOX * VSTRIDE, &pb, o, ax, az);
                g->item_sbox[i] = (uint16_t)(nd + ns);
                ++ns;
            }
        }
    g->nd[c] = (uint16_t)nd;
    g->ns[c] = (uint16_t)ns;
    g->dirty[c] = 0;
    if (!nd) return;
    if (!g->vbo[c]) glGenBuffers(1, &g->vbo[c]);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo[c]);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)(nd + ns) * VERTS_PER_BOX * VSTRIDE), s_vb, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

/* Which cells need building: everything for a new roll, the cells of new items (drops) otherwise. */
static void mark_changes(LootGL *g, const LootState *l)
{
    if (!g->built || g->seed != l->seed || l->n < g->built_n || l->take_seq - g->take_seen > LOOT_TAKE_Q) {
        memset(g->dirty, 1, sizeof g->dirty);
        memset(g->item_nbox, 0, sizeof g->item_nbox);
        g->built = 1;
        g->seed = l->seed;
        g->take_seen = l->take_seq;
        g->built_n = 0;
    }
    for (int i = g->built_n; i < l->n; ++i) g->dirty[cell_of(l->items[i].x, l->items[i].z)] = 1;
    g->built_n = l->n;
    g->version = l->version;
}

/* A pickup only collapses that item's boxes (no rebuild). */
static void hide_taken(LootGL *g, const LootState *l)
{
    static const uint8_t zeros[BOXES_PER_ITEM * VERTS_PER_BOX * VSTRIDE];
    for (; g->take_seen != l->take_seq; ++g->take_seen) {
        const int idx = l->take_q[g->take_seen % LOOT_TAKE_Q];
        if (idx < 0 || idx >= l->n || !g->item_nbox[idx]) continue;
        const int c = cell_of(l->items[idx].x, l->items[idx].z);
        if (g->dirty[c] || !g->vbo[c]) { g->item_nbox[idx] = 0; continue; }   /* the rebuild leaves it out */
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo[c]);
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g->item_box[idx] * VERTS_PER_BOX * VSTRIDE),
                        (GLsizeiptr)((size_t)g->item_nbox[idx] * VERTS_PER_BOX * VSTRIDE), zeros);
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g->item_sbox[idx] * VERTS_PER_BOX * VSTRIDE),
                        (GLsizeiptr)(VERTS_PER_BOX * VSTRIDE), zeros);
        g->item_nbox[idx] = 0;
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static float cell_dist2(int c, const float cam[3])
{
    const float cs = 1000.0f / LOOT_CELLS;
    const float x0 = (float)(c % LOOT_CELLS) * cs, z0 = (float)(c / LOOT_CELLS) * cs;
    const float dx = cam[0] < x0 ? x0 - cam[0] : (cam[0] > x0 + cs ? cam[0] - x0 - cs : 0.0f);
    const float dz = cam[2] < z0 ? z0 - cam[2] : (cam[2] > z0 + cs ? cam[2] - z0 - cs : 0.0f);
    return dx * dx + dz * dz;
}

void loot_render(LootGL *g, const TerrainGL *t, const LootState *l, const Mat4 *vp, const float cam[3], int detail,
                 RenderCounters *rc)
{
    g->last_drawn = g->last_ranges = g->last_rebuilt = 0;
    if (!g->ready || !t->ready || !l->n) return;
    if (!g->built || g->version != l->version || g->seed != l->seed) mark_changes(g, l);
    if (g->crate_seen != l->crate_seq) {                 /* a crate changed: redraw the cells with crates */
        g->crate_seen = l->crate_seq;
        for (int k = 0; k < l->ncrates; ++k) g->dirty[cell_of(l->crates[k].x, l->crates[k].z)] = 1;
    }
    if (g->take_seen != l->take_seq) {
        if (l->take_seq - g->take_seen > LOOT_TAKE_Q) mark_changes(g, l);
        else hide_taken(g, l);
    }
    const float cs = 1000.0f / LOOT_CELLS, r2 = LOOT_DRAW_DIST_M * LOOT_DRAW_DIST_M, d2 = LOOT_DETAIL_M * LOOT_DETAIL_M;
    const int x0 = (int)((cam[0] - LOOT_DRAW_DIST_M) / cs), x1 = (int)((cam[0] + LOOT_DRAW_DIST_M) / cs);
    const int z0 = (int)((cam[2] - LOOT_DRAW_DIST_M) / cs), z1 = (int)((cam[2] + LOOT_DRAW_DIST_M) / cs);
    /* the changed cells in view first, nearest first, within the frame's time budget */
    const int64_t t0 = clock_thread_cpu_ns();
    for (;;) {
        int best = -1;
        float bd = r2;
        for (int z = z0 < 0 ? 0 : z0; z <= z1 && z < LOOT_CELLS; ++z)
            for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < LOOT_CELLS; ++x) {
                const int c = z * LOOT_CELLS + x;
                if (!g->dirty[c]) continue;
                const float d = cell_dist2(c, cam);
                if (d <= bd) { bd = d; best = c; }
            }
        if (best < 0) break;
        build_cell(g, l, best);
        g->last_rebuilt++;
        if (clock_thread_cpu_ns() - t0 > LOOT_REBUILD_NS) break;
    }
    const Mat4 m = mat4_translate_scale(-cam[0], -cam[1], -cam[2], 1.0f);
    const Mat4 mvp = mat4_mul(vp, &m);
    int bound = 0, boxes = 0;
    for (int z = z0 < 0 ? 0 : z0; z <= z1 && z < LOOT_CELLS; ++z)
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < LOOT_CELLS; ++x) {
            const int c = z * LOOT_CELLS + x;
            if (g->dirty[c] || !g->nd[c] || !g->vbo[c]) continue;
            const float d = cell_dist2(c, cam);
            if (d > r2) continue;
            if (!bound) {
                bound = 1;
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LESS);
                glUseProgram(t->prog);
                glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
                glUniform3f(t->u_cam, cam[0], cam[1], cam[2]);
                glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), 1.0f, 0.0f);
                glEnableVertexAttribArray(ATTR_POS);
                glEnableVertexAttribArray(ATTR_COLOR);
            }
            glBindBuffer(GL_ARRAY_BUFFER, g->vbo[c]);
            glVertexAttribPointer(ATTR_POS, 3, GL_FLOAT, GL_FALSE, VSTRIDE, (const void *)0);
            glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, VSTRIDE, (const void *)12);
            if (!(detail && d <= d2)) {                   /* far cell: one plain box per item, one draw */
                glDrawElements(GL_TRIANGLES, g->ns[c] * IDX_PER_BOX, GL_UNSIGNED_SHORT,
                               (const void *)(uintptr_t)((size_t)g->nd[c] * IDX_PER_BOX * 2u));
                boxes += g->ns[c];
                g->last_ranges++;
                rc->draws++;
                continue;
            }
            /* Near cell: full models only for the items within LOOT_DETAIL_M of the camera (at most
             * LOOT_DETAIL_MAX), plain boxes for the rest in runs (a big building's floors are not all near). */
            int run_first = -1, run_n = 0, near = 0;
            for (int i = 0; i <= l->n; ++i) {
                int is_near = 0, sbox = -1;
                if (i < l->n) {
                    const LootItem *it = &l->items[i];
                    if (!g->item_nbox[i] || cell_of(it->x, it->z) != c) continue;
                    const float dx = it->x - cam[0], dy = it->y - cam[1], dz = it->z - cam[2];
                    is_near = dx * dx + dy * dy + dz * dz <= d2 && near < LOOT_DETAIL_MAX;
                    sbox = g->item_sbox[i];
                }
                if (run_n && (i == l->n || is_near || sbox != run_first + run_n)) {   /* flush the plain run */
                    glDrawElements(GL_TRIANGLES, run_n * IDX_PER_BOX, GL_UNSIGNED_SHORT,
                                   (const void *)(uintptr_t)((size_t)run_first * IDX_PER_BOX * 2u));
                    boxes += run_n;
                    g->last_ranges++;
                    rc->draws++;
                    run_n = 0;
                }
                if (i == l->n) break;
                if (is_near) {
                    glDrawElements(GL_TRIANGLES, g->item_nbox[i] * IDX_PER_BOX, GL_UNSIGNED_SHORT,
                                   (const void *)(uintptr_t)((size_t)g->item_box[i] * IDX_PER_BOX * 2u));
                    boxes += g->item_nbox[i];
                    g->last_ranges++;
                    rc->draws++;
                    ++near;
                } else {
                    if (!run_n) run_first = sbox;
                    ++run_n;
                }
            }
        }
    if (!bound) return;
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    rc->tris += (uint32_t)(boxes * 12);
    g->last_drawn = boxes;
}
