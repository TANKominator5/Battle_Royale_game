/* Survive Royale baker - design maps: the island built from a hand-made layout
 * (design/map_layout.txt, traced from the user's picture design/map_reference.png)
 * instead of the seed generator's stages 1-6. Never compiled into the APK.
 *
 * Water comes from a 513 x 513 class mask (sea, lake, river, pond) plus river
 * channels drawn as polylines (across the bridge gaps of the picture). Land
 * height grows with the distance to the nearest water, plus gentle noise, the
 * listed hills / ridges / plateaus, steep cliffs on listed coasts and a terraced
 * quarry pit. Water depth grows with the distance to the shore: rivers and
 * ponds stay wadeable (< 1 m), the lake and the sea do not. Sites, roads
 * (bridges found over water), fields and hand-placed buildings follow the file.
 * Exactly-rounded ops only (sqrt, floor, + - * /), strtod for the file. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"

#define D_PTS     320
#define D_HILLS   64

typedef struct DPoly { int n, asphalt; double w; double x[D_PTS], z[D_PTS]; } DPoly;
typedef struct DHill { double x0, z0, x1, z1, r, h; int rock, plateau; } DHill;

static struct {
    uint64_t seed;
    char     water[260], forest[260];
    int      nsite;
    struct { char name[24]; int type, pad, tier; double x, z, r; } site[MAP_MAX_SITES];
    int      nriver;
    DPoly    river[8];
    int      nhill;
    DHill    hill[D_HILLS];
    int      ncliff;
    double   cliff[32][3];
    int      nquarry;
    double   quarry[4][4];
    int      nfield;
    double   field[64][5];
    int      nroad;
    int      loot_roads;
    DPoly    road[MAX_ROADS];
    int      nfoot;
    double   foot[8][4];
    int      nhouse;
    struct { int site, type, rot, pad_only; double x, z, lift, style; } house[160];
    uint8_t fixed_lots[MAP_MAX_SITES];
    int      npre;                       /* landmark prefabs (milestone 2): keyword index + arguments */
    struct { int kind, n; double v[12]; } pre[768];
    int      has_walls;
    double   walls[5];
    int      npool, nlounger, numbrella, npier;
    double   pool[8][4], lounger[32][3], umbrella[32][5], pier[8][4];
    int      nterrace, nbox, nfountain, nlamp, nflag, ncourt, ngazebo, nportico;
    double   terrace[8][4], box[128][10], fountain[8][3], lamp[64][2], flag[16][5], court[4][4], gazebo[8][3];
    int      portico[8];
    int      house_index[160];          /* layout building k -> m->houses index (-1 skipped) */
} D;

/* Landmark prefab keywords and their argument counts (min, max). */
enum { PF_PLINTH, PF_CYL, PF_TANK, PF_SILO, PF_CHIMNEY, PF_HELIPAD, PF_ROOFPAD, PF_SAWTOOTH, PF_LANTERN, PF_MAST,
       PF_EXCAVATOR, PF_TRUCK, PF_CRANE, PF_CONTAINER, PF_CRATES, PF_SANDBAGS, PF_DRUMS, PF_BOAT, PF_BARRIER,
       PF_RUIN, PF_RUINTOWER, PF_GRAVEL, PF_CONVEYOR, PF_QUAY, PF_PIPES, PF_CANOPY, PF_PILLAR, PF_STAIRS, PF_PLANKS, PF_HELIDECK, PF_ROOFPANELS, PF_COUNT };
static const struct { const char *name; int lo, hi; } k_pre[PF_COUNT] = {
    { "plinth", 5, 5 }, { "cyl", 10, 11 }, { "tank", 4, 4 }, { "silo", 4, 4 }, { "chimney", 4, 4 }, { "helipad", 3, 3 },
    { "roofpad", 4, 4 }, { "sawtooth", 7, 7 }, { "lantern", 1, 1 }, { "mast", 4, 4 }, { "excavator", 3, 3 },
    { "truck", 6, 6 }, { "crane", 3, 3 }, { "container", 6, 7 }, { "crates", 3, 3 }, { "sandbags", 4, 4 },
    { "drums", 3, 3 }, { "boat", 7, 7 }, { "barrier", 4, 4 }, { "ruin", 6, 6 }, { "ruintower", 4, 4 },
    { "gravel", 4, 4 }, { "conveyor", 5, 5 }, { "quay", 4, 4 }, { "pipes", 5, 5 }, { "canopy", 5, 5 }, { "pillar", 1, 1 },
    { "stairs", 8, 11 }, { "planks", 6, 6 }, { "helideck", 5, 5 }, { "roofpanels", 7, 7 },
};

/* ---- Parsing ------------------------------------------------------------------- */

static int nums(char **tok, int ntok, int from, double *out, int cap)
{
    int n = 0;
    for (int i = from; i < ntok && n < cap; ++i) {
        char *end;
        out[n] = strtod(tok[i], &end);
        if (end == tok[i]) return -1;
        ++n;
    }
    return n;
}

static int read_pgm(const char *path, uint8_t *dst)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "design: cannot open %s\n", path); return 1; }
    int w = 0, h = 0, mx = 0;
    if (fscanf(f, "P5 %d %d %d", &w, &h, &mx) != 3 || w != (int)HM_N || h != (int)HM_N || mx != 255) {
        fprintf(stderr, "design: %s must be a %ux%u 8-bit PGM\n", path, HM_N, HM_N);
        fclose(f);
        return 1;
    }
    fgetc(f);                                         /* the single whitespace after the header */
    const size_t got = fread(dst, 1, HM_N * HM_N, f);
    fclose(f);
    if (got != HM_N * HM_N) { fprintf(stderr, "design: %s is short\n", path); return 1; }
    return 0;
}

int design_load(const char *path)
{
    memset(&D, 0, sizeof D);
    D.seed = 48;
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "design: cannot open %s\n", path); return 1; }
    char line[4096];
    int ln = 0;
    while (fgets(line, sizeof line, f)) {
        ++ln;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[700];
        int nt = 0;
        for (char *t = strtok(line, " \t\r\n"); t && nt < 700; t = strtok(NULL, " \t\r\n")) tok[nt++] = t;
        if (!nt) continue;
        double v[640];
        const char *k = tok[0];
        int bad = 0;
        if (!strcmp(k, "seed") && nt == 2) D.seed = (uint64_t)strtoull(tok[1], NULL, 10);
        else if (!strcmp(k, "water") && nt == 2) snprintf(D.water, sizeof D.water, "%s", tok[1]);
        else if (!strcmp(k, "forest") && nt == 2) snprintf(D.forest, sizeof D.forest, "%s", tok[1]);
        else if (!strcmp(k, "site") && nt == 8 && D.nsite < (int)MAP_MAX_SITES) {
            if (nums(tok, nt, 3, v, 5) != 5) bad = 1;
            else {
                const char *ty = tok[2];
                const int type = !strcmp(ty, "compound") ? (int)MAP_SITE_COMPOUND : !strcmp(ty, "farm") ? (int)MAP_SITE_FARM : (int)MAP_SITE_TOWN;
                D.site[D.nsite].type = type;
                D.site[D.nsite].pad = (int)v[3];
                D.site[D.nsite].tier = (int)v[4];
                D.site[D.nsite].x = v[0]; D.site[D.nsite].z = v[1]; D.site[D.nsite].r = v[2];
                snprintf(D.site[D.nsite].name, sizeof D.site[0].name, "%s", tok[1]);
                if (!strcmp(ty, "special")) D.site[D.nsite].type = -(int)MAP_SITE_TOWN;   /* no automatic houses */
                ++D.nsite;
            }
        } else if (!strcmp(k, "river") && nt >= 6 && D.nriver < 8) {
            const int n = nums(tok, nt, 1, v, 1 + 2 * D_PTS);
            if (n < 5 || !(n & 1)) bad = 1;
            else {
                DPoly *p = &D.river[D.nriver++];
                p->w = v[0];
                p->n = (n - 1) / 2;
                for (int i = 0; i < p->n; ++i) { p->x[i] = v[1 + 2 * i]; p->z[i] = v[2 + 2 * i]; }
            }
        } else if ((!strcmp(k, "hill") && nt == 6) || (!strcmp(k, "ridge") && nt == 8) || (!strcmp(k, "plateau") && nt == 5)) {
            const int n = nums(tok, nt, 1, v, 7);
            if (n < 4 || D.nhill >= D_HILLS) bad = 1;
            else {
                DHill *h = &D.hill[D.nhill++];
                if (k[0] == 'r') { h->x0 = v[0]; h->z0 = v[1]; h->x1 = v[2]; h->z1 = v[3]; h->r = v[4]; h->h = v[5]; h->rock = (int)v[6]; }
                else { h->x0 = h->x1 = v[0]; h->z0 = h->z1 = v[1]; h->r = v[2]; h->h = v[3]; h->rock = k[0] == 'h' ? (int)v[4] : 0; }
                h->plateau = k[0] == 'p';
            }
        } else if (!strcmp(k, "cliff") && nt == 4 && D.ncliff < 32) {
            if (nums(tok, nt, 1, D.cliff[D.ncliff], 3) != 3) bad = 1; else ++D.ncliff;
        } else if (!strcmp(k, "quarry") && nt == 5 && D.nquarry < 4) {
            if (nums(tok, nt, 1, D.quarry[D.nquarry], 4) != 4) bad = 1; else ++D.nquarry;
        } else if (!strcmp(k, "field") && nt == 6 && D.nfield < 64) {
            if (nums(tok, nt, 1, D.field[D.nfield], 5) != 5) bad = 1; else ++D.nfield;
        } else if (!strcmp(k, "end_loot_roads") && nt == 1 && D.nroad && !D.loot_roads) {
            D.loot_roads = D.nroad;
        } else if (!strcmp(k, "road") && nt >= 6 && D.nroad < MAX_ROADS) {
            const int n = nums(tok, nt, 2, v, 2 * D_PTS);
            if (n < 4 || (n & 1)) bad = 1;
            else {
                DPoly *p = &D.road[D.nroad++];
                p->asphalt = !strcmp(tok[1], "asphalt");
                p->n = n / 2;
                for (int i = 0; i < p->n; ++i) { p->x[i] = v[2 * i]; p->z[i] = v[2 * i + 1]; }
            }
        } else if (!strcmp(k, "footbridge") && nt == 5 && D.nfoot < 8) {
            if (nums(tok, nt, 1, D.foot[D.nfoot], 4) != 4) bad = 1; else ++D.nfoot;
        } else if (((!strcmp(k, "house") && (nt == 6 || nt == 7)) || (!strcmp(k,"lot") && nt == 7) ||
                    (!strcmp(k, "housepad") && nt == 6)) && D.nhouse < 160) {
            const int lot = !strcmp(k,"lot");
            if (nums(tok, nt, 1, v, 6) != nt - 1 ||
                (lot && (v[0] < 0 || v[0] >= D.nsite || v[5] < 0 || v[5] >= 1))) bad = 1;
            else {
                D.house[D.nhouse].site = (int)v[0]; D.house[D.nhouse].type = (int)v[1];
                D.house[D.nhouse].x = v[2]; D.house[D.nhouse].z = v[3]; D.house[D.nhouse].rot = (int)v[4] & 3;
                D.house[D.nhouse].lift = !lot && nt == 7 ? v[5] : 0.0;
                D.house[D.nhouse].style = lot ? v[5] : -1.0;
                D.house[D.nhouse].pad_only = !strcmp(k, "housepad");
                if (lot) D.fixed_lots[(int)v[0]] = 1;
                ++D.nhouse;
            }
        } else if (!strcmp(k, "walls") && (nt == 5 || nt == 6)) {
            if (nums(tok, nt, 1, D.walls, 5) != nt-1) bad = 1; else D.has_walls = 1;
        } else if (!strcmp(k, "pool") && nt == 5 && D.npool < 8) {
            if (nums(tok, nt, 1, D.pool[D.npool], 4) != 4) bad = 1; else ++D.npool;
        } else if (!strcmp(k, "lounger") && nt == 4 && D.nlounger < 32) {
            if (nums(tok, nt, 1, D.lounger[D.nlounger], 3) != 3) bad = 1; else ++D.nlounger;
        } else if (!strcmp(k, "umbrella") && nt == 6 && D.numbrella < 32) {
            if (nums(tok, nt, 1, D.umbrella[D.numbrella], 5) != 5) bad = 1; else ++D.numbrella;
        } else if (!strcmp(k, "pier") && nt == 5 && D.npier < 8) {
            if (nums(tok, nt, 1, D.pier[D.npier], 4) != 4) bad = 1; else ++D.npier;
        } else if (!strcmp(k, "terrace") && nt == 5 && D.nterrace < 8) {
            if (nums(tok, nt, 1, D.terrace[D.nterrace], 4) != 4) bad = 1; else ++D.nterrace;
        } else if (!strcmp(k, "box") && nt == 11 && D.nbox < 128) {
            if (nums(tok, nt, 1, D.box[D.nbox], 10) != 10) bad = 1; else ++D.nbox;
        } else if (!strcmp(k, "fountain") && nt == 4 && D.nfountain < 8) {
            if (nums(tok, nt, 1, D.fountain[D.nfountain], 3) != 3) bad = 1; else ++D.nfountain;
        } else if (!strcmp(k, "lamp") && nt == 3 && D.nlamp < 64) {
            if (nums(tok, nt, 1, D.lamp[D.nlamp], 2) != 2) bad = 1; else ++D.nlamp;
        } else if (!strcmp(k, "flag") && nt == 6 && D.nflag < 16) {
            if (nums(tok, nt, 1, D.flag[D.nflag], 5) != 5) bad = 1; else ++D.nflag;
        } else if (!strcmp(k, "court") && nt == 5 && D.ncourt < 4) {
            if (nums(tok, nt, 1, D.court[D.ncourt], 4) != 4) bad = 1; else ++D.ncourt;
        } else if (!strcmp(k, "gazebo") && nt == 4 && D.ngazebo < 8) {
            if (nums(tok, nt, 1, D.gazebo[D.ngazebo], 3) != 3) bad = 1; else ++D.ngazebo;
        } else if (!strcmp(k, "portico") && nt == 2 && D.nportico < 8) {
            if (nums(tok, nt, 1, v, 1) != 1) bad = 1; else D.portico[D.nportico++] = (int)v[0];
        } else {
            int pf = -1;
            for (int q = 0; q < PF_COUNT; ++q) if (!strcmp(k, k_pre[q].name)) pf = q;
            if (pf < 0 || nt - 1 < k_pre[pf].lo || nt - 1 > k_pre[pf].hi || D.npre >= 768) bad = 1;
            else if (nums(tok, nt, 1, D.pre[D.npre].v, 12) != nt - 1) bad = 1;
            else { D.pre[D.npre].kind = pf; D.pre[D.npre].n = nt - 1; ++D.npre; }
        }
        if (bad) { fprintf(stderr, "design: %s line %d: cannot read '%s'\n", path, ln, k); fclose(f); return 1; }
    }
    fclose(f);
    if (!D.water[0] || !D.forest[0] || D.nsite < 2) { fprintf(stderr, "design: needs water, forest and sites\n"); return 1; }
    return 0;
}

