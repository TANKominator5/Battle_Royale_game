/* Survive Royale - loot on the ground (see loot_markers.h). */
#include "render/loot_markers.h"

#include <math.h>
#include <string.h>

#include "config.h"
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

static const LShape k_shapes[ITEM_COUNT] = {
    [ITEM_AMMO_LIGHT]  = { 1, { { 0.08f, 0.06f, 0.06f, 0.0f, 0.06f, 0.0f, 0xD8, 0xB8, 0x3C } } },
    [ITEM_AMMO_MEDIUM] = { 1, { { 0.09f, 0.06f, 0.07f, 0.0f, 0.06f, 0.0f, 0x6E, 0x9A, 0x48 } } },
    [ITEM_AMMO_SHELL]  = { 1, { { 0.09f, 0.06f, 0.07f, 0.0f, 0.06f, 0.0f, 0xB8, 0x40, 0x34 } } },
    [ITEM_HELMET1]     = { 2, { { 0.12f, 0.07f, 0.13f, 0.0f, 0.07f, 0.0f, 0x73, 0x7A, 0x59 }, { 0.09f, 0.03f, 0.10f, 0.0f, 0.16f, 0.0f, 0x73, 0x7A, 0x59 } } },
    [ITEM_HELMET2]     = { 2, { { 0.12f, 0.07f, 0.13f, 0.0f, 0.07f, 0.0f, 0x89, 0x7C, 0x5D }, { 0.09f, 0.03f, 0.10f, 0.0f, 0.16f, 0.0f, 0x89, 0x7C, 0x5D } } },
    [ITEM_HELMET3]     = { 2, { { 0.12f, 0.07f, 0.13f, 0.0f, 0.07f, 0.0f, 0x5F, 0x64, 0x60 }, { 0.09f, 0.03f, 0.10f, 0.0f, 0.16f, 0.0f, 0x5F, 0x64, 0x60 } } },
    [ITEM_VEST1]       = { 1, { { 0.22f, 0.04f, 0.18f, 0.0f, 0.04f, 0.0f, 0x85, 0x7A, 0x5D } } },
    [ITEM_VEST2]       = { 1, { { 0.22f, 0.04f, 0.18f, 0.0f, 0.04f, 0.0f, 0x5D, 0x6A, 0x4B } } },
    [ITEM_VEST3]       = { 1, { { 0.22f, 0.04f, 0.18f, 0.0f, 0.04f, 0.0f, 0x54, 0x58, 0x54 } } },
    [ITEM_PACK1]       = { 2, { { 0.16f, 0.11f, 0.10f, 0.0f, 0.11f, 0.0f, 0x6F, 0x5D, 0x45 }, { 0.14f, 0.04f, 0.05f, 0.0f, 0.24f, 0.0f, 0x5A, 0x4C, 0x38 } } },
    [ITEM_PACK2]       = { 2, { { 0.16f, 0.11f, 0.10f, 0.0f, 0.11f, 0.0f, 0x5D, 0x66, 0x4B }, { 0.14f, 0.04f, 0.05f, 0.0f, 0.24f, 0.0f, 0x4A, 0x52, 0x3C } } },
    [ITEM_PACK3]       = { 2, { { 0.16f, 0.11f, 0.10f, 0.0f, 0.11f, 0.0f, 0x58, 0x5A, 0x50 }, { 0.14f, 0.04f, 0.05f, 0.0f, 0.24f, 0.0f, 0x46, 0x48, 0x40 } } },
    [ITEM_BANDAGE]     = { 1, { { 0.06f, 0.04f, 0.06f, 0.0f, 0.04f, 0.0f, 0xE8, 0xE2, 0xD6 } } },
    [ITEM_FIRSTAID]    = { 2, { { 0.14f, 0.06f, 0.10f, 0.0f, 0.06f, 0.0f, 0xEC, 0xEC, 0xE8 }, { 0.10f, 0.005f, 0.025f, 0.0f, 0.12f, 0.0f, 0xC8, 0x24, 0x24 } } },
    [ITEM_HEALTHSHOT]  = { 2, { { 0.10f, 0.02f, 0.02f, 0.0f, 0.02f, 0.0f, 0xE0, 0xE6, 0xEC }, { 0.03f, 0.025f, 0.025f, 0.10f, 0.025f, 0.0f, 0x3C, 0x78, 0xC8 } } },
};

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
    glGenBuffers(1, &g->vbo);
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
    if (g->vbo) glDeleteBuffers(1, &g->vbo);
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

