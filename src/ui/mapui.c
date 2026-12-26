/* Survive Royale - live map and minimap (see mapui.h). */
#include "ui/mapui.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "core/strbuf.h"
#include "ui/font.h"

#define COL_ROAD     0x514F48FFu
#define COL_HOUSE    0xA85E40F0u
#define COL_HOUSE_E  0x2A1E18C0u
#define COL_WALL     0x2C2E2CF0u
#define COL_ME       0xF2C14EFFu
#define COL_MARK     0xF07A30FFu
#define COL_FLIGHT   0xF4F4F0B0u
#define COL_SEA      0x3E6C80FFu

typedef struct Px { float kx, ky; } Px;

/* ---- preparation ---------------------------------------------------------- */

/* Straight runs of a road polyline: a point is dropped while every point it skips stays within tol of the run. */
static void add_road(MapUi *m, const float *x, const float *z, int n, float tol)
{
    int a = 0;
    while (a < n - 1 && m->nseg < MAPUI_MAX_SEGS) {
        int b = a + 1;
        for (int c = a + 2; c < n; ++c) {
            const float dx = x[c] - x[a], dz = z[c] - z[a], l = sqrtf(dx * dx + dz * dz);
            int ok = l > 1e-3f;
            for (int k = a + 1; ok && k < c; ++k) {
                const float d = fabsf((x[k] - x[a]) * dz - (z[k] - z[a]) * dx) / l;
                if (d > tol) ok = 0;
            }
            if (!ok) break;
            b = c;
        }
        float *s = m->seg[m->nseg++];
        s[0] = x[a]; s[1] = z[a]; s[2] = x[b]; s[3] = z[b];
        a = b;
    }
}

void mapui_build(MapUi *m, const World *w)
{
    memset(m, 0, sizeof *m);
    if (!w->info.ok) return;
    /* Simplifying a bend must not move the trunk away from a side road.
     * All coincident junction samples are exact multiples of 1/16 m. */
    uint8_t keep[MAP_MAX_ROAD_POINTS / 8] = {0};
    for (int i = 0; i < w->nroad_pts; ++i) {
        if (i && i+1 < w->nroad_pts && w->road_id[i-1] == w->road_id[i] && w->road_id[i+1] == w->road_id[i]) continue;
        for (int k = 0; k < w->nroad_pts; ++k)
            if (w->road_x[k] == w->road_x[i] && w->road_z[k] == w->road_z[i])
                keep[k/8] |= (uint8_t)(1u << (k%8));
    }
    for (int i = 0; i < w->nroad_pts;) {
        int j = i + 1;
        while (j < w->nroad_pts && w->road_id[j] == w->road_id[i]) ++j;
        int start = i;
        for (int k = i+1; k < j; ++k) {
            if (!(keep[k/8] & (1u << (k%8)))) continue;
            add_road(m, &w->road_x[start], &w->road_z[start], k-start+1, MAPUI_ROAD_TOL_M);
            start = k;
        }
        i = j;
    }
    for (int i = 0; i < w->nhouses && i < (int)MAP_MAX_HOUSES; ++i) {
        const MapHouse *h = &w->houses[i];
        const float hw = (h->rot & 1) ? h->half_d : h->half_w, hd = (h->rot & 1) ? h->half_w : h->half_d;
        float *o = m->house[m->nhouse++];
        o[0] = h->x - hw; o[1] = h->z - hd; o[2] = h->x + hw; o[3] = h->z + hd;
    }
    /* The site radius includes the surrounding ground. Trace the collision
     * perimeter instead, merging adjacent pieces but leaving the gates open. */
    for (uint32_t i = 0; i < w->ncolliders; ++i) {
        const Collider *c = &w->colliders[i];
        if (!(c->flags & MAP_COLL_PERIMETER)) continue;
        if (m->nwall) {
            float *last = m->wall[m->nwall-1];
            if (last[0] == c->x0 && last[2] == c->x1 && last[3] == c->z0) {
                last[3] = c->z1;
                continue;
            }
            if (last[1] == c->z0 && last[3] == c->z1 && last[2] == c->x0) {
                last[2] = c->x1;
                continue;
            }
        }
        if (m->nwall >= (int)(sizeof m->wall / sizeof m->wall[0])) break;
        float *s = m->wall[m->nwall++];
        s[0] = c->x0; s[1] = c->z0; s[2] = c->x1; s[3] = c->z1;
    }
    for (int i = 1; i < m->nwall; ++i) {
        const float *a = m->wall[i-1], *d = m->wall[i];
        if (a[0] != d[0] || a[2] != d[2]) continue;
        for (int j = 0; j < m->nseg; ++j) {
            const float *s = m->seg[j];
            if (s[2] >= a[0] && s[2] <= a[2] && s[3] > a[3] && s[3] < d[1])
                m->gate_seg[j] = 1;
        }
    }
    for (int i = 0; i < w->nsites; ++i) {
        const MapSite *s = &w->sites[i];
        if (s->type == (int)MAP_SITE_COMPOUND) { m->comp = 1; m->comp_x = s->x; m->comp_z = s->z; m->comp_r = s->r; }
        else if (m->ntown < (int)MAP_MAX_SITES) { float *t = m->town[m->ntown++]; t[0] = s->x; t[1] = s->z; t[2] = s->r; }
    }
    m->ready = 1;
}