/* ---- Helpers ---------------------------------------------------------------------- */

static double seg_dist(double px, double pz, double ax, double az, double bx, double bz)
{
    const double sx = bx - ax, sz = bz - az, l2 = sx * sx + sz * sz;
    const double t = l2 > 0.0 ? clampd(((px - ax) * sx + (pz - az) * sz) / l2, 0.0, 1.0) : 0.0;
    const double dx = px - ax - sx * t, dz = pz - az - sz * t;
    return sqrt(dx * dx + dz * dz);
}

/* Chamfer distance (metres) from every sample to the nearest sample where src != 0. */
static void distance_to(const uint8_t *src, double *out)
{
    const double a = HM_STEP_M, b = HM_STEP_M * sqrt(2.0);
    for (int i = 0; i < HM_N * HM_N; ++i) out[i] = src[i] ? 0.0 : 1e9;
    for (int z = 0; z < HM_N; ++z)
        for (int x = 0; x < HM_N; ++x) {
            double *d = &out[z * HM_N + x];
            if (x > 0 && d[-1] + a < *d) *d = d[-1] + a;
            if (z > 0) {
                const double *u = d - HM_N;
                if (u[0] + a < *d) *d = u[0] + a;
                if (x > 0 && u[-1] + b < *d) *d = u[-1] + b;
                if (x + 1 < HM_N && u[1] + b < *d) *d = u[1] + b;
            }
        }
    for (int z = HM_N - 1; z >= 0; --z)
        for (int x = HM_N - 1; x >= 0; --x) {
            double *d = &out[z * HM_N + x];
            if (x + 1 < HM_N && d[1] + a < *d) *d = d[1] + a;
            if (z + 1 < HM_N) {
                const double *u = d + HM_N;
                if (u[0] + a < *d) *d = u[0] + a;
                if (x + 1 < HM_N && u[1] + b < *d) *d = u[1] + b;
                if (x > 0 && u[-1] + b < *d) *d = u[-1] + b;
            }
        }
}

static double bump(double t) { if (t >= 1.0) return 0.0; const double u = 1.0 - t * t; return u * u; }

/* Fractal value noise in [0,1] (noise2 is unit-lattice value noise). */
static double fbm(double x, double z, double wl, int oct, uint32_t salt)
{
    double s = 0.0, amp = 1.0, norm = 0.0, f = 1.0 / wl;
    for (int o = 0; o < oct; ++o) {
        s += noise2(x * f, z * f, salt + (uint32_t)o * 0x9E37u) * amp;
        norm += amp; amp *= 0.5; f *= 2.0;
    }
    return s / norm;
}

/* ---- Terrain ----------------------------------------------------------------------- */

static void terrain(Map *m)
{
    static uint8_t wet[HM_N * HM_N], dry[HM_N * HM_N];
    static double dl[HM_N * HM_N], dw[HM_N * HM_N], dli[HM_N * HM_N];
    /* Rivers drawn as channels join the traced pieces across the bridges. */
    for (int r = 0; r < D.nriver; ++r) {
        const DPoly *p = &D.river[r];
        for (int i = 0; i + 1 < p->n; ++i) {
            const double hw = p->w * 0.5, ex = hw + 2.0;
            const double x0 = (p->x[i] < p->x[i + 1] ? p->x[i] : p->x[i + 1]) - ex, x1 = (p->x[i] > p->x[i + 1] ? p->x[i] : p->x[i + 1]) + ex;
            const double z0 = (p->z[i] < p->z[i + 1] ? p->z[i] : p->z[i + 1]) - ex, z1 = (p->z[i] > p->z[i + 1] ? p->z[i] : p->z[i + 1]) + ex;
            for (int zi = (int)(z0 / HM_STEP_M); zi <= (int)(z1 / HM_STEP_M) + 1; ++zi)
                for (int xi = (int)(x0 / HM_STEP_M); xi <= (int)(x1 / HM_STEP_M) + 1; ++xi) {
                    if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N) continue;
                    uint8_t *c = &m->wclass[zi * HM_N + xi];
                    if (*c == 0 && seg_dist(xi * HM_STEP_M, zi * HM_STEP_M, p->x[i], p->z[i], p->x[i + 1], p->z[i + 1]) < hw) *c = 3;
                }
        }
    }
    for (int i = 0; i < HM_N * HM_N; ++i) { wet[i] = m->wclass[i] != 0; dry[i] = !wet[i]; }
    distance_to(wet, dl);                             /* land: metres to the nearest water */
    distance_to(dry, dw);                             /* water: metres to the shore */
    for (int i = 0; i < HM_N * HM_N; ++i) wet[i] = m->wclass[i] >= 2;
    distance_to(wet, dli);                            /* land: metres to the nearest inland water */
    const uint32_t salt = (uint32_t)baker_stream_seed(m->seed, FEAT_TERRAIN);
    for (int zi = 0; zi < HM_N; ++zi)
        for (int xi = 0; xi < HM_N; ++xi) {
            const int i = zi * HM_N + xi;
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
            const int c = m->wclass[i];
            double h;
            if (c) {
                const double d = dw[i];
                switch (c) {
                case 1:  h = MAP_SEA_LEVEL_M - (0.4 + 6.1 * smooth01(d / 34.0)); break;
                case 2:  h = MAP_SEA_LEVEL_M - (0.4 + 3.4 * smooth01(d / 18.0)); break;
                case 3:  h = MAP_SEA_LEVEL_M - (0.35 + 0.55 * smooth01(d / 3.0)); break;
                default: h = MAP_SEA_LEVEL_M - (0.3 + 0.55 * smooth01(d / 4.0)); break;
                }
                m->h[i] = h;
                continue;
            }
            const double d = dl[i];
            h = MAP_SEA_LEVEL_M + 0.45 + 5.0 * smooth01(d / 70.0) + 3.0 * smooth01(d / 220.0);
            h += 1.1 * smooth01(dli[i] / 7.0);               /* inland banks: no sand strip along rivers and the lake */
            h += (fbm(x, z, 170.0, 3, salt) - 0.5) * 5.0 * smooth01(d / 45.0);
            h += (fbm(x, z, 40.0, 2, salt + 77u) - 0.5) * 1.2 * smooth01(d / 18.0);
            /* Cliffs: a steep wall up from the sea inside the listed circles. */
            double cw = 0.0;
            for (int k = 0; k < D.ncliff; ++k) {
                const double dx = x - D.cliff[k][0], dz = z - D.cliff[k][1], dd = sqrt(dx * dx + dz * dz);
                const double w = smooth01((D.cliff[k][2] - dd) / 30.0);
                if (w > cw) cw = w;
            }
            if (cw > 0.0) h += cw * (9.0 + 4.0 * fbm(x, z, 60.0, 2, salt + 5u)) * (smooth01(d / 16.0) - smooth01((d - 30.0) / 130.0));
            /* Hills, ridges, plateaus. */
            double rk = 0.0;
            for (int k = 0; k < D.nhill; ++k) {
                const DHill *hl = &D.hill[k];
                const double dd = seg_dist(x, z, hl->x0, hl->z0, hl->x1, hl->z1);
                if (dd >= hl->r * 1.2) continue;
                if (hl->plateau) {
                    h += hl->h * smooth01((hl->r * 1.2 - dd) / (hl->r * 0.9)) * (0.94 + 0.12 * fbm(x, z, 30.0, 2, salt + 9u));
                } else {
                    const double n = hl->rock ? 0.75 + 0.5 * fbm(x, z, 22.0, 3, salt + 13u) : 1.0;
                    const double bh = hl->h * bump(dd / hl->r) * n;
                    h += bh;
                    if (hl->rock) {
                        const double top = clampd((bump(dd / hl->r) - 0.35) / 0.4, 0.0, 1.0);
                        if (top > rk) rk = top;
                    }
                }
            }
            /* Quarry: terraced pit, 4 benches down to a floor 3 m above the sea; raised rim. */
            for (int k = 0; k < D.nquarry; ++k) {
                const double dx = (x - D.quarry[k][0]) / D.quarry[k][2], dz = (z - D.quarry[k][1]) / D.quarry[k][3];
                const double e = sqrt(dx * dx + dz * dz);
                if (e < 1.25) h += 3.0 * bump((e - 1.05) / 0.2 < 0.0 ? -(e - 1.05) / 0.2 : (e - 1.05) / 0.2);
                if (e < 1.0) {
                    const double floor_y = MAP_SEA_LEVEL_M + 3.0;
                    double prof = 0.0;
                    if (e > 0.5) {
                        const double t = (e - 0.5) / 0.5 * 4.0;
                        const int step = (int)t;
                        prof = (step + smooth01((t - step - 0.62) / 0.38)) / 4.0;
                    }
                    h = floor_y + (h - floor_y) * prof;
                    rk = 0.0;
                }
            }
            m->h[i] = h;
            m->rocky[i] = (uint8_t)(rk * 255.0 + 0.5);
        }
    /* Shores: land right at the water never dips below it. */
    for (int i = 0; i < HM_N * HM_N; ++i)
        if (!m->wclass[i] && m->h[i] < MAP_SEA_LEVEL_M + 0.3) m->h[i] = MAP_SEA_LEVEL_M + 0.3;
}

/* ---- Props ------------------------------------------------------------------------- */