/* All items that are on the ground, grouped by cell, into the static VBO. */
static void build(LootGL *g, const LootState *l)
{
    memset(g->cell_count, 0, sizeof g->cell_count);
    memset(g->item_nbox, 0, sizeof g->item_nbox);
    int total = 0, placed = 0;
    for (int i = 0; i < l->n; ++i)
        if (!(l->items[i].flags & LOOT_TAKEN)) {
            LShape tmp;
            const int c = cell_of(l->items[i].x, l->items[i].z);
            if (total + item_shape(l->items[i].item, &tmp)->n > MAX_BOXES) break;     /* never overflow */
            total += item_shape(l->items[i].item, &tmp)->n;
            g->cell_count[c] = (uint16_t)(g->cell_count[c] + item_shape(l->items[i].item, &tmp)->n);
        }
    uint16_t acc = 0;
    for (int c = 0; c < LOOT_CELLS * LOOT_CELLS; ++c) { g->cell_first[c] = acc; acc = (uint16_t)(acc + g->cell_count[c]); }
    uint16_t fill[LOOT_CELLS * LOOT_CELLS];
    memcpy(fill, g->cell_first, sizeof fill);
    for (int i = 0; i < l->n; ++i) {
        const LootItem *it = &l->items[i];
        LShape tmp;
        const LShape *s = item_shape(it->item, &tmp);
        if ((it->flags & LOOT_TAKEN) || !s->n) continue;
        if (placed + s->n > total) break;                  /* same cut-off as the count pass */
        placed += s->n;
        const int c = cell_of(it->x, it->z);
        g->item_box[i] = fill[c];
        g->item_nbox[i] = (uint8_t)s->n;
        uint8_t *v = s_vb + (size_t)fill[c] * VERTS_PER_BOX * VSTRIDE;
        const float a = it->yaw_deg * 0.017453293f, ax = cosf(a), az = sinf(a);
        const float o[3] = { it->x, it->y + 0.005f, it->z };
        for (int k = 0; k < s->n; ++k) v = box(v, &s->b[k], o, ax, az);
        fill[c] = (uint16_t)(fill[c] + s->n);
    }
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)(acc ? acc : 1) * VERTS_PER_BOX * VSTRIDE), s_vb, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    g->built = 1;
    g->version = l->version;
    g->take_seen = l->take_seq;
}

/* A pickup only collapses that item's boxes (no rebuild, no upload of the rest). */
static void hide_taken(LootGL *g, const LootState *l)
{
    static const uint8_t zeros[BOXES_PER_ITEM * VERTS_PER_BOX * VSTRIDE];
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    for (; g->take_seen != l->take_seq; ++g->take_seen) {
        const int idx = l->take_q[g->take_seen % LOOT_TAKE_Q];
        if (idx < 0 || idx >= GAME_MAX_LOOT || !g->item_nbox[idx]) continue;
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g->item_box[idx] * VERTS_PER_BOX * VSTRIDE),
                        (GLsizeiptr)((size_t)g->item_nbox[idx] * VERTS_PER_BOX * VSTRIDE), zeros);
        g->item_nbox[idx] = 0;
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void loot_render(LootGL *g, const TerrainGL *t, const LootState *l, const Mat4 *vp, const float cam[3],
                 RenderCounters *rc)
{
    g->last_drawn = g->last_ranges = 0;
    if (!g->ready || !t->ready || !l->n) return;
    if (!g->built || g->version != l->version || l->take_seq - g->take_seen > LOOT_TAKE_Q) build(g, l);
    else if (g->take_seen != l->take_seq) hide_taken(g, l);
    const float cs = 1000.0f / LOOT_CELLS, r2 = LOOT_DRAW_DIST_M * LOOT_DRAW_DIST_M;
    int first = -1, count = 0, ranges = 0, boxes = 0;
    int rf[LOOT_CELLS * LOOT_CELLS], rc_[LOOT_CELLS * LOOT_CELLS];
    for (int c = 0; c < LOOT_CELLS * LOOT_CELLS; ++c) {
        int near = 0;
        if (g->cell_count[c]) {
            const float x0 = (float)(c % LOOT_CELLS) * cs, z0 = (float)(c / LOOT_CELLS) * cs;
            const float dx = cam[0] < x0 ? x0 - cam[0] : (cam[0] > x0 + cs ? cam[0] - x0 - cs : 0.0f);
            const float dz = cam[2] < z0 ? z0 - cam[2] : (cam[2] > z0 + cs ? cam[2] - z0 - cs : 0.0f);
            near = dx * dx + dz * dz <= r2;
        }
        if (near && first >= 0 && first + count == g->cell_first[c]) { count += g->cell_count[c]; continue; }
        if (first >= 0) { rf[ranges] = first; rc_[ranges++] = count; first = -1; }
        if (near) { first = g->cell_first[c]; count = g->cell_count[c]; }
    }
    if (first >= 0) { rf[ranges] = first; rc_[ranges++] = count; }
    if (!ranges) return;
    const Mat4 m = mat4_translate_scale(-cam[0], -cam[1], -cam[2], 1.0f);
    const Mat4 mvp = mat4_mul(vp, &m);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glUseProgram(t->prog);
    glUniformMatrix4fv(t->u_mvp, 1, GL_FALSE, mvp.m);
    glUniform3f(t->u_cam, cam[0], cam[1], cam[2]);
    glUniform4f(t->u_fog, g_fog.start, 1.0f / (g_fog.end - g_fog.start), 1.0f, 0.0f);
    glEnableVertexAttribArray(ATTR_POS);
    glEnableVertexAttribArray(ATTR_COLOR);
    glVertexAttribPointer(ATTR_POS, 3, GL_FLOAT, GL_FALSE, VSTRIDE, (const void *)0);
    glVertexAttribPointer(ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, VSTRIDE, (const void *)12);
    for (int i = 0; i < ranges; ++i) {
        glDrawElements(GL_TRIANGLES, rc_[i] * IDX_PER_BOX, GL_UNSIGNED_SHORT,
                       (const void *)(uintptr_t)((size_t)rf[i] * IDX_PER_BOX * 2u));
        boxes += rc_[i];
        rc->draws++;
    }
    glDisableVertexAttribArray(ATTR_POS);
    glDisableVertexAttribArray(ATTR_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    rc->tris += (uint32_t)(boxes * 12);
    g->last_drawn = boxes;
    g->last_ranges = ranges;
}