/* ---- drawing helpers (reference units -> pixels) ------------------------------ */

static void line(Batch *b, const Px *p, float x0, float y0, float x1, float y1, float wd, uint32_t c, int gate)
{
    const float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3f) return;
    const float nx = -dy / l * wd * 0.5f, ny = dx / l * wd * 0.5f;
    if (c == COL_ROAD) { /* half-width end caps cover the wedge between successive runs */
        x0 -= ny; y0 += nx;
        if (!gate) { x1 += ny; y1 -= nx; }
    }
    const float xs[4] = { (x0 + nx) * p->kx, (x1 + nx) * p->kx, (x0 - nx) * p->kx, (x1 - nx) * p->kx };
    const float ys[4] = { (y0 + ny) * p->ky, (y1 + ny) * p->ky, (y0 - ny) * p->ky, (y1 - ny) * p->ky };
    const uint32_t cs[4] = { c, c, c, c };
    batch_quad4(b, xs, ys, cs);
}

static void rect(Batch *b, const Px *p, float x, float y, float w, float h, uint32_t c)
{
    batch_rect(b, x * p->kx, y * p->ky, w * p->kx, h * p->ky, c);
}

static void text(Batch *b, const Px *p, float x, float y, float cap, uint32_t c, const char *t)
{
    batch_hud_text(b, x * p->kx, y * p->ky, cap * p->ky, c, t);
}

static void text_centre(Batch *b, const Px *p, float cx, float y, float cap, uint32_t c, const char *t)
{
    text(b, p, cx - batch_hud_text_width(b, cap * p->ky, t) / p->kx * 0.5f, y, cap, c, t);
}

/* The player: an arrow pointing along the view (yaw 0 = up = north), outlined. */
static void arrow(Batch *b, const Px *p, float x, float y, float yaw, float size)
{
    const float a = yaw * 0.017453293f, fx = sinf(a), fy = -cosf(a), rx = -fy, ry = fx;
    for (int pass = 0; pass < 2; ++pass) {
        const float s = pass ? size : size + 2.2f;
        const uint32_t c = pass ? COL_ME : 0x141410E0u;
        const float tipx = x + fx * s, tipy = y + fy * s;
        const float lx = x - fx * s * 0.7f - rx * s * 0.62f, ly = y - fy * s * 0.7f - ry * s * 0.62f;
        const float qx = x - fx * s * 0.7f + rx * s * 0.62f, qy = y - fy * s * 0.7f + ry * s * 0.62f;
        const float nx = x - fx * s * 0.25f, ny = y - fy * s * 0.25f;   /* notch at the back */
        const float xs[4] = { tipx * p->kx, qx * p->kx, lx * p->kx, nx * p->kx };
        const float ys[4] = { tipy * p->ky, qy * p->ky, ly * p->ky, ny * p->ky };
        const uint32_t cs[4] = { c, c, c, c };
        batch_quad4(b, xs, ys, cs);
    }
}