static Deco *deco(Map *m, double x0, double z0, double x1, double z1, double y0, double y1, double r, double g, double b,
                  uint8_t flags, int small)
{
    if (m->ndecos >= MAX_DECOS) return NULL;
    Deco *d = &m->decos[m->ndecos++];
    memset(d, 0, sizeof *d);
    d->x0 = x0; d->z0 = z0; d->x1 = x1; d->z1 = z1; d->y0 = y0; d->y1 = y1;
    d->rgb[0] = r; d->rgb[1] = g; d->rgb[2] = b;
    d->flags = flags; d->small = (uint8_t)small;
    return d;
}

/* Vertical frustum deco (n sides; r1 = 0 makes a cone). */
static Deco *cyl(Map *m, double x, double z, double r0, double r1, double y0, double y1, double r, double g, double b,
                 uint8_t flags, int small, int n)
{
    Deco *d = deco(m, x, z, x, z, y0, y1, r, g, b, flags, small);
    if (d) { d->shape = DECO_CYL; d->r0 = r0; d->r1 = r1; d->nseg = (uint8_t)n; }
    return d;
}

/* Box in a local frame at (cx, cz) turned by rot degrees (local +x towards world +z): an axis-aligned deco when the
 * turn is a multiple of 90 degrees, else an oriented box (its collider is the bounding box). */
static Deco *lbox(Map *m, double cx, double cz, double rot, double lx0, double lz0, double lx1, double lz1,
                  double y0, double y1, double r, double g, double b, uint8_t flags, int small)
{
    const double a = rot * 3.14159265358979 / 180.0, c = cos(a), s = sin(a);
    const double lcx = 0.5 * (lx0 + lx1), lcz = 0.5 * (lz0 + lz1), hx = 0.5 * (lx1 - lx0), hz = 0.5 * (lz1 - lz0);
    const double wx = cx + lcx * c - lcz * s, wz = cz + lcx * s + lcz * c;
    if (fabs(s) < 1e-6 || fabs(c) < 1e-6) {
        const double ex = fabs(c) > 0.5 ? hx : hz, ez = fabs(c) > 0.5 ? hz : hx;
        return deco(m, wx - ex, wz - ez, wx + ex, wz + ez, y0, y1, r, g, b, flags, small);
    }
    Deco *d = deco(m, wx - hx * c, wz - hx * s, wx + hx * c, wz + hx * s, y0, y1, r, g, b, flags, small);
    if (d) { d->shape = DECO_OBOX; d->r0 = hz; }
    return d;
}

/* Tilted beam in the same local frame as lbox: (lx, y, lz) to (lx, y, lz), half width hw, half height hh. */
static Deco *lbeam(Map *m, double cx, double cz, double rot, double lx0, double y0, double lz0, double lx1, double y1,
                   double lz1, double hw, double hh, double r, double g, double b, int small)
{
    const double a = rot * 3.14159265358979 / 180.0, c = cos(a), s = sin(a);
    Deco *d = deco(m, cx + lx0 * c - lz0 * s, cz + lx0 * s + lz0 * c, cx + lx1 * c - lz1 * s, cz + lx1 * s + lz1 * c,
                   y0, y1, r, g, b, 0, small);
    if (d) { d->shape = DECO_BEAM; d->r0 = hw; d->r1 = hh; }
    return d;
}

static void finish(Deco *d, uint8_t material)
{
    if (d) d->finish = material;
}

/* Deterministic hash in 0..1 for procedural props (ruins). */
static double hash01(double x, double z, int k)
{
    uint64_t h = (uint64_t)(int64_t)(x * 16.0) * 0x9E3779B97F4A7C15ull ^ (uint64_t)(int64_t)(z * 16.0) * 0xC2B2AE3D27D4EB4Full
                 ^ (uint64_t)(k + 1) * 0x165667B19E3779F9ull;
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29;
    return (double)(h >> 11) / 9007199254740992.0;
}

/* Lowest and highest ground over a rectangle (corners + centre). */
static void ground_span(const Map *m, double x0, double z0, double x1, double z1, double *lo, double *hi)
{
    const double px[5] = { x0, x1, x0, x1, 0.5 * (x0 + x1) }, pz[5] = { z0, z0, z1, z1, 0.5 * (z0 + z1) };
    *lo = 1e9; *hi = -1e9;
    for (int k = 0; k < 5; ++k) {
        const double h = h_bilinear(m, px[k], pz[k]);
        if (h < *lo) *lo = h;
        if (h > *hi) *hi = h;
    }
}

/* Flattens the dry ground in a rectangle to its mean height (6 m blend outside). */
static void terrace(Map *m, const double *r)
{
    double sum = 0.0;
    int n = 0;
    for (int zi = (int)(r[1] / HM_STEP_M); zi <= (int)(r[3] / HM_STEP_M); ++zi)
        for (int xi = (int)(r[0] / HM_STEP_M); xi <= (int)(r[2] / HM_STEP_M); ++xi)
            if (!m->wclass[zi * HM_N + xi]) { sum += m->h[zi * HM_N + xi]; ++n; }
    if (!n) return;
    const double y = sum / n, blend = 6.0;
    for (int zi = (int)((r[1] - blend) / HM_STEP_M); zi <= (int)((r[3] + blend) / HM_STEP_M) + 1; ++zi)
        for (int xi = (int)((r[0] - blend) / HM_STEP_M); xi <= (int)((r[2] + blend) / HM_STEP_M) + 1; ++xi) {
            if (xi < 0 || zi < 0 || xi >= HM_N || zi >= HM_N || m->wclass[zi * HM_N + xi]) continue;
            const double x = xi * HM_STEP_M, z = zi * HM_STEP_M;
            const double ex = x < r[0] ? r[0] - x : (x > r[2] ? x - r[2] : 0.0), ez = z < r[1] ? r[1] - z : (z > r[3] ? z - r[3] : 0.0);
            const double d = sqrt(ex * ex + ez * ez);
            if (d >= blend) continue;
            const double w = d <= 0.0 ? 1.0 : smooth01((blend - d) / blend);
            m->h[zi * HM_N + xi] += (y - m->h[zi * HM_N + xi]) * w;
        }
}

/* House-local rectangle (x0..x1 along the front, z0..z1 back from the front wall centre line) -> world AABB. */
static void house_rect(const House *h, double lx0, double lz0, double lx1, double lz1, double out[4])
{
    double ax, az, bx, bz;
    house_to_world(h, lx0, lz0, &ax, &az);
    house_to_world(h, lx1, lz1, &bx, &bz);
    out[0] = ax < bx ? ax : bx; out[2] = ax < bx ? bx : ax;
    out[1] = az < bz ? az : bz; out[3] = az < bz ? bz : az;
}

static void landmarks(Map *m);