static void pin(Batch *b, const Px *p, float x, float y, float r)
{
    batch_shape(b, SHAPE_DISC, x * p->kx, y * p->ky, (r + 1.8f) * p->kx, 0x141410E0u);
    batch_shape(b, SHAPE_DISC, x * p->kx, y * p->ky, r * p->kx, COL_MARK);
    batch_shape(b, SHAPE_DISC, x * p->kx, y * p->ky, r * 0.4f * p->kx, 0x141410E0u);
}

/* A world -> screen mapping: sx = ox + x * k, sy = oy + z * k. */
typedef struct View { float ox, oy, k; float x0, y0, x1, y1; } View;

/* Liang-Barsky: clip the segment to the view box; 0 if nothing is left. */
static int clip(const View *v, float *x0, float *y0, float *x1, float *y1)
{
    const float dx = *x1 - *x0, dy = *y1 - *y0;
    const float pp[4] = { -dx, dx, -dy, dy }, q[4] = { *x0 - v->x0, v->x1 - *x0, *y0 - v->y0, v->y1 - *y0 };
    float t0 = 0.0f, t1 = 1.0f;
    for (int i = 0; i < 4; ++i) {
        if (pp[i] == 0.0f) { if (q[i] < 0.0f) return 0; continue; }
        const float t = q[i] / pp[i];
        if (pp[i] < 0.0f) { if (t > t1) return 0; if (t > t0) t0 = t; }
        else { if (t < t0) return 0; if (t < t1) t1 = t; }
    }
    const float ax = *x0, ay = *y0;
    *x0 = ax + dx * t0; *y0 = ay + dy * t0;
    *x1 = ax + dx * t1; *y1 = ay + dy * t1;
    return 1;
}

/* A rectangle cut to the view box (the minimap draws without a scissor: no extra flush, M31 follow-up). */
static void rect_in(Batch *b, const Px *p, const View *v, float x, float y, float w, float h, uint32_t c)
{
    float x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < v->x0) x0 = v->x0;
    if (y0 < v->y0) y0 = v->y0;
    if (x1 > v->x1) x1 = v->x1;
    if (y1 > v->y1) y1 = v->y1;
    if (x1 > x0 && y1 > y0) rect(b, p, x0, y0, x1 - x0, y1 - y0, c);
}

static void draw_world(Batch *b, const Px *p, const MapUi *m, const View *v, float road_w, int labels)
{
    /* the island picture, clipped to the map's own square [0, 1000] */
    const float s = (float)UI_MAP_S, mx0 = (float)UI_MAP_X, my0 = (float)UI_MAP_Y;
    float wx0 = (v->x0 - v->ox) / v->k, wz0 = (v->y0 - v->oy) / v->k;
    float wx1 = (v->x1 - v->ox) / v->k, wz1 = (v->y1 - v->oy) / v->k;
    if (wx0 < 0.0f || wz0 < 0.0f || wx1 > 1000.0f || wz1 > 1000.0f || !b->hud_ready)
        rect(b, p, v->x0, v->y0, v->x1 - v->x0, v->y1 - v->y0, COL_SEA);
    if (wx0 < 0.0f) wx0 = 0.0f;
    if (wz0 < 0.0f) wz0 = 0.0f;
    if (wx1 > 1000.0f) wx1 = 1000.0f;
    if (wz1 > 1000.0f) wz1 = 1000.0f;
    if (wx1 > wx0 && wz1 > wz0 && b->hud_ready)
        batch_textured(b, (v->ox + wx0 * v->k) * p->kx, (v->oy + wz0 * v->k) * p->ky, (wx1 - wx0) * v->k * p->kx,
                       (wz1 - wz0) * v->k * p->ky, mx0 + wx0 / 1000.0f * s, my0 + wz0 / 1000.0f * s,
                       mx0 + wx1 / 1000.0f * s, my0 + wz1 / 1000.0f * s, 0xFFFFFFFFu);
    const float mg = 20.0f;                                /* metres beyond the box still drawn (clipped) */
    const float cx0 = (v->x0 - v->ox) / v->k - mg, cx1 = (v->x1 - v->ox) / v->k + mg;
    const float cz0 = (v->y0 - v->oy) / v->k - mg, cz1 = (v->y1 - v->oy) / v->k + mg;
    for (int i = 0; i < m->nseg; ++i) {
        const float *g = m->seg[i];
        if ((g[0] < cx0 && g[2] < cx0) || (g[0] > cx1 && g[2] > cx1) || (g[1] < cz0 && g[3] < cz0) || (g[1] > cz1 && g[3] > cz1))
            continue;
        float x0 = v->ox + g[0] * v->k, y0 = v->oy + g[1] * v->k;
        float x1 = v->ox + g[2] * v->k, y1 = v->oy + g[3] * v->k;
        View in = *v;                                      /* inset by half the width: the ends stay inside */
        in.x0 += road_w * 0.5f; in.y0 += road_w * 0.5f; in.x1 -= road_w * 0.5f; in.y1 -= road_w * 0.5f;
        if (clip(&in, &x0, &y0, &x1, &y1)) line(b, p, x0, y0, x1, y1, road_w, COL_ROAD, m->gate_seg[i]);
    }
    for (int i = 0; i < m->nwall; ++i) {
        const float *wall = m->wall[i];
        const float x = v->ox + wall[0]*v->k, y = v->oy + wall[1]*v->k;
        const float w = (wall[2]-wall[0])*v->k, h = (wall[3]-wall[1])*v->k, t = 1.6f;
        if (w > h) rect_in(b,p,v,x,y+(h-t)*0.5f,w,t,COL_WALL);
        else rect_in(b,p,v,x+(w-t)*0.5f,y,t,h,COL_WALL);
    }
    for (int i = 0; i < m->nhouse; ++i) {
        const float *h = m->house[i];
        if (h[2] < cx0 || h[0] > cx1 || h[3] < cz0 || h[1] > cz1) continue;
        const float x0 = v->ox + h[0] * v->k, y0 = v->oy + h[1] * v->k;
        const float ww = (h[2] - h[0]) * v->k, hh = (h[3] - h[1]) * v->k;
        rect_in(b, p, v, x0 - 0.6f, y0 - 0.6f, ww + 1.2f, hh + 1.2f, COL_HOUSE_E);
        rect_in(b, p, v, x0, y0, ww, hh, COL_HOUSE);
    }
    if (labels && b->nnames) {                         /* place names from ui.bin (hand-made map), with a drop shadow */
        for (int i = 0; i < b->nnames; ++i) {
            const float hw = batch_hud_text_width(b, 8.0f * p->ky, b->name[i]) / p->kx * 0.5f + 2.0f;
            float x = v->ox + b->name_xz[i][0] * v->k;
            float y = v->oy + b->name_xz[i][1] * v->k - 4.5f;
            /* Put the base name above its north wall so both gates stay visible. */
            if (m->nwall && b->name_xz[i][0] == m->comp_x && b->name_xz[i][1] == m->comp_z)
                y = v->oy + m->wall[0][1] * v->k - 12.0f;
            if (x < v->x0 || x > v->x1 || y < v->y0 || y + 8.0f > v->y1) continue;
            if (x - hw < v->x0) x = v->x0 + hw;                /* keep the label inside the view */
            if (x + hw > v->x1) x = v->x1 - hw;
            text_centre(b, p, x + 0.8f, y + 0.8f, 8.0f, 0x101010C8u, b->name[i]);
            text_centre(b, p, x, y, 8.0f, 0xF8F6EEFFu, b->name[i]);
        }
    } else if (labels && m->comp) {
        text_centre(b, p, v->ox + m->comp_x * v->k, v->oy + (m->comp_z + m->comp_r) * v->k + 4.0f, 10.0f, 0xF4F4F0E0u, "MILITARY");
    }
}