static void props(Map *m)
{
    const uint8_t solid = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA;
    for (int k = 0; k < D.nbox; ++k) {                   /* generic box: heights above the lowest ground under it */
        const double *b = D.box[k];
        double lo, hi;
        ground_span(m, b[0], b[1], b[2], b[3], &lo, &hi);
        const uint8_t fl = b[9] >= 2.0 ? (uint8_t)(solid | MAP_COLL_FLOOR) : (b[9] >= 1.0 ? solid : 0);
        deco(m, b[0], b[1], b[2], b[3], lo + b[4], lo + b[5], b[6], b[7], b[8], fl, (b[2] - b[0]) < 1.0 || (b[3] - b[1]) < 1.0);
    }
    for (int k = 0; k < D.nfountain; ++k) {              /* fountain: basin, water, pedestal, bowl, spout */
        const double x = D.fountain[k][0], z = D.fountain[k][1], r = D.fountain[k][2], t = 0.35;
        double lo, hi;
        ground_span(m, x - r, z - r, x + r, z + r, &lo, &hi);
        const double b0 = lo - 0.3, top = hi + 0.55;
        const uint8_t stand = (uint8_t)(solid | MAP_COLL_FLOOR);   /* user: stand on the rim, pedestal and bowl */
        deco(m, x - r, z - r, x + r, z - r + t, b0, top, 0xDA, 0xD5, 0xC6, stand, 0);
        deco(m, x - r, z + r - t, x + r, z + r, b0, top, 0xDA, 0xD5, 0xC6, stand, 0);
        deco(m, x - r, z - r + t, x - r + t, z + r - t, b0, top, 0xDA, 0xD5, 0xC6, stand, 0);
        deco(m, x + r - t, z - r + t, x + r, z + r - t, b0, top, 0xDA, 0xD5, 0xC6, stand, 0);
        deco(m, x - r + t, z - r + t, x + r - t, z + r - t, b0, top - 0.12, 0x46, 0xAE, 0xCE, 0, 0);
        deco(m, x - r + t, z - r + t, x + r - t, z + r - t, b0, top - 0.22, 0, 0, 0, stand, 0)->shape = DECO_HIDDEN;   /* wade: feet just under the water */
        deco(m, x - 0.35, z - 0.35, x + 0.35, z + 0.35, top - 0.12, top + 1.1, 0xE2, 0xDD, 0xD0, stand, 1);
        deco(m, x - 0.8, z - 0.8, x + 0.8, z + 0.8, top + 1.1, top + 1.3, 0xE2, 0xDD, 0xD0, stand, 0);
        deco(m, x - 0.6, z - 0.6, x + 0.6, z + 0.6, top + 1.3, top + 1.34, 0x5A, 0xBE, 0xDA, 0, 0);
        deco(m, x - 0.12, z - 0.12, x + 0.12, z + 0.12, top + 1.3, top + 2.1, 0x9C, 0xD8, 0xEA, 0, 1);
    }
    for (int k = 0; k < D.nlamp; ++k) {                  /* lamp post */
        const double x = D.lamp[k][0], z = D.lamp[k][1], y = h_bilinear(m, x, z);
        deco(m, x - 0.07, z - 0.07, x + 0.07, z + 0.07, y - 0.2, y + 3.1, 0x3A, 0x3C, 0x3E, MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
        deco(m, x - 0.22, z - 0.22, x + 0.22, z + 0.22, y + 3.0, y + 3.4, 0xFF, 0xF0, 0xC8, 0, 1);
    }
    for (int k = 0; k < D.nflag; ++k) {                  /* flagpole + flag (along +x) */
        const double x = D.flag[k][0], z = D.flag[k][1], y = h_bilinear(m, x, z);
        deco(m, x - 0.06, z - 0.06, x + 0.06, z + 0.06, y - 0.2, y + 7.5, 0xE6, 0xE6, 0xE6, MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
        deco(m, x + 0.06, z - 0.03, x + 1.9, z + 0.03, y + 6.2, y + 7.4, D.flag[k][2], D.flag[k][3], D.flag[k][4], 0, 1);
    }
    for (int k = 0; k < D.ncourt; ++k) {                 /* tennis court: surface, lines, net (across the long side) */
        const double *c = D.court[k];
        double lo, hi;
        ground_span(m, c[0], c[1], c[2], c[3], &lo, &hi);
        const double y = hi + 0.05, lw = 0.1;
        deco(m, c[0] - 1.0, c[1] - 1.0, c[2] + 1.0, c[3] + 1.0, lo - 0.3, y, 0x4E, 0x7E, 0x5A, 0, 0);
        deco(m, c[0], c[1], c[2], c[1] + lw, y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);
        deco(m, c[0], c[3] - lw, c[2], c[3], y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);
        deco(m, c[0], c[1], c[0] + lw, c[3], y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);
        deco(m, c[2] - lw, c[1], c[2], c[3], y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);
        const double mx = 0.5 * (c[0] + c[2]), mz = 0.5 * (c[1] + c[3]);
        if (c[2] - c[0] >= c[3] - c[1]) {
            deco(m, c[0], mz - lw * 0.5, c[2], mz + lw * 0.5, y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);   /* centre service line */
            deco(m, mx - 0.04, c[1] - 0.5, mx + 0.04, c[3] + 0.5, y, y + 1.0, 0x22, 0x24, 0x26, MAP_COLL_MOVE, 0);   /* net */
        } else {
            deco(m, mx - lw * 0.5, c[1], mx + lw * 0.5, c[3], y, y + 0.02, 0xF0, 0xF0, 0xF0, 0, 0);
            deco(m, c[0] - 0.5, mz - 0.04, c[2] + 0.5, mz + 0.04, y, y + 1.0, 0x22, 0x24, 0x26, MAP_COLL_MOVE, 0);
        }
    }
    for (int k = 0; k < D.ngazebo; ++k) {                /* gazebo: deck, 4 posts, stepped roof */
        const double x = D.gazebo[k][0], z = D.gazebo[k][1], h = D.gazebo[k][2] * 0.5;
        double lo, hi;
        ground_span(m, x - h, z - h, x + h, z + h, &lo, &hi);
        const double fy = hi + 0.3;
        deco(m, x - h, z - h, x + h, z + h, lo - 0.3, fy, 0x9A, 0x74, 0x4E, (uint8_t)(solid | MAP_COLL_FLOOR), 0);
        for (int q = 0; q < 4; ++q) {
            const double px = x + ((q & 1) ? h - 0.3 : -h + 0.3), pz = z + ((q & 2) ? h - 0.3 : -h + 0.3);
            deco(m, px - 0.12, pz - 0.12, px + 0.12, pz + 0.12, fy, fy + 2.6, 0xF2, 0xEE, 0xE4, MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
        }
        deco(m, x - h - 0.4, z - h - 0.4, x + h + 0.4, z + h + 0.4, fy + 2.6, fy + 2.8, 0x8A, 0x3F, 0x2A, solid, 0);
        deco(m, x - h * 0.6, z - h * 0.6, x + h * 0.6, z + h * 0.6, fy + 2.8, fy + 3.2, 0x8A, 0x3F, 0x2A, 0, 0);
        deco(m, x - h * 0.25, z - h * 0.25, x + h * 0.25, z + h * 0.25, fy + 3.2, fy + 3.5, 0x8A, 0x3F, 0x2A, 0, 1);
    }
    for (int k = 0; k < D.nportico; ++k) {               /* portico: columns + a walkable balcony with a balustrade */
        const int li = D.portico[k];
        if (li < 0 || li >= D.nhouse || D.house_index[li] < 0) continue;
        const House *h = &m->houses[D.house_index[li]];
        const double fz = -h->d * 0.5, deep = 3.4, half = 7.6, y0 = h->y, top = h->y + k_btypes[h->type].h;
        double r[4];
        for (int c = 0; c < 4; ++c) {
            static const double cxs[4] = { -7.0, -3.4, 3.4, 7.0 };
            house_rect(h, cxs[c] - 0.3, fz - deep + 0.3, cxs[c] + 0.3, fz - deep + 0.9, r);
            deco(m, r[0], r[1], r[2], r[3], y0 - 0.3, top - 0.25, 0xF4, 0xF0, 0xE6, solid, 0);
        }
        house_rect(h, -half, fz - deep, half, fz - 0.15, r);
        deco(m, r[0], r[1], r[2], r[3], top - 0.25, top + 0.05, 0xEC, 0xE6, 0xD8, (uint8_t)(solid | MAP_COLL_FLOOR), 0);
        house_rect(h, -half, fz - deep, half, fz - deep + 0.18, r);           /* balustrade: front and both ends */
        deco(m, r[0], r[1], r[2], r[3], top + 0.05, top + 1.0, 0xF4, 0xF0, 0xE6, MAP_COLL_MOVE | MAP_COLL_SHOT, 0);
        house_rect(h, -half, fz - deep, -half + 0.18, fz - 0.15, r);
        deco(m, r[0], r[1], r[2], r[3], top + 0.05, top + 1.0, 0xF4, 0xF0, 0xE6, MAP_COLL_MOVE | MAP_COLL_SHOT, 0);
        house_rect(h, half - 0.18, fz - deep, half, fz - 0.15, r);
        deco(m, r[0], r[1], r[2], r[3], top + 0.05, top + 1.0, 0xF4, 0xF0, 0xE6, MAP_COLL_MOVE | MAP_COLL_SHOT, 0);
        house_rect(h, -2.0, fz - deep - 2.0, 2.0, fz - deep, r);               /* entrance steps */
        double lo, hi;
        ground_span(m, r[0], r[1], r[2], r[3], &lo, &hi);
        deco(m, r[0], r[1], r[2], r[3], lo - 0.3, y0 - 0.02, 0xE0, 0xDA, 0xCC, (uint8_t)(solid | MAP_COLL_FLOOR), 0);
    }
    for (int k = 0; k < D.npool; ++k) {                  /* raised pool: tiled rim round blue water */
        const double cx = D.pool[k][0], cz = D.pool[k][1], hw = D.pool[k][2] * 0.5, hd = D.pool[k][3] * 0.5, t = 0.35;
        double lo, hi;
        ground_span(m, cx - hw - t, cz - hd - t, cx + hw + t, cz + hd + t, &lo, &hi);
        const double base = lo - 0.3, top = hi + 0.6;
        const uint8_t stand = (uint8_t)(solid | MAP_COLL_FLOOR);   /* user: stand on the rim and in the water */
        deco(m, cx - hw - t, cz - hd - t, cx + hw + t, cz - hd, base, top, 0xD8, 0xD4, 0xC8, stand, 0);
        deco(m, cx - hw - t, cz + hd, cx + hw + t, cz + hd + t, base, top, 0xD8, 0xD4, 0xC8, stand, 0);
        deco(m, cx - hw - t, cz - hd, cx - hw, cz + hd, base, top, 0xD8, 0xD4, 0xC8, stand, 0);
        deco(m, cx + hw, cz - hd, cx + hw + t, cz + hd, base, top, 0xD8, 0xD4, 0xC8, stand, 0);
        deco(m, cx - hw, cz - hd, cx + hw, cz + hd, base, top - 0.12, 0x3E, 0xA8, 0xC8, 0, 0);
        deco(m, cx - hw, cz - hd, cx + hw, cz + hd, base, top - 0.22, 0, 0, 0, stand, 0)->shape = DECO_HIDDEN;   /* wade: feet just under the water */
    }
    for (int k = 0; k < D.nlounger; ++k) {               /* sun lounger: frame + raised back (ROT 0: along z, back north) */
        const double x = D.lounger[k][0], z = D.lounger[k][1];
        const int along_x = (int)D.lounger[k][2] & 1;
        const double hl = 0.95, hw = 0.35, y = h_bilinear(m, x, z);
        if (along_x) {
            deco(m, x - hl, z - hw, x + hl, z + hw, y - 0.1, y + 0.35, 0xEE, 0xEA, 0xE0, 0, 1);
            deco(m, x - hl, z - hw, x - hl + 0.35, z + hw, y + 0.35, y + 0.8, 0xEE, 0xEA, 0xE0, 0, 1);
        } else {
            deco(m, x - hw, z - hl, x + hw, z + hl, y - 0.1, y + 0.35, 0xEE, 0xEA, 0xE0, 0, 1);
            deco(m, x - hw, z - hl, x + hw, z - hl + 0.35, y + 0.35, y + 0.8, 0xEE, 0xEA, 0xE0, 0, 1);
        }
    }
    for (int k = 0; k < D.numbrella; ++k) {              /* beach umbrella: pole + square canopy */
        const double x = D.umbrella[k][0], z = D.umbrella[k][1], y = h_bilinear(m, x, z);
        deco(m, x - 0.05, z - 0.05, x + 0.05, z + 0.05, y - 0.2, y + 2.3, 0xE0, 0xE0, 0xE0, 0, 1);
        deco(m, x - 1.2, z - 1.2, x + 1.2, z + 1.2, y + 2.2, y + 2.35, D.umbrella[k][2], D.umbrella[k][3], D.umbrella[k][4], 0, 0);
    }
    for (int k = 0; k < D.npier && m->nbridges < MAX_BRIDGES; ++k) {   /* jetty: a footbridge open at the water end */
        Bridge *b = &m->bridges[m->nbridges++];
        b->x0 = D.pier[k][0]; b->z0 = D.pier[k][1]; b->x1 = D.pier[k][2]; b->z1 = D.pier[k][3];
        b->y = MAP_SEA_LEVEL_M + 0.75; b->half_w = 1.4; b->foot = 1; b->pier = 1;
        double tx = b->x0 - b->x1, tz = b->z0 - b->z1;
        const double l = sqrt(tx * tx + tz * tz);
        tx /= l; tz /= l;
        for (int q = 0; q < 60 && h_bilinear(m, b->x0, b->z0) < b->y - 0.12; ++q) { b->x0 += tx * 0.5; b->z0 += tz * 0.5; }
    }
    landmarks(m);
}

/* ---- Landmarks (milestone 2): prefabs listed in the layout ---------------------------------- */

#define SOLID_  (MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA)
#define FLOOR_  (MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA | MAP_COLL_FLOOR)
#define RGB_(c) (double)((c) >> 16 & 255), (double)((c) >> 8 & 255), (double)((c) & 255)

static const House *layout_house(const Map *m, double li)
{
    const int k = (int)li;
    if (k < 0 || k >= D.nhouse || D.house_index[k] < 0) return NULL;
    return &m->houses[D.house_index[k]];
}
static double house_top(const House *h) { return k_btypes[h->type].h * k_btypes[h->type].storeys; }

/* Helipad graphics centred at (x, z) on a surface at y (no colliders: under a step high). */
static void helipad_at(Map *m, double x, double z, double r, double y)
{
    cyl(m, x, z, r, r, y - 0.25, y + 0.06, RGB_(0x4E504E), 0, 0, 8);
    cyl(m, x, z, r * 0.84, r * 0.84, y + 0.06, y + 0.08, RGB_(0xE6DEB8), 0, 1, 8);
    cyl(m, x, z, r * 0.76, r * 0.76, y + 0.08, y + 0.10, RGB_(0x4E504E), 0, 1, 8);
    const double hh = r * 0.42, hw = r * 0.3, t = r * 0.09;
    deco(m, x - hw - t, z - hh, x - hw + t, z + hh, y + 0.10, y + 0.12, RGB_(0xF0F0EA), 0, 1);
    deco(m, x + hw - t, z - hh, x + hw + t, z + hh, y + 0.10, y + 0.12, RGB_(0xF0F0EA), 0, 1);
    deco(m, x - hw, z - t, x + hw, z + t, y + 0.10, y + 0.12, RGB_(0xF0F0EA), 0, 1);
    for (int q = 0; q < 4; ++q) {
        const double px = x + ((q & 1) ? r * 0.72 : -r * 0.72), pz = z + ((q & 2) ? r * 0.72 : -r * 0.72);
        deco(m, px - 0.15, pz - 0.15, px + 0.15, pz + 0.15, y + 0.06, y + 0.3, RGB_(0xF0A030), 0, 1);
    }
}

static void landmarks(Map *m)
{
    for (int k = 0; k < D.npre; ++k) {
        const double *v = D.pre[k].v;
        switch (D.pre[k].kind) {
        case PF_PLINTH: {                    /* X0 Z0 X1 Z1 HOUSE#: a solid podium up to that building's floor (stairs separate) */
            const House *h = layout_house(m, v[4]);
            if (!h) break;
            double lo, hi;
            ground_span(m, v[0], v[1], v[2], v[3], &lo, &hi);
            deco(m, v[0], v[1], v[2], v[3], lo - 0.4, h->y, RGB_(0xA4A29A), FLOOR_, 0);
            break;
        }
        case PF_STAIRS: {                    /* HOUSE# LX0 LZ0 LX1 LZ1 Y0 Y1 DIR [R G B]: a flight in house-local terms, 0.2 m rises */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double r[4];
            house_rect(h, v[1], v[2], v[3], v[4], r);
            int n = (int)((v[6] - v[5]) / 0.2 + 0.5);
            if (n < 1) n = 1;
            if (n > 255) n = 255;
            const int big = D.pre[k].n > 10;
            Deco *d = deco(m, r[0], r[1], r[2], r[3], h->y + v[5], h->y + v[6], big ? v[8] : 0xA2, big ? v[9] : 0x9F, big ? v[10] : 0x96,
                           (uint8_t)(MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_FLOOR), 1);
            if (d) { d->shape = DECO_STAIR; d->nseg = (uint8_t)n; d->dir = (uint8_t)(((int)v[7] + h->rot) & 3); }
            break;
        }
        case PF_PLANKS: {                    /* HOUSE# LX0 LZ0 LX1 LZ1 Y: a plank walkway, top Y above the floor */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double r[4];
            house_rect(h, v[1], v[2], v[3], v[4], r);
            deco(m, r[0], r[1], r[2], r[3], h->y + v[5] - 0.12, h->y + v[5], RGB_(0x86603E), FLOOR_, 1);
            break;
        }
        case PF_HELIDECK: {                  /* HOUSE# LX LZ R H: round helipad deck on posts, H above the flat roof */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double x, z;
            house_to_world(h, v[1], v[2], &x, &z);
            const double r = v[3], roof = h->y + house_top(h) + 0.15, y = roof + v[4];
            cyl(m, x, z, r, r, y - 0.3, y - 0.06, RGB_(0x6E6C68), 0, 0, 12 | 0x80);
            helipad_at(m, x, z, r * 0.97, y);
            for (int q = 0; q < 4; ++q) {                            /* posts */
                const double px = x + ((q & 1) ? r * 0.55 : -r * 0.55), pz = z + ((q & 2) ? r * 0.55 : -r * 0.55);
                deco(m, px - 0.18, pz - 0.18, px + 0.18, pz + 0.18, roof - 0.05, y - 0.3, RGB_(0x4A4C4E), SOLID_, 1);
            }
            /* walkable top: a plus of two boxes and a square approximate the disc */
            const double a = r * 0.92, b = r * 0.42, c = r * 0.7;
            deco(m, x - a, z - b, x + a, z + b, y - 0.3, y, 0, 0, 0, 0, 1)->flags = FLOOR_;
            deco(m, x - b, z - a, x + b, z + a, y - 0.3, y, 0, 0, 0, 0, 1)->flags = FLOOR_;
            deco(m, x - c, z - c, x + c, z + c, y - 0.3, y, 0, 0, 0, 0, 1)->flags = FLOOR_;
            m->decos[m->ndecos - 1].shape = DECO_HIDDEN; m->decos[m->ndecos - 2].shape = DECO_HIDDEN; m->decos[m->ndecos - 3].shape = DECO_HIDDEN;
            break;
        }
        case PF_ROOFPANELS: {                /* HOUSE# LX0 LZ0 LX1 LZ1 N H: two rows of sloped roof panels rising to a middle ridge
                                              * (a 1.6 m catwalk strip left free), N coloured segments per row, walkable */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            static const unsigned col[2][3] = { { 0xA84838, 0x45628E, 0x9A9C98 }, { 0x9A9C98, 0xA84838, 0x45628E } };
            const int n = (int)v[5];
            const double y0 = h->y + house_top(h) + 0.15, mid = 0.5 * (v[2] + v[4]);
            for (int row = 0; row < 2; ++row)
                for (int i = 0; i < n; ++i) {
                    const double xa = v[1] + (v[3] - v[1]) * i / n, xb = v[1] + (v[3] - v[1]) * (i + 1) / n;
                    const double za = row ? mid + 0.8 : v[2], zb = row ? v[4] : mid - 0.8;
                    double r[4];
                    house_rect(h, xa, za, xb, zb, r);
                    Deco *d = deco(m, r[0], r[1], r[2], r[3], y0, y0 + v[6], RGB_(col[row][i % 3]), FLOOR_, 0);
                    /* high edge towards the ridge: local +z for the front row, local -z for the back row */
                    if (d) { d->shape = DECO_WEDGE; d->nseg = (uint8_t)(((row ? 0 : 2) + h->rot) & 3); }
                }
            break;
        }
        case PF_CANOPY: {                    /* X0 Z0 X1 Z1 HOUSE#: entrance canopy 3 m above that building's floor, two columns */
            const House *h = layout_house(m, v[4]);
            if (!h) break;
            const double y = h->y + 3.0;
            deco(m, v[0], v[1], v[2], v[3], y, y + 0.3, RGB_(0xD8D6CE), SOLID_, 0);
            /* columns at the corners away from the building */
            const double cx = 0.5 * (v[0] + v[2]), cz = 0.5 * (v[1] + v[3]);
            const int along_x = fabs(cz - h->z) > fabs(cx - h->x);
            for (int q = 0; q < 2; ++q) {
                double px, pz;
                if (along_x) { px = q ? v[2] - 0.5 : v[0] + 0.5; pz = cz > h->z ? v[3] - 0.5 : v[1] + 0.5; }
                else         { pz = q ? v[3] - 0.5 : v[1] + 0.5; px = cx > h->x ? v[2] - 0.5 : v[0] + 0.5; }
                deco(m, px - 0.25, pz - 0.25, px + 0.25, pz + 0.25, h->y - 0.3, y, RGB_(0x5C5E60), SOLID_, 0);
            }
            break;
        }
        case PF_PILLAR: {                    /* HOUSE#: dark corner pillars from the ground to above the parapet */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double hx, hz;
            house_half(h, 0, &hx, &hz);
            const double y1 = h->y + house_top(h) + 1.0;
            for (int q = 0; q < 4; ++q) {
                const double px = h->x + ((q & 1) ? hx : -hx), pz = h->z + ((q & 2) ? hz : -hz);
                deco(m, px - 0.45, pz - 0.45, px + 0.45, pz + 0.45, h->y - 0.4, y1, RGB_(0x6E7072), SOLID_, 0);
            }
            break;
        }
        case PF_CYL: {                       /* X Z R0 R1 Y0 Y1 R G B SOLID [NSEG] */
            const double g = h_bilinear(m, v[0], v[1]);
            cyl(m, v[0], v[1], v[2], v[3], g + v[4], g + v[5], v[6], v[7], v[8], v[9] >= 1.0 ? SOLID_ : 0, 0,
                D.pre[k].n > 10 ? (int)v[10] : 8);
            break;
        }
        case PF_TANK: {                      /* X Z R H: storage tank */
            const double x = v[0], z = v[1], r = v[2], H = v[3];
            double lo, hi;
            ground_span(m, x - r, z - r, x + r, z + r, &lo, &hi);
            const double b = hi + 0.3, top = b + H;
            cyl(m, x, z, r + 0.5, r + 0.5, lo - 0.3, b, RGB_(0x9A9890), FLOOR_, 0, 12);
            finish(cyl(m, x, z, r, r, b, top, RGB_(0xDCDAD2), SOLID_, 0, 12 | 0x80), FINISH_TANK);
            cyl(m, x, z, r + 0.05, r + 0.05, b + H * 0.48, b + H * 0.56, RGB_(0xB85032), 0, 1, 12 | 0x80);
            /* External service pipe, two elbows and a valve housing. */
            deco(m, x - 0.12, z + r + 0.14, x + 0.12, z + r + 0.38, b + 0.6, top - 0.45, RGB_(0x505861), 0, 1);
            for (int j = 0; j < 2; ++j) {
                const double y = j ? top - 0.45 : b + 0.6;
                deco(m, x - 0.12, z + r - 0.1, x + 0.12, z + r + 0.38, y - 0.12, y + 0.12, RGB_(0x505861), 0, 1);
            }
            deco(m, x - 0.22, z + r + 0.10, x + 0.22, z + r + 0.5, b + 1.0, b + 1.38, RGB_(0xBE502E), 0, 1);
            cyl(m, x, z, r + 0.1, r * 0.22, top, top + r * 0.25, RGB_(0xC8C8C2), 0, 0, 12);
            deco(m, x + r, z - 0.3, x + r + 0.12, z + 0.3, b, top + 0.2, RGB_(0x46484A), 0, 1);
            deco(m, x - r - 1.6, z - 0.25, x - r + 0.2, z + 0.25, b + 0.3, b + 0.8, RGB_(0x6E7276), MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
            break;
        }
        case PF_SILO: {                      /* X Z R H: farm silo */
            const double x = v[0], z = v[1], r = v[2], H = v[3];
            double lo, hi;
            ground_span(m, x - r, z - r, x + r, z + r, &lo, &hi);
            const double b = hi + 0.2, top = b + H;
            cyl(m, x, z, r + 0.3, r + 0.3, lo - 0.3, b, RGB_(0x9A9890), FLOOR_, 0, 10);
            finish(cyl(m, x, z, r, r, b, top, RGB_(0xB8BAB2), SOLID_, 0, 10 | 0x80), FINISH_TANK);
            cyl(m, x, z, r + 0.04, r + 0.04, b + H * 0.3, b + H * 0.33, RGB_(0x8E9088), 0, 1, 10 | 0x80);
            cyl(m, x, z, r + 0.04, r + 0.04, b + H * 0.66, b + H * 0.69, RGB_(0x8E9088), 0, 1, 10 | 0x80);
            cyl(m, x, z, r + 0.15, 0.35, top, top + r * 0.65, RGB_(0xA8AAA4), 0, 0, 10);
            deco(m, x - 0.3, z - 0.3, x + 0.3, z + 0.3, top + r * 0.65, top + r * 0.65 + 0.5, RGB_(0x8A8C88), 0, 1);
            deco(m, x + r, z - 0.25, x + r + 0.1, z + 0.25, b, top, RGB_(0x56585A), 0, 1);
            break;
        }
        case PF_CHIMNEY: {                   /* X Z R H: brick stack with a white and a red band */
            const double x = v[0], z = v[1], r = v[2], H = v[3];
            const double g = h_bilinear(m, x, z) - 0.3, y1 = g + 0.84 * H, r1 = r * 0.76;
            cyl(m, x, z, r, r1, g, y1, RGB_(0x8E4E3A), SOLID_, 0, 8 | 0x80);
            cyl(m, x, z, r1, r1 * 0.97, y1, y1 + 0.07 * H, RGB_(0xE8E6E0), SOLID_, 0, 8 | 0x80);
            cyl(m, x, z, r1 * 0.97, r1 * 0.95, y1 + 0.07 * H, g + H, RGB_(0xB8342A), SOLID_, 0, 8);
            break;
        }
        case PF_HELIPAD: {                   /* X Z R */
            double lo, hi;
            ground_span(m, v[0] - v[2], v[1] - v[2], v[0] + v[2], v[1] + v[2], &lo, &hi);
            helipad_at(m, v[0], v[1], v[2], hi);
            break;
        }
        case PF_ROOFPAD: {                   /* HOUSE# LX LZ R: helipad on a flat roof */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double x, z;
            house_to_world(h, v[1], v[2], &x, &z);
            helipad_at(m, x, z, v[3], h->y + house_top(h) + 0.15 + 0.2);
            break;
        }
        case PF_SAWTOOTH: {                  /* HOUSE# LX0 LZ0 LX1 LZ1 N H: roof bays (red, blue, grey) */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            static const unsigned col[3] = { 0xB04A3A, 0x4A6A9A, 0x9A9C98 };
            const int n = (int)v[5];
            const double y0 = h->y + house_top(h) + 0.15;
            for (int i = 0; i < n; ++i) {
                const double za = v[2] + (v[4] - v[2]) * i / n, zb = v[2] + (v[4] - v[2]) * (i + 1) / n;
                double r[4];
                house_rect(h, v[1], za, v[3], zb, r);
                Deco *d = deco(m, r[0], r[1], r[2], r[3], y0, y0 + v[6], RGB_(col[i % 3]), SOLID_, 0);
                if (d) { d->shape = DECO_WEDGE; d->nseg = (uint8_t)(h->rot & 3); }
            }
            break;
        }
        case PF_LANTERN: {                   /* HOUSE#: lighthouse gallery ledge, lantern room, red cap */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            const double top = h->y + house_top(h), rt = top + 0.15, ex = h->w * 0.5 + 0.8, ez = h->d * 0.5 + 0.8;
            deco(m, h->x - ex, h->z - ez, h->x + ex, h->z + ez, top - 0.3, top - 0.05, RGB_(0x3E4042), 0, 0);
            deco(m, h->x - ex, h->z - ez, h->x + ex, h->z - ez + 0.08, top - 0.05, top + 0.9, RGB_(0x3E4042), 0, 1);
            deco(m, h->x - ex, h->z + ez - 0.08, h->x + ex, h->z + ez, top - 0.05, top + 0.9, RGB_(0x3E4042), 0, 1);
            deco(m, h->x - ex, h->z - ez, h->x - ex + 0.08, h->z + ez, top - 0.05, top + 0.9, RGB_(0x3E4042), 0, 1);
            deco(m, h->x + ex - 0.08, h->z - ez, h->x + ex, h->z + ez, top - 0.05, top + 0.9, RGB_(0x3E4042), 0, 1);
            cyl(m, h->x + 0.6, h->z + 0.6, 1.4, 1.4, rt, rt + 0.7, RGB_(0x3A3C3E), SOLID_, 0, 8 | 0x80);
            cyl(m, h->x + 0.6, h->z + 0.6, 1.25, 1.25, rt + 0.7, rt + 2.3, RGB_(0xFFF0B8), SOLID_, 0, 8 | 0x80);
            cyl(m, h->x + 0.6, h->z + 0.6, 1.6, 0.15, rt + 2.3, rt + 3.5, RGB_(0xB8342A), SOLID_, 0, 8);
            deco(m, h->x + 0.55, h->z + 0.55, h->x + 0.65, h->z + 0.65, rt + 3.5, rt + 4.3, RGB_(0x2E3032), 0, 1);
            break;
        }
        case PF_MAST: {                      /* HOUSE# LX LZ H: radar mast on a roof */
            const House *h = layout_house(m, v[0]);
            if (!h) break;
            double x, z;
            house_to_world(h, v[1], v[2], &x, &z);
            const double y = h->y + house_top(h) + 0.15, H = v[3];
            deco(m, x - 0.2, z - 0.2, x + 0.2, z + 0.2, y, y + H, RGB_(0x5A5E62), SOLID_, 0);
            deco(m, x - 1.8, z - 0.15, x + 1.8, z + 0.15, y + H, y + H + 0.5, RGB_(0xD8D8D2), 0, 0);
            deco(m, x - 0.05, z - 0.05, x + 0.05, z + 0.05, y + H + 0.5, y + H + 2.5, RGB_(0x2E3032), 0, 1);
            break;
        }
        case PF_EXCAVATOR: {                 /* X Z ROT: tracked excavator, boom up, stick and bucket down (user: no more bricks) */
            const double x = v[0], z = v[1], a = v[2], g = h_bilinear(m, x, z);
            const unsigned yel = 0xE0B028, yel_d = 0xB08A20, trk = 0x2E3030, steel = 0xC8CCD0;
            for (int sd = -1; sd <= 1; sd += 2) {
                const double lz = sd * 1.25;
                /* Retain the two original collision volumes. The visual beam runs
                 * between the axle centres, with its left normal facing out. */
                Deco *low = lbox(m,x,z,a,-2.05,lz-0.36,2.05,lz+0.36,g-0.1,g+0.45,RGB_(trk),SOLID_,0);
                Deco *high = lbox(m,x,z,a,-1.65,lz-0.36,1.65,lz+0.36,g+0.45,g+0.85,RGB_(trk),SOLID_,0);
                if (low && high) low->collision_only = high->collision_only = 1;
                finish(lbeam(m,x,z,a,-1.62*sd,g+0.43,lz,1.62*sd,g+0.43,lz,0.36,0.43,
                             RGB_(0x656362),0),FINISH_TRACK);
            }
            /* Crossmember and rotating bearing support the upper structure. */
            finish(lbox(m,x,z,a,-0.88,-1.03,0.88,1.03,g+0.55,g+0.86,RGB_(0x37393B),0,0),FINISH_FRAME);
            cyl(m,x,z,0.85,0.85,g+0.86,g+1.05,RGB_(0x474A4B),0,0,10);
            lbox(m, x, z, a, -1.45, -1.30, 1.20, 1.30, g + 1.05, g + 2.05, RGB_(yel), SOLID_, 0);       /* house */
            lbox(m, x, z, a, -2.00, -1.22, -1.45, 1.22, g + 1.10, g + 1.95, RGB_(yel_d), SOLID_, 0);    /* counterweight */
            lbeam(m, x, z, a, -2.00, g + 1.95, 0.0, -1.30, g + 2.12, 0.0, 1.22, 0.06, RGB_(yel_d), 1); /* its bevelled top */
            lbox(m, x, z, a, 0.10, -1.30, 1.22, -0.12, g + 2.05, g + 3.30, RGB_(yel), SOLID_, 0);       /* cab */
            finish(lbox(m, x, z, a, 1.20, -1.24, 1.26, -0.18, g + 2.30, g + 3.18, RGB_(0x48677C), 0, 1), FINISH_GLASS);
            finish(lbox(m, x, z, a, 0.06, -1.22, 0.11, -0.20, g + 2.40, g + 3.18, RGB_(0x48677C), 0, 1), FINISH_GLASS);
            for (int sd = -1; sd <= 1; sd += 2) {
                const double wz = -0.71 + sd * 0.59;
                finish(lbox(m, x, z, a, 0.18, wz - 0.03, 1.14, wz + 0.03, g + 2.40, g + 3.18, RGB_(0x48677C), 0, 1), FINISH_GLASS);
                const double vz = sd * 1.31;
                finish(lbox(m, x, z, a, -1.3, vz - 0.025, -0.34, vz + 0.025, g + 1.32, g + 1.88, RGB_(0x403A30), 0, 1), FINISH_GRILLE);
            }
            lbox(m, x, z, a, 0.05, -1.35, 1.27, -0.07, g + 3.30, g + 3.38, RGB_(yel_d), 0, 1);          /* roof lip */
            /* Cab door, glazing bars, lower rub strip and engine access step. */
            lbox(m,x,z,a,0.20,-1.34,1.12,-1.29,g+1.57,g+2.31,RGB_(0x344955),0,1);
            lbox(m,x,z,a,0.45,-1.36,0.51,-1.32,g+1.55,g+3.21,RGB_(0x242A2C),0,1);
            lbox(m,x,z,a,1.25,-1.25,1.28,-0.17,g+2.52,g+2.58,RGB_(0x23292C),0,1);
            lbox(m,x,z,a,-1.96,-1.32,1.21,1.32,g+1.07,g+1.22,RGB_(0x35393B),0,1);
            lbox(m,x,z,a,-1.28,-0.9,-0.12,0.5,g+2.04,g+2.24,RGB_(yel_d),0,1);
            lbox(m,x,z,a,-0.21,-1.43,1.22,-1.27,g+1.25,g+1.33,RGB_(0x74767A),0,1);
            cyl(m, x + (-1.0) * cos(a * 0.0174532925) - 0.75 * sin(a * 0.0174532925),
                z + (-1.0) * sin(a * 0.0174532925) + 0.75 * cos(a * 0.0174532925), 0.07, 0.06, g + 2.05, g + 2.75,
                RGB_(0x2A2A2A), 0, 1, 4);                                                          /* exhaust stack */
            /* boom (two pieces with the knuckle), its ram, the stick, its ram, the bucket and its teeth */
            lbeam(m, x, z, a, 0.95, g + 1.85, 0.30, 2.95, g + 4.45, 0.30, 0.20, 0.27, RGB_(yel), 0);
            lbeam(m, x, z, a, 2.85, g + 4.40, 0.30, 3.95, g + 4.62, 0.30, 0.19, 0.25, RGB_(yel), 0);
            for (int sd=-1;sd<=1;sd+=2) {
                const double rz=0.30+sd*0.28;
                lbeam(m,x,z,a,1.10,g+1.52,rz,1.98,g+2.71,rz,0.09,0.10,RGB_(0x393C40),1);
                lbeam(m,x,z,a,1.97,g+2.70,rz,2.62,g+4.03,rz,0.045,0.055,RGB_(steel),1);
            }
            lbeam(m, x, z, a, 3.90, g + 4.62, 0.30, 4.55, g + 1.55, 0.30, 0.17, 0.21, RGB_(yel), 0);
            lbeam(m, x, z, a, 2.60, g + 4.70, 0.30, 3.35, g + 5.05, 0.30, 0.09, 0.09, RGB_(0x3A3C3C), 1);
            lbeam(m, x, z, a, 3.30, g + 5.02, 0.30, 3.95, g + 4.98, 0.30, 0.05, 0.05, RGB_(steel), 1);
            lbeam(m,x,z,a,3.94,g+4.97,0.30,3.95,g+4.55,0.30,0.12,0.09,RGB_(yel_d),1);
            lbeam(m,x,z,a,4.27,g+3.95,0.30,4.78,g+2.52,0.30,0.11,0.10,RGB_(0x414345),1);
            lbeam(m,x,z,a,4.76,g+2.56,0.30,4.82,g+1.68,0.30,0.06,0.055,RGB_(steel),1);
            lbeam(m,x,z,a,4.52,g+1.51,0.30,4.82,g+1.68,0.30,0.14,0.07,RGB_(yel_d),1);
            lbeam(m,x,z,a,4.48,g+1.31,0.30,4.55,g+1.60,0.30,0.25,0.12,RGB_(0x46443C),0);
            /* Pin ends are visible beyond the side plates. */
            static const double pin[][2] = {{2.62,4.03},{3.95,4.60},{4.53,1.50}};
            for (int i=0;i<3;++i)
                finish(lbeam(m,x,z,a,pin[i][0],g+pin[i][1],-0.075,pin[i][0],g+pin[i][1],0.675,
                             0.13,0.065,RGB_(0x4A4945),1),FINISH_PIN);
            finish(lbeam(m,x,z,a,3.85,g,0.30,4.85,g,0.30,0.55,0.05,RGB_(0x434548),0),FINISH_BUCKET);
            for (int i=-2;i<=2;++i) {
                const double tz=0.30+i*0.22;
                lbeam(m,x,z,a,3.73,g+0.055,tz,4.02,g+0.17,tz,0.057,0.045,RGB_(0xB4ACA0),1);
            }
            lbox(m, x, z, a, 3.85, -0.30, 4.85, 0.90, g - 0.05, g + 1.20, 0, 0, 0, MAP_COLL_MOVE | MAP_COLL_SHOT, 1)->shape = DECO_HIDDEN;
            break;
        }
        case PF_TRUCK: {                     /* X Z ROT R G B */
            const double x = v[0], z = v[1], a = v[2], g = h_bilinear(m, x, z);
            /* Raised load deck, two inset chassis rails and three live axles.
             * The bases are level. Place the flat of each octagon on the ground. */
            const double hub = g + 0.50, radius = 0.50 / cos(3.14159265358979 / 8);
            finish(lbox(m,x,z,a,-3.2,-1.15,3.3,1.15,g+1.02,g+1.15,RGB_(0x54595A),SOLID_,0), FINISH_FRAME);
            for (int i = 0; i < 3; ++i) {
                const double wx = i == 2 ? 2.58 : -2.48 + i * 1.32;
                finish(lbox(m,x,z,a,wx-0.105,-1.04,wx+0.105,1.04,hub-0.10,hub+0.10,
                            RGB_(0x373B3B),SOLID_,1), FINISH_FRAME);
                for (int sd = -1; sd <= 1; sd += 2) {
                    Deco *wheel = lbeam(m,x,z,a,wx,hub,sd*0.91,wx,hub,sd*1.30,
                                        radius,0.275,RGB_(0x282A2C),0);
                    if (wheel) { wheel->finish = FINISH_WHEEL; wheel->flags = SOLID_; }
                }
            }
            finish(lbox(m,x,z,a,3.18,-1.21,3.48,1.21,g+0.71,g+1.04,RGB_(0x797F7F),SOLID_,1), FINISH_FRAME);
            finish(lbox(m,x,z,a,-3.30,-1.15,-3.11,1.15,g+0.78,g+1.04,RGB_(0x535958),SOLID_,1), FINISH_FRAME);
            lbox(m, x, z, a, 2.0, -1.15, 3.3, 1.15, g + 1.15, g + 2.8, v[3], v[4], v[5], SOLID_, 0);
            finish(lbox(m, x, z, a, 3.0, -1.0, 3.34, 1.0, g + 1.9, g + 2.6, RGB_(0x496579), 0, 1), FINISH_GLASS);
            finish(lbox(m, x, z, a, -3.2, -1.15, 1.8, 1.15, g + 1.15, g + 2.7, v[3] * 0.85, v[4] * 0.85, v[5] * 0.85, SOLID_, 0), FINISH_CARGO);
            finish(lbox(m, x, z, a, 3.28, -0.6, 3.35, 0.6, g + 1.1, g + 1.76, RGB_(0x383A3C), 0, 1), FINISH_GRILLE);
            for (int sd = -1; sd <= 1; sd += 2) {
                double wz = sd * 1.16;
                const double rail = sd*0.62;
                finish(lbox(m,x,z,a,-3.15,rail-0.10,3.22,rail+0.10,g+0.59,g+1.03,
                            RGB_(0x393D40),SOLID_,0), FINISH_FRAME);
                /* Short side step behind the cab, rear reflectors and a door handle. */
                finish(lbox(m,x,z,a,1.45,sd*0.98-0.27,1.96,sd*0.98+0.27,g+0.66,g+0.76,
                            RGB_(0x969B99),SOLID_,1), FINISH_FRAME);
                lbox(m,x,z,a,-3.34,sd*0.89-0.18,-3.29,sd*0.89+0.18,g+0.84,g+0.99,RGB_(0xEA3822),0,1);
                lbox(m,x,z,a,2.13,wz-0.035,2.39,wz+0.035,g+1.69,g+1.76,RGB_(0x292B2C),0,1);
                finish(lbox(m, x, z, a, 2.13, wz - 0.03, 3.12, wz + 0.03, g + 1.9, g + 2.6, RGB_(0x496579), 0, 1), FINISH_GLASS);
                lbox(m, x, z, a, 3.28, sd * 0.87 - 0.14, 3.37, sd * 0.87 + 0.14, g + 1.30, g + 1.53, RGB_(0xEEE2B4), 0, 1);
            }
            break;
        }
        case PF_CRANE: {                     /* X Z ROT: dock gantry crane, boom out along local +x */
            const double x = v[0], z = v[1], a = v[2], g = h_bilinear(m, x, z);
            const unsigned c = 0xD88A2A;
            for (int q = 0; q < 4; ++q) {
                const double lx = (q & 1) ? 3.5 : -3.5, lz = (q & 2) ? 3.0 : -3.0;
                lbox(m, x, z, a, lx - 0.3, lz - 0.3, lx + 0.3, lz + 0.3, g - 0.2, g + 12.0, RGB_(c), SOLID_, 0);
            }
            lbox(m, x, z, a, -3.8, -3.3, 3.8, -2.7, g + 12.0, g + 12.8, RGB_(c), 0, 0);
            lbox(m, x, z, a, -3.8, 2.7, 3.8, 3.3, g + 12.0, g + 12.8, RGB_(c), 0, 0);
            lbox(m, x, z, a, -6.0, -0.7, 16.0, 0.7, g + 12.8, g + 13.8, RGB_(c), 0, 0);
            lbox(m, x, z, a, -3.0, -1.8, 1.2, 1.8, g + 13.8, g + 16.0, RGB_(0xE8E4D8), 0, 0);
            lbox(m, x, z, a, -6.5, -1.4, -4.5, 1.4, g + 11.6, g + 13.8, RGB_(0x5A5C5E), 0, 1);
            lbox(m, x, z, a, 11.9, -0.08, 12.1, 0.08, g + 6.0, g + 12.8, RGB_(0x2E3032), 0, 1);
            for (int sd = -1; sd <= 1; sd += 2) {
                for (int end = -1; end <= 1; end += 2)
                    lbeam(m, x, z, a, end * 3.5, g + 8.5, sd * 3, end * 0.5, g + 12.1, sd * 3, 0.14, 0.16, RGB_(c), 1);
                finish(lbox(m, x, z, a, -2.7, sd * 1.8 - 0.04, 0.9, sd * 1.8 + 0.04, g + 14.5, g + 15.77, RGB_(0x40566A), 0, 1), FINISH_GLASS);
                lbeam(m, x, z, a, 0, g + 12.4, sd * 3, 0, g + 12.4, 0, 0.38, 0.33, RGB_(c), 0);
            }
            lbox(m, x, z, a, 11.3, -0.85, 12.7, 0.85, g + 12.2, g + 12.8, RGB_(0x424648), 0, 1);
            lbox(m, x, z, a, 11.5, -0.3, 12.5, 0.3, g + 5.5, g + 6.25, RGB_(0xE5A430), 0, 1);
            lbeam(m, x, z, a, 12, g + 5.5, 0, 12.32, g + 4.95, 0, 0.09, 0.09, RGB_(0x35383A), 1);
            lbeam(m, x, z, a, 12.32, g + 4.95, 0, 12.68, g + 5.27, 0, 0.09, 0.09, RGB_(0x35383A), 1);
            break;
        }
        case PF_CONTAINER: {                 /* X Z ROT R G B [STACK] */
            const double x = v[0], z = v[1], a = v[2], g = h_bilinear(m, x, z);
            const int n = D.pre[k].n > 6 ? (int)v[6] : 1;
            for (int q = 0; q < n && q < 3; ++q) {
                const double f = q == 1 ? 0.82 : (q == 2 ? 1.1 : 1.0);
                const double y = g - 0.05 + q * 2.6;
                finish(lbox(m, x, z, a, -3.05, -1.22, 3.05, 1.22, y, g + 2.55 + q * 2.6, v[3] * f, v[4] * f, v[5] * f, SOLID_, 0), FINISH_CARGO);
                for (int sd = -1; sd <= 1; sd += 2) {
                    const double rod = sd * 0.54;
                    lbox(m, x, z, a, -3.12, rod - 0.035, -3.04, rod + 0.035, y + 0.14, y + 2.46, RGB_(0xBDC0B9), 0, 1);
                    lbox(m, x, z, a, -3.15, rod - 0.18, -3.08, rod + 0.18, y + 0.93, y + 1.02, RGB_(0x414649), 0, 1);
                }
            }
            break;
        }
        case PF_CRATES: {                    /* X Z N */
            static const double off[6][3] = { { 0, 0, 0 }, { 1.3, 0, 0 }, { 0, 1.3, 0 }, { 0.65, 0.65, 1 }, { 1.3, 1.3, 0 }, { -1.3, 0.2, 0 } };
            const double x = v[0], z = v[1], g = h_bilinear(m, x, z);
            for (int q = 0; q < (int)v[2] && q < 6; ++q) {
                const double px = x + off[q][0], pz = z + off[q][1], y = g - 0.05 + off[q][2] * 1.2;
                finish(deco(m, px - 0.6, pz - 0.6, px + 0.6, pz + 0.6, y, y + 1.2, 0x9A - q * 4, 0x74 - q * 3, 0x48, SOLID_, 1), FINISH_CRATE);
            }
            break;
        }
        case PF_SANDBAGS: {                  /* X0 Z0 X1 Z1 */
            double lo, hi;
            ground_span(m, v[0], v[1], v[2], v[3], &lo, &hi);
            deco(m, v[0], v[1], v[2], v[3], lo - 0.15, hi + 0.95, RGB_(0xA89870), SOLID_, 0);
            break;
        }
        case PF_DRUMS: {                     /* X Z N */
            static const unsigned col[3] = { 0x3A5A8A, 0x8A3A2E, 0x4A6A3A };
            const double x = v[0], z = v[1];
            for (int q = 0; q < (int)v[2] && q < 9; ++q) {
                const double px = x + (q % 3) * 0.66, pz = z + (q / 3) * 0.66, g = h_bilinear(m, px, pz);
                finish(cyl(m, px, pz, 0.3, 0.3, g - 0.05, g + 0.9, RGB_(col[q % 3]), MAP_COLL_MOVE | MAP_COLL_SHOT, 1, 6), FINISH_TANK);
            }
            break;
        }
        case PF_BOAT: {                      /* X Z ROT LEN R G B */
            const double x = v[0], z = v[1], a = v[2], L = v[3], w = L * 0.17, y = MAP_SEA_LEVEL_M;
            lbox(m, x, z, a, -L * 0.5, -w, L * 0.32, w, y - 0.5, y + 0.7, v[4], v[5], v[6], 0, 0);
            lbox(m, x, z, a, L * 0.32, -w * 0.6, L * 0.5, w * 0.6, y - 0.4, y + 0.8, v[4], v[5], v[6], 0, 0);
            lbox(m, x, z, a, -L * 0.3, -w * 0.7, L * 0.05, w * 0.7, y + 0.7, y + 2.0, RGB_(0xECEAE2), 0, 0);
            lbox(m, x, z, a, -L * 0.28, -w * 0.72, L * 0.03, w * 0.72, y + 1.3, y + 1.8, RGB_(0x303A44), 0, 1);
            break;
        }
        case PF_BARRIER: {                   /* X Z ROT LEN: gate boom */
            const double x = v[0], z = v[1], a = v[2], L = v[3], g = h_bilinear(m, x, z);
            lbox(m, x, z, a, -0.25, -0.25, 0.25, 0.25, g - 0.1, g + 1.1, RGB_(0x5A5C5E), SOLID_, 1);
            for (int q = 0; q < 4; ++q)
                lbox(m, x, z, a, 0.25 + q * L / 4.0, -0.06, 0.25 + (q + 1) * L / 4.0, 0.06, g + 0.9, g + 1.02,
                     q & 1 ? 0xEE : 0xC0, q & 1 ? 0xEC : 0x30, q & 1 ? 0xE4 : 0x28, MAP_COLL_MOVE | MAP_COLL_SHOT, 1);   /* user: solid */
            break;
        }
        case PF_RUIN: {                      /* X Z W D ROT H: roofless stone shell, broken walls, rubble */
            const double x = v[0], z = v[1], W = v[2], Dd = v[3], a = v[4], H = v[5], t = 0.6;
            double lo, hi;
            ground_span(m, x - W * 0.5, z - Dd * 0.5, x + W * 0.5, z + Dd * 0.5, &lo, &hi);
            const double b = lo - 0.3;
            for (int side = 0; side < 4; ++side) {
                const double len = (side < 2) ? W : Dd;
                const int ns = (int)(len / 2.2 + 0.5) < 2 ? 2 : (int)(len / 2.2 + 0.5);
                for (int i = 0; i < ns; ++i) {
                    const double u0 = -len * 0.5 + len * i / ns, u1 = -len * 0.5 + len * (i + 1) / ns;
                    const double r1 = hash01(x + side * 7.0, z + i * 3.0, 1), r2 = hash01(x + side * 7.0, z + i * 3.0, 2);
                    const double r3 = hash01(x + side * 7.0, z + i * 3.0, 3);
                    const int corner = i == 0 || i == ns - 1, door = side == 0 && i == ns / 2;
                    if (door || (!corner && r1 < 0.16)) continue;           /* doorway / collapsed bay */
                    const double hseg = corner ? H : H * (0.3 + 0.7 * r2);
                    const unsigned c = r3 < 0.5 ? 0xA49E8E : 0x968F7E;
                    double lx0, lz0, lx1, lz1;
                    if (side == 0)      { lx0 = u0; lx1 = u1; lz0 = -Dd * 0.5; lz1 = -Dd * 0.5 + t; }
                    else if (side == 1) { lx0 = u0; lx1 = u1; lz0 = Dd * 0.5 - t; lz1 = Dd * 0.5; }
                    else if (side == 2) { lz0 = u0; lz1 = u1; lx0 = -W * 0.5; lx1 = -W * 0.5 + t; }
                    else                { lz0 = u0; lz1 = u1; lx0 = W * 0.5 - t; lx1 = W * 0.5; }
                    const int far = corner || r2 > 0.6;                      /* far away: corners and tall stretches only */
                    if (!corner && hseg > 2.6 && r3 > 0.55) {               /* window hole */
                        lbox(m, x, z, a, lx0, lz0, lx1, lz1, b, lo + 1.0, RGB_(c), SOLID_, 1);
                        lbox(m, x, z, a, lx0, lz0, lx1, lz1, lo + 2.1, lo + hseg, RGB_(c), SOLID_, !far);
                    } else {
                        lbox(m, x, z, a, lx0, lz0, lx1, lz1, b, lo + hseg, RGB_(c), SOLID_, !far);
                    }
                }
            }
            for (int q = 0; q < 3; ++q) {                                     /* rubble heaps inside */
                const double px = (hash01(x, z, 10 + q) - 0.5) * (W - 3.0), pz = (hash01(x, z, 20 + q) - 0.5) * (Dd - 3.0);
                const double s = 0.6 + 0.6 * hash01(x, z, 30 + q);
                lbox(m, x, z, a + 23.0 * q + 11.0, px - s, pz - s * 0.7, px + s, pz + s * 0.7, b, lo + 0.35 + 0.4 * hash01(x, z, 40 + q),
                     RGB_(0x8A8474), 0, 1);
            }
            break;
        }
        case PF_RUINTOWER: {                 /* X Z R H: round tower stub with a broken crown */
            const double x = v[0], z = v[1], r = v[2], H = v[3];
            const double g = h_bilinear(m, x, z) - 0.3;
            cyl(m, x, z, r, r * 0.92, g, g + H, RGB_(0x9C9686), SOLID_, 0, 8);
            for (int q = 0; q < 4; ++q) {
                if (hash01(x, z, 50 + q) < 0.3) continue;
                const double an = q * 1.5707963 + 0.4, px = x + cos(an) * r * 0.75, pz = z + sin(an) * r * 0.75;
                deco(m, px - 0.5, pz - 0.5, px + 0.5, pz + 0.5, g + H, g + H + 0.6 + 0.8 * hash01(x, z, 60 + q), RGB_(0x9C9686), SOLID_, 1);
            }
            break;
        }
        case PF_GRAVEL: {                    /* X Z R H: gravel / sand heap */
            const double g = h_bilinear(m, v[0], v[1]) - 0.3;
            cyl(m, v[0], v[1], v[2], v[2] * 0.18, g, g + v[3], RGB_(0xA89C84), SOLID_, 0, 8);
            break;
        }
        case PF_CONVEYOR: {                  /* X0 Z0 X1 Z1 Y: belt on legs */
            const double dx = v[2] - v[0], dz = v[3] - v[1], l = sqrt(dx * dx + dz * dz);
            const double g = h_bilinear(m, 0.5 * (v[0] + v[2]), 0.5 * (v[1] + v[3]));
            Deco *d = deco(m, v[0], v[1], v[2], v[3], g + v[4] - 0.35, g + v[4], RGB_(0x3A3C3C), 0, 0);
            if (d) { d->shape = DECO_OBOX; d->r0 = 0.6; }
            for (double t = 1.0; t < l - 0.5; t += 5.0) {
                const double px = v[0] + dx / l * t, pz = v[1] + dz / l * t, gy = h_bilinear(m, px, pz);
                deco(m, px - 0.12, pz - 0.12, px + 0.12, pz + 0.12, gy - 0.2, g + v[4] - 0.35, RGB_(0x6A6E70), MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
            }
            break;
        }
        case PF_QUAY: {                      /* X0 Z0 X1 Z1: concrete deck on a harbour mole (x0,z0 end on land) */
            double lo, hi;
            ground_span(m, v[0], v[1], v[2], v[3], &lo, &hi);
            const double gx = v[0] < v[2] ? v[0] : v[2], gz = v[1] < v[3] ? v[1] : v[3];
            const double hx = v[0] < v[2] ? v[2] : v[0], hz = v[1] < v[3] ? v[3] : v[1];
            double root = hi;                                   /* above the whole mole: it meets the land at its root */
            if (root < MAP_SEA_LEVEL_M + 0.6) root = MAP_SEA_LEVEL_M + 0.6;
            const double top = root + 0.3, b = (lo < MAP_SEA_LEVEL_M - 1.5 ? lo : MAP_SEA_LEVEL_M - 1.5) - 0.3;
            deco(m, gx, gz, hx, hz, b, top, RGB_(0x9C9A92), FLOOR_, 0);
            const int along_z = (hz - gz) > (hx - gx);
            const double len = along_z ? hz - gz : hx - gx;
            for (double t = 3.0; t < len - 1.0; t += 7.0)
                for (int sd = 0; sd < 2; ++sd) {
                    const double px = along_z ? (sd ? hx - 0.4 : gx + 0.4) : gx + t, pz = along_z ? gz + t : (sd ? hz - 0.4 : gz + 0.4);
                    deco(m, px - 0.18, pz - 0.18, px + 0.18, pz + 0.18, top, top + 0.55, RGB_(0x2E3032), MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
                }
            break;
        }
        case PF_PIPES: {                     /* X0 Z0 X1 Z1 Y: two pipes on H frames */
            const double dx = v[2] - v[0], dz = v[3] - v[1], l = sqrt(dx * dx + dz * dz);
            const double g = h_bilinear(m, 0.5 * (v[0] + v[2]), 0.5 * (v[1] + v[3]));
            const double nx = -dz / l * 0.35, nz = dx / l * 0.35;
            for (int q = 0; q < 2; ++q) {
                Deco *d = deco(m, v[0] + nx * (q ? 1 : -1), v[1] + nz * (q ? 1 : -1), v[2] + nx * (q ? 1 : -1), v[3] + nz * (q ? 1 : -1),
                               g + v[4] - 0.4, g + v[4], RGB_(q ? 0x8A8E90 : 0xB0B4B6), 0, 0);
                if (d) { d->shape = DECO_OBOX; d->r0 = 0.2; }
            }
            for (double t = 0.5; t < l; t += 6.0) {
                const double px = v[0] + dx / l * t, pz = v[1] + dz / l * t, gy = h_bilinear(m, px, pz);
                deco(m, px - 0.12, pz - 0.12, px + 0.12, pz + 0.12, gy - 0.2, g + v[4] - 0.4, RGB_(0x5A5E62), MAP_COLL_MOVE | MAP_COLL_SHOT, 1);
            }
            break;
        }
        default: break;
        }
    }
}

/* ---- Stages ------------------------------------------------------------------------ */

static double disc_mean(const Map *m, double cx, double cz, double r, double *slope)
{
    double s = 0.0, gs = 0.0;
    int n = 0;
    for (int zi = (int)((cz - r) / HM_STEP_M); zi <= (int)((cz + r) / HM_STEP_M); ++zi)
        for (int xi = (int)((cx - r) / HM_STEP_M); xi <= (int)((cx + r) / HM_STEP_M); ++xi) {
            if (xi < 1 || zi < 1 || xi >= HM_N - 1 || zi >= HM_N - 1) continue;
            const double dx = xi * HM_STEP_M - cx, dz = zi * HM_STEP_M - cz;
            const int i = zi * HM_N + xi;
            if (dx * dx + dz * dz > r * r || m->wclass[i]) continue;
            s += m->h[i];
            const double gx = (m->h[i + 1] - m->h[i - 1]) / (2.0 * HM_STEP_M), gz = (m->h[i + HM_N] - m->h[i - HM_N]) / (2.0 * HM_STEP_M);
            gs += sqrt(gx * gx + gz * gz);
            ++n;
        }
    *slope = n ? gs / n : 0.0;
    return n ? s / n : MAP_SEA_LEVEL_M + 1.0;
}

void design_build(Map *m)
{
    m->design = 1;
    m->seed = D.seed;
    if (read_pgm(D.water, m->wclass) || read_pgm(D.forest, m->forest)) exit(11);
    for (int i = 0; i < HM_N * HM_N; ++i) if (m->wclass[i] > 4) m->wclass[i] = 0;
    terrain(m);

    /* Sites (pad height: mean dry ground; never below 1 m above the water). */
    m->nsites = 0;
    for (int s = 0; s < D.nsite; ++s) {
        Site *st = &m->sites[m->nsites++];
        memset(st, 0, sizeof *st);
        st->x = D.site[s].x; st->z = D.site[s].z; st->r = D.site[s].r;
        st->type = D.site[s].type < 0 ? -D.site[s].type : D.site[s].type;
        st->pad = D.site[s].pad;
        st->tier = D.site[s].tier;
        st->special = D.site[s].type < 0;
        snprintf(st->name, sizeof st->name, "%s", D.site[s].name);
        st->y = disc_mean(m, st->x, st->z, st->r * 0.7, &st->slope);
        if (st->y < MAP_SEA_LEVEL_M + 1.0) st->y = MAP_SEA_LEVEL_M + 1.0;
    }
    pads_apply(m);

    /* Roads (bridges over water), then the carve. */
    m->nroads = 0;
    m->loot_roads = D.loot_roads;
    m->nbridges = 0;
    for (int r = 0; r < D.nroad; ++r) road_add_design(m, D.road[r].x, D.road[r].z, D.road[r].n, D.road[r].asphalt);
    roads_carve(m);
    for (int k = 0; k < D.nfoot && m->nbridges < MAX_BRIDGES; ++k) {
        Bridge *b = &m->bridges[m->nbridges++];
        b->x0 = D.foot[k][0]; b->z0 = D.foot[k][1]; b->x1 = D.foot[k][2]; b->z1 = D.foot[k][3];
        b->y = MAP_SEA_LEVEL_M + 0.75; b->half_w = 1.4; b->foot = 1;
        /* Each end runs on until it meets ground within a step of the deck (no wall at the shallow edge). */
        double tx = b->x1 - b->x0, tz = b->z1 - b->z0;
        const double l = sqrt(tx * tx + tz * tz);
        tx /= l; tz /= l;
        for (int e = 0; e < 2; ++e) {
            double *px = e ? &b->x1 : &b->x0, *pz = e ? &b->z1 : &b->z0;
            const double sx = e ? tx : -tx, sz = e ? tz : -tz;
            for (int q = 0; q < 60 && h_bilinear(m, *px, *pz) < b->y - 0.12; ++q) { *px += sx * 0.5; *pz += sz * 0.5; }
        }
    }

    /* Fields. */
    for (int k = 0; k < D.nfield; ++k)
        for (int zi = (int)(D.field[k][1] / HM_STEP_M); zi <= (int)(D.field[k][3] / HM_STEP_M); ++zi)
            for (int xi = (int)(D.field[k][0] / HM_STEP_M); xi <= (int)(D.field[k][2] / HM_STEP_M); ++xi)
                if (xi >= 0 && zi >= 0 && xi < HM_N && zi < HM_N && !m->wclass[zi * HM_N + xi] && !m->roadmask[zi * HM_N + xi])
                    m->field[zi * HM_N + xi] = (uint8_t)D.field[k][4];

    /* Buildings: hand-placed first (they win any overlap), then the automatic town / farm / compound fill. */
    m->nhouses = 0;
    uint64_t rs = baker_stream_seed(m->seed, FEAT_SETTLE) ^ 0x5EEDD35161ull;
    for (int k = 0; k < D.nterrace; ++k) terrace(m, D.terrace[k]);
    for (int k = 0; k < D.nhouse; ++k) {
        D.house_index[k] = -1;
        int site = D.house[k].site;
        if (site < 0 || site >= m->nsites) {                 /* lone building: the nearest place */
            double best = 1e30;
            for (int s = 0; s < m->nsites; ++s) {
                const double dx = m->sites[s].x - D.house[k].x, dz = m->sites[s].z - D.house[k].z;
                if (dx * dx + dz * dz < best) { best = dx * dx + dz * dz; site = s; }
            }
        }
        const Site *st = &m->sites[site];
        const double dx = D.house[k].x - st->x, dz = D.house[k].z - st->z;
        const double y = ((st->pad && dx * dx + dz * dz < st->r * st->r) ? st->y : h_bilinear(m, D.house[k].x, D.house[k].z)) + D.house[k].lift;
        if (D.house[k].type < 0 || D.house[k].type >= (int)MAP_HOUSE_TYPES) continue;
        double style = D.house[k].style < 0 ? rng_unit(&rs) : D.house[k].style;
        if (house_add_explicit(m, D.house[k].type, site, D.house[k].x, D.house[k].z, D.house[k].rot, y, style)) {
            D.house_index[k] = m->nhouses - 1;
            m->houses[m->nhouses - 1].lift = D.house[k].lift;
            m->houses[m->nhouses - 1].pad_only = D.house[k].pad_only;
        }
        else
            fprintf(stderr, "design: building %d at %.0f,%.0f overlaps another (skipped)\n", k, D.house[k].x, D.house[k].z);
    }
    props(m);
    /* Automatic fill: towns, the farm and the compound; special places keep only their hand-placed buildings. */
    if (D.has_walls) {
        memcpy(m->wall_rect, D.walls, sizeof m->wall_rect);
        m->east_gate_z = D.walls[4];
    }
    {
        int keep[MAP_MAX_SITES];
        for (int s = 0; s < m->nsites; ++s) {
            keep[s] = m->sites[s].type;
            if (D.site[s].type < 0 || D.fixed_lots[s]) m->sites[s].type = 0;
        }
        settlements_place_more(m);
        for (int s = 0; s < m->nsites; ++s) m->sites[s].type = keep[s];
    }
}