static void draw_marks(Batch *b, const Px *p, const View *v, const MapMarks *k, int clamp, float arrow_s)
{
    if (k->flight) {
        float x0 = v->ox + k->fx0 * v->k, y0 = v->oy + k->fz0 * v->k;
        float x1 = v->ox + k->fx1 * v->k, y1 = v->oy + k->fz1 * v->k;
        if (clip(v, &x0, &y0, &x1, &y1)) line(b, p, x0, y0, x1, y1, 1.6f, COL_FLIGHT, 0);
        const float hx = v->ox + k->hx * v->k, hy = v->oy + k->hz * v->k;
        if (hx > v->x0 + 5.0f && hx < v->x1 - 5.0f && hy > v->y0 + 5.0f && hy < v->y1 - 5.0f)
            batch_shape(b, SHAPE_DISC, hx * p->kx, hy * p->ky, 5.0f * p->kx, 0x141410E0u);
        if (hx > v->x0 + 5.0f && hx < v->x1 - 5.0f && hy > v->y0 + 5.0f && hy < v->y1 - 5.0f)
            batch_shape(b, SHAPE_DISC, hx * p->kx, hy * p->ky, 3.6f * p->kx, 0xF4F4F0FFu);
    }
    if (k->marker) {
        float x = v->ox + k->mx * v->k, y = v->oy + k->mz * v->k;
        if (clamp) {                                       /* off the minimap: pinned to its edge */
            const float e = 5.0f;
            x = x < v->x0 + e ? v->x0 + e : (x > v->x1 - e ? v->x1 - e : x);
            y = y < v->y0 + e ? v->y0 + e : (y > v->y1 - e ? v->y1 - e : y);
        }
        pin(b, p, x, y, clamp ? 3.6f : 5.0f);
    }
    if (k->player) arrow(b, p, v->ox + k->px * v->k, v->oy + k->pz * v->k, k->yaw, arrow_s);
}

/* ---- minimap ------------------------------------------------------------------ */

void mapui_minimap_px(int32_t w, int32_t h, int out[4])
{
    const float kx = (float)w / (float)DISPLAY_REF_W, ky = (float)h / (float)DISPLAY_REF_H;
    out[0] = (int)(MINIMAP_X * kx + 0.5f);
    out[1] = h - (int)((MINIMAP_Y + MINIMAP_S) * ky + 0.5f);
    out[2] = (int)(MINIMAP_S * kx + 0.5f);
    out[3] = (int)(MINIMAP_S * ky + 0.5f);
}

void mapui_minimap(Batch *b, int32_t w, int32_t h, const MapUi *m, const MapMarks *k)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    View v;
    v.k = MINIMAP_S / (2.0f * MINIMAP_RANGE_M);
    v.x0 = MINIMAP_X; v.y0 = MINIMAP_Y; v.x1 = MINIMAP_X + MINIMAP_S; v.y1 = MINIMAP_Y + MINIMAP_S;
    const float cx = (k->player || !k->flight) ? k->px : k->hx, cz = (k->player || !k->flight) ? k->pz : k->hz;
    v.ox = MINIMAP_X + MINIMAP_S * 0.5f - cx * v.k;
    v.oy = MINIMAP_Y + MINIMAP_S * 0.5f - cz * v.k;
    draw_world(b, &p, m, &v, 2.4f, 0);
    draw_marks(b, &p, &v, k, 1, 5.5f);
    /* frame, inside the box (the scissor clips anything outside) */
    const uint32_t fr = 0x141410E0u;
    const float t = 2.0f;
    rect(b, &p, MINIMAP_X, MINIMAP_Y, MINIMAP_S, t, fr);
    rect(b, &p, MINIMAP_X, MINIMAP_Y + MINIMAP_S - t, MINIMAP_S, t, fr);
    rect(b, &p, MINIMAP_X, MINIMAP_Y, t, MINIMAP_S, fr);
    rect(b, &p, MINIMAP_X + MINIMAP_S - t, MINIMAP_Y, t, MINIMAP_S, fr);
}

/* ---- full map ----------------------------------------------------------------- */

void mapui_full_gesture(MapView *view, float from_x, float from_y, float to_x, float to_y, float scale)
{
    const float zoom = fminf(MAPFULL_MAX_ZOOM, fmaxf(1.0f, view->zoom * scale));
    const float ratio = zoom / view->zoom;
    const float size = DISPLAY_REF_H * zoom;
    const float space = DISPLAY_REF_W - size;
    /* Keep the square centred until it is wide enough to pan horizontally. */
    view->x = space >= 0.0f ? space * 0.5f : fminf(0.0f, fmaxf(space, to_x - (from_x - view->x) * ratio));
    view->y = fminf(0.0f, fmaxf(DISPLAY_REF_H - size, to_y - (from_y - view->y) * ratio));
    view->zoom = zoom;
}

int mapui_full_to_world(const MapView *view, float sx, float sy, float *wx, float *wz)
{
    if (sx < 0.0f || sy < 0.0f || sx > DISPLAY_REF_W || sy > DISPLAY_REF_H) return 0;
    const float k = MAPFULL_SCALE * view->zoom;
    const float x = (sx - view->x) / k, z = (sy - view->y) / k;
    if (x < 0.0f || z < 0.0f || x > 1000.0f || z > 1000.0f) return 0;
    *wx = x;
    *wz = z;
    return 1;
}

void mapui_full(Batch *b, int32_t w, int32_t h, const MapUi *m, const MapMarks *k, const MapView *view)
{
    Px p;
    p.kx = (float)w / (float)DISPLAY_REF_W;
    p.ky = (float)h / (float)DISPLAY_REF_H;
    const float size = DISPLAY_REF_H * view->zoom;
    const View v = { .ox = view->x, .oy = view->y, .k = MAPFULL_SCALE * view->zoom,
                     .x1 = DISPLAY_REF_W, .y1 = DISPLAY_REF_H };
    draw_world(b, &p, m, &v, 2.0f, 1);
    /* 100 m grid with A..J across and 1..10 down */
    const float left = fmaxf(v.x0, v.ox), right = fminf(v.x1, v.ox + size);
    for (int i = 1; i < 10; ++i) {
        const float t = (float)i * size / 10.0f;
        rect_in(b, &p, &v, v.ox + t - 0.5f, 0.0f, 1.0f, v.y1, 0xF4F4F030u);
        rect_in(b, &p, &v, left, v.oy + t - 0.5f, right - left, 1.0f, 0xF4F4F030u);
    }
    for (int i = 0; i < 10; ++i) {
        const float t = ((float)i + 0.5f) * size / 10.0f;
        const char col[2] = { (char)('A' + i), 0 };
        char row[4];
        StrBuf s;
        sb_init(&s, row, (int)sizeof row);
        sb_u32(&s, (uint32_t)(i + 1));
        const float x = v.ox + t, y = v.oy + t;
        if (x >= left + 8.0f && x <= right - 8.0f) text_centre(b, &p, x, 3.0f, 9.0f, 0xF4F4F0B0u, col);
        if (y >= 8.0f && y <= v.y1 - 8.0f) text(b, &p, left + 3.0f, y - 4.0f, 9.0f, 0xF4F4F0B0u, row);
    }
    char distance[32];
    const char *note = k->marker ? "Tap marker to clear" : "Pinch to zoom / Tap to place marker";
    uint32_t note_col = 0xF4F4F0FFu;
    if (k->marker && k->player) {                          /* distance to the marker */
        const float dx = k->mx - k->px, dz = k->mz - k->pz;
        StrBuf s;
        sb_init(&s, distance, (int)sizeof distance);
        sb_str(&s, "Marker ");
        sb_u32(&s, (uint32_t)(sqrtf(dx * dx + dz * dz) + 0.5f));
        sb_str(&s, " m");
        note = distance;
        note_col = COL_MARK;
    }
    const float note_w = batch_hud_text_width(b, MAPFULL_NOTE_CAP * p.ky, note) / p.kx + 16.0f;
    rect(b, &p, (v.x1 - note_w) * 0.5f, v.y1 - 29.0f, note_w, 21.0f, 0x141410D0u);
    text_centre(b, &p, v.x1 * 0.5f, v.y1 - 24.0f, MAPFULL_NOTE_CAP, note_col, note);
    draw_marks(b, &p, &v, k, 0, 7.0f);
}
