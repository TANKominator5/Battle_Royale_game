/*
 * Survive Royale baker - realistic iron sights (user after M22b), see
 * shared/sightsfile.h. Each gun's sights are own 3D designs built from
 * signed-distance primitives (rounded boxes, cylinders, spheres, with a hole
 * or notch cut), seen from the eye down the sight line and ray-marched:
 * metal / polymer / cerakote / wood materials with grain, a key light from
 * above and behind the shooter, sky + ground ambient, soft shadows, ambient
 * occlusion, metal reflections, 2x2 supersampling, then depth of field
 * (focused on the front sight, the rear sight and the receiver go soft).
 * Deterministic (no shared random state); rows render in parallel.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"
#include "sightsfile.h"

#define SS        2
#define MAX_PRIMS 48
#define PI        3.14159265358979

enum { P_BOX = 0, P_CYLZ, P_CYLX, P_SPH };
enum { C_NONE = 0, C_CYLZ, C_BOX };
enum { M_STEEL = 0, M_BLACK, M_STAINLESS, M_TAN, M_OLIVE, M_WOOD, M_WHITE, M_RED, M_ORANGE, M_BRASS, M_POLY, M_COUNT };

typedef struct Prim {
    int    type, mat, cut;
    double c[3], h[3], r;        /* box: half extents h, edge radius r; cylinder: radius h[0], half length h[2] */
    double roll, pitch;          /* object rotation about z, then about x (degrees) */
    double cc[3], ch[3];         /* cut: cylinder along z (radius ch[0] at cc.xy) or box (centre cc, half ch) */
    double cr;                   /* box cut: edge radius (rounded window) */
} Prim;

typedef struct Scene {
    Prim   p[MAX_PRIMS];
    int    n;
    double zf;
    int    glass;                 /* red dot: a tinted lens at z = gz, rounded rect gx x gy (radius gr) */
    double gz, gx, gy, gr;
} Scene;

typedef struct Mat { double alb[3], spec, shin, grain, emis, wood; } Mat;

static const Mat k_mat[M_COUNT] = {
    [M_STEEL]     = { { 0.050, 0.052, 0.056 }, 0.45, 26.0, 0.55, 0.0, 0 },   /* parkerized steel */
    [M_BLACK]     = { { 0.030, 0.030, 0.032 }, 0.55, 36.0, 0.30, 0.0, 0 },   /* black anodised */
    [M_STAINLESS] = { { 0.50, 0.51, 0.52 },    0.95, 70.0, 0.08, 0.0, 0 },
    [M_TAN]       = { { 0.40, 0.34, 0.24 },    0.14, 10.0, 0.20, 0.0, 0 },   /* cerakote */
    [M_OLIVE]     = { { 0.17, 0.19, 0.115 },   0.12, 10.0, 0.20, 0.0, 0 },
    [M_WOOD]      = { { 0.30, 0.16, 0.07 },    0.28, 26.0, 0.10, 0.0, 1 },
    [M_WHITE]     = { { 0.78, 0.78, 0.74 },    0.20, 20.0, 0.04, 0.0, 0 },
    [M_RED]       = { { 0.72, 0.07, 0.04 },    0.45, 40.0, 0.04, 0.15, 0 },
    [M_ORANGE]    = { { 1.00, 0.42, 0.06 },    0.50, 50.0, 0.02, 0.65, 0 },  /* fibre optic */
    [M_BRASS]     = { { 0.62, 0.47, 0.20 },    0.90, 80.0, 0.04, 0.0, 0 },
    [M_POLY]      = { { 0.036, 0.037, 0.037 }, 0.18, 12.0, 0.50, 0.0, 0 },   /* black polymer */
};

/* ---- scene building ---- */

static Prim *add(Scene *s, int type, double x, double y, double z, double hx, double hy, double hz, double r, int mat)
{
    Prim *p = &s->p[s->n < MAX_PRIMS ? s->n++ : MAX_PRIMS - 1];
    memset(p, 0, sizeof *p);
    p->type = type; p->mat = mat; p->r = r;
    p->c[0] = x; p->c[1] = y; p->c[2] = z;
    p->h[0] = hx; p->h[1] = hy; p->h[2] = hz;
    return p;
}
static Prim *box(Scene *s, double x, double y, double z, double hx, double hy, double hz, double r, int mat)
{
    return add(s, P_BOX, x, y, z, hx, hy, hz, r, mat);
}
static Prim *cylz(Scene *s, double x, double y, double z, double rad, double hl, int mat)
{
    return add(s, P_CYLZ, x, y, z, rad, rad, hl, 0.0, mat);
}
static Prim *cylx(Scene *s, double x, double y, double z, double rad, double hl, int mat)
{
    return add(s, P_CYLX, x, y, z, hl, rad, rad, 0.0, mat);
}
static Prim *sph(Scene *s, double x, double y, double z, double rad, int mat)
{
    return add(s, P_SPH, x, y, z, rad, rad, rad, 0.0, mat);
}
static void cut_hole(Prim *p, double x, double y, double rad) { p->cut = C_CYLZ; p->cc[0] = x; p->cc[1] = y; p->ch[0] = rad; }
static void cut_box(Prim *p, double x, double y, double z, double hx, double hy, double hz)
{
    p->cut = C_BOX; p->cc[0] = x; p->cc[1] = y; p->cc[2] = z; p->ch[0] = hx; p->ch[1] = hy; p->ch[2] = hz;
}
/* Both sides: x and -x. */
static void box2(Scene *s, double x, double y, double z, double hx, double hy, double hz, double r, int mat, double roll)
{
    box(s, -x, y, z, hx, hy, hz, r, mat)->roll = -roll;
    box(s, x, y, z, hx, hy, hz, r, mat)->roll = roll;
}

/* ---- the eleven designs (eye at the origin looking down +z, sight line = z axis) ---- */

static void rail_teeth(Scene *s, double y, double z0, int n, double hw, int mat)
{
    for (int i = 0; i < n; ++i) box(s, 0.0, y, z0 + i * 0.0105, hw, 0.0016, 0.0026, 0.0004, mat);
}

static void build(int w, Scene *s)
{
    memset(s, 0, sizeof *s);
    Prim *p;
    switch (w) {
    case 0: {   /* VIPER 9: three-dot pistol, U notch at the back of the slide */
        const double zr = 0.105, zf = 0.25;
        s->zf = zf;
        box(s, 0, -0.0125, 0.185, 0.0125, 0.0095, 0.085, 0.0022, M_BLACK);
        p = box(s, 0, -0.0005, zr + 0.004, 0.0115, 0.0045, 0.003, 0.0008, M_STEEL);
        cut_box(p, 0, 0.0035, zr + 0.004, 0.0017, 0.0040, 0.01);
        cylz(s, -0.0062, -0.0012, zr + 0.0008, 0.0011, 0.0002, M_WHITE);
        cylz(s, 0.0062, -0.0012, zr + 0.0008, 0.0011, 0.0002, M_WHITE);
        box(s, 0, -0.0032, zf, 0.0013, 0.0032, 0.0025, 0.0004, M_STEEL);
        cylz(s, 0, -0.0018, zf - 0.0026, 0.0010, 0.0002, M_WHITE);
        box(s, 0, -0.030, 0.15, 0.012, 0.008, 0.05, 0.003, M_POLY);
        break;
    }
    case 1: {   /* COBRA: stainless revolver, top-strap groove, ramp with a red insert */
        const double zf = 0.26;
        s->zf = zf;
        p = box(s, 0, -0.0085, 0.13, 0.0085, 0.0045, 0.035, 0.0015, M_STAINLESS);
        cut_box(p, 0, -0.004, 0.13, 0.0016, 0.0022, 0.06);
        box(s, 0, -0.020, 0.095, 0.010, 0.012, 0.008, 0.002, M_STAINLESS);
        box(s, 0, -0.012, 0.086, 0.0045, 0.004, 0.007, 0.001, M_STEEL)->pitch = -20.0;
        cylz(s, 0, -0.024, 0.19, 0.019, 0.02, M_STAINLESS);
        cylz(s, 0, -0.016, 0.23, 0.0085, 0.035, M_STAINLESS);
        box(s, 0, -0.0065, 0.23, 0.0032, 0.0022, 0.035, 0.0008, M_STAINLESS);
        box(s, 0, -0.0032, zf, 0.0012, 0.0032, 0.007, 0.0003, M_STEEL)->pitch = 25.0;
        box(s, 0, -0.0016, zf - 0.002, 0.00125, 0.0012, 0.0015, 0.0002, M_RED);
        break;
    }
    case 2: {   /* HORNET: SMG, rotary drum diopter, hooded front ring */
        const double zr = 0.07, zf = 0.26;
        s->zf = zf;
        box(s, 0, -0.036, 0.20, 0.017, 0.013, 0.15, 0.002, M_STEEL);
        box(s, 0, -0.0225, 0.20, 0.006, 0.0015, 0.15, 0.0005, M_STEEL);
        p = cylx(s, 0, -0.004, zr, 0.011, 0.0075, M_STEEL);
        cut_hole(p, 0, 0, 0.0022);
        box2(s, 0.0135, -0.008, zr, 0.0025, 0.013, 0.010, 0.001, M_STEEL, 0.0);
        for (int k = 0; k < 6; ++k) box2(s, 0.0135, -0.018 + k * 0.0036, zr - 0.0102, 0.0024, 0.0005, 0.0004, 0.0002, M_STEEL, 0.0);
        box(s, 0, -0.019, zr, 0.016, 0.004, 0.011, 0.001, M_STEEL);
        p = cylz(s, 0, 0, zf, 0.0082, 0.004, M_STEEL);
        cut_hole(p, 0, 0, 0.0068);
        box(s, 0, -0.0115, zf, 0.0035, 0.0045, 0.004, 0.0005, M_STEEL);
        box(s, 0, -0.0045, zf, 0.0011, 0.0045, 0.001, 0.0003, M_STEEL);
        cylz(s, 0, -0.030, zf + 0.06, 0.007, 0.05, M_STEEL);
        break;
    }
    case 3: {   /* MAMBA: tan machine pistol, square notch, eared post */
        const double zr = 0.085, zf = 0.21;
        s->zf = zf;
        box(s, 0, -0.022, 0.16, 0.017, 0.014, 0.07, 0.004, M_TAN);
        p = box(s, 0, -0.0035, zr, 0.012, 0.0055, 0.0035, 0.0008, M_BLACK);
        cut_box(p, 0, 0.002, zr, 0.0022, 0.0045, 0.01);
        box(s, 0, -0.010, zf, 0.0075, 0.0025, 0.004, 0.0006, M_BLACK);
        box(s, 0, -0.0040, zf, 0.0011, 0.0040, 0.0012, 0.0003, M_BLACK);
        box2(s, 0.0062, -0.003, zf, 0.0013, 0.006, 0.003, 0.0004, M_BLACK, 0.0);
        break;
    }
    case 4: {   /* RAPTOR: winged peep on a railed receiver, A-frame front tower */
        const double zr = 0.075, zf = 0.30;
        s->zf = zf;
        box(s, 0, -0.042, 0.26, 0.0115, 0.008, 0.21, 0.0015, M_BLACK);
        box(s, 0, -0.0315, 0.26, 0.0105, 0.0025, 0.21, 0.0008, M_BLACK);
        rail_teeth(s, -0.0275, 0.10, 14, 0.0105, M_BLACK);
        box(s, 0, -0.026, zr, 0.016, 0.004, 0.014, 0.001, M_BLACK);
        p = box(s, 0, -0.004, zr, 0.0085, 0.0125, 0.002, 0.0015, M_BLACK);
        cut_hole(p, 0, 0, 0.0025);
        box2(s, 0.012, -0.008, zr, 0.0022, 0.016, 0.008, 0.001, M_BLACK, 0.0);
        for (int k = 0; k < 7; ++k) box2(s, 0.012, -0.020 + k * 0.0034, zr - 0.0082, 0.0021, 0.0005, 0.0004, 0.0002, M_BLACK, 0.0);
        box(s, 0, -0.040, 0.40, 0.016, 0.014, 0.06, 0.003, M_POLY);
        box(s, 0, -0.030, zf, 0.006, 0.007, 0.006, 0.001, M_STEEL);
        box2(s, 0.0062, -0.014, zf, 0.0016, 0.012, 0.0035, 0.0005, M_STEEL, 14.0);
        box(s, 0, -0.0075, zf, 0.0012, 0.0075, 0.0010, 0.0003, M_STEEL);
        box2(s, 0.0068, -0.0035, zf, 0.0011, 0.006, 0.0025, 0.0004, M_STEEL, 0.0);
        cylz(s, 0, -0.034, zf + 0.12, 0.0075, 0.12, M_STEEL);
        break;
    }
    case 5: {   /* FALCON: olive bullpup, ring on the carry handle, hooded post */
        const double zr = 0.08, zf = 0.30;
        s->zf = zf;
        box(s, 0, -0.050, 0.24, 0.026, 0.020, 0.20, 0.004, M_OLIVE);
        box(s, 0, -0.026, 0.24, 0.0075, 0.004, 0.17, 0.001, M_OLIVE);
        p = cylz(s, 0, 0, zr, 0.0095, 0.003, M_BLACK);
        cut_hole(p, 0, 0, 0.0048);
        box(s, 0, -0.0145, zr, 0.0055, 0.0065, 0.006, 0.001, M_BLACK);
        box2(s, 0.0058, -0.003, zf, 0.0012, 0.0075, 0.003, 0.0004, M_OLIVE, 0.0);
        box(s, 0, 0.0057, zf, 0.0070, 0.0012, 0.003, 0.0004, M_OLIVE);
        box(s, 0, -0.0055, zf, 0.0011, 0.0055, 0.001, 0.0003, M_BLACK);
        box(s, 0, -0.0145, zf, 0.0075, 0.004, 0.005, 0.0008, M_OLIVE);
        break;
    }
    case 6: {   /* HAWK: marksman, diopter cup, globe front */
        const double zr = 0.065, zf = 0.38;
        s->zf = zf;
        box(s, 0, -0.030, 0.34, 0.013, 0.008, 0.28, 0.0015, M_STEEL);
        box(s, 0, -0.047, 0.54, 0.022, 0.016, 0.10, 0.004, M_TAN);
        box(s, 0, -0.060, 0.05, 0.022, 0.020, 0.04, 0.006, M_TAN);
        p = cylz(s, 0, 0, zr, 0.0165, 0.006, M_BLACK);
        cut_hole(p, 0, 0, 0.0035);
        p = cylz(s, 0, 0, zr - 0.0065, 0.007, 0.0008, M_STEEL);
        cut_hole(p, 0, 0, 0.0035);
        box(s, 0, -0.019, zr, 0.006, 0.004, 0.012, 0.001, M_STEEL);
        p = cylz(s, 0, 0, zf, 0.0085, 0.009, M_STEEL);
        cut_hole(p, 0, 0, 0.0072);
        box(s, 0, -0.0035, zf, 0.0009, 0.0035, 0.0008, 0.0002, M_STEEL);
        box(s, 0, -0.013, zf, 0.004, 0.0045, 0.009, 0.0006, M_STEEL);
        break;
    }
    case 7: {   /* GRIZZLY: LMG, notch in a ladder leaf, heavy guarded post */
        const double zr = 0.085, zf = 0.34;
        s->zf = zf;
        box(s, 0, -0.045, 0.30, 0.030, 0.016, 0.24, 0.003, M_BLACK);
        for (int k = 0; k < 4; ++k) box(s, -0.021 + 0.014 * k, -0.028, 0.32, 0.0022, 0.0015, 0.20, 0.0005, M_BLACK);
        p = box(s, 0, -0.010, zr, 0.021, 0.0105, 0.0018, 0.0006, M_STEEL);
        cut_box(p, 0, 0.003, zr, 0.0032, 0.0075, 0.01);
        box2(s, 0.024, -0.016, zr, 0.0022, 0.017, 0.004, 0.0006, M_STEEL, 0.0);
        box(s, 0, -0.028, zr, 0.026, 0.004, 0.008, 0.001, M_STEEL);
        box(s, 0, -0.022, zf, 0.010, 0.007, 0.006, 0.001, M_STEEL);
        box(s, 0, -0.008, zf, 0.0016, 0.008, 0.0014, 0.0004, M_STEEL);
        box2(s, 0.0085, -0.006, zf, 0.0017, 0.011, 0.004, 0.0005, M_STEEL, 0.0);
        cylz(s, 0, -0.030, zf + 0.08, 0.011, 0.08, M_STEEL);
        break;
    }
    case 8: {   /* BULLDOG: pump shotgun, winged ghost ring, fibre bead */
        const double zr = 0.09, zf = 0.38;
        s->zf = zf;
        box(s, 0, -0.036, 0.24, 0.015, 0.012, 0.20, 0.002, M_BLACK);
        cylz(s, 0, -0.019, 0.50, 0.0105, 0.17, M_STEEL);
        box(s, 0, -0.0075, 0.50, 0.002, 0.0012, 0.17, 0.0004, M_STEEL);
        p = cylz(s, 0, 0, zr, 0.0085, 0.0022, M_BLACK);
        cut_hole(p, 0, 0, 0.0066);
        box(s, 0, -0.0125, zr, 0.0018, 0.004, 0.0022, 0.0004, M_BLACK);
        box2(s, 0.0115, -0.006, zr, 0.0024, 0.0115, 0.007, 0.0008, M_BLACK, 0.0);
        box(s, 0, -0.021, zr, 0.0145, 0.0045, 0.010, 0.001, M_BLACK);
        box(s, 0, -0.0045, zf, 0.0009, 0.0035, 0.004, 0.0003, M_STEEL);
        sph(s, 0, -0.0012, zf - 0.002, 0.0016, M_ORANGE);
        break;
    }
    case 9: {   /* JACKAL: double barrel, no rear sight: rib between the barrels to a brass bead */
        const double zf = 0.48;
        s->zf = zf;
        cylz(s, -0.0128, -0.0175, 0.40, 0.0125, 0.33, M_STEEL);
        cylz(s, 0.0128, -0.0175, 0.40, 0.0125, 0.33, M_STEEL);
        box(s, 0, -0.005, 0.40, 0.0045, 0.0015, 0.33, 0.0004, M_STEEL);
        sph(s, 0, -0.0017, zf, 0.0017, M_BRASS);
        box(s, 0, -0.030, 0.06, 0.030, 0.016, 0.02, 0.004, M_STEEL);
        box(s, 0, -0.042, 0.30, 0.020, 0.008, 0.12, 0.004, M_WOOD);
        break;
    }
    case SIGHT_RD_RIFLE: {   /* reflex sight on a rail: square hood, rounded window, LED housing, rail and receiver below */
        const double zs = 0.18;
        s->zf = 3.0;                                       /* the eye is on the target: the sight is a touch soft */
        p = box(s, 0, -0.002, zs, 0.0245, 0.0245, 0.022, 0.005, M_BLACK);           /* hood */
        cut_box(p, 0, 0.0, zs, 0.0175, 0.0155, 0.06);
        p->cr = 0.0045;
        p = box(s, 0, 0.0185, zs + 0.016, 0.0215, 0.0035, 0.010, 0.002, M_BLACK);   /* sunshade lip over the front */
        box(s, 0, -0.0165, zs - 0.012, 0.0045, 0.0022, 0.004, 0.0008, M_BLACK);     /* LED emitter at the window foot */
        cylx(s, -0.0262, -0.006, zs - 0.004, 0.0042, 0.0025, M_POLY);              /* brightness buttons */
        cylx(s, -0.0262, -0.006, zs + 0.008, 0.0042, 0.0025, M_POLY);
        box(s, 0, -0.031, zs, 0.0205, 0.0075, 0.024, 0.003, M_BLACK);               /* body below the window */
        box(s, 0, -0.0415, zs, 0.0165, 0.0035, 0.020, 0.0012, M_BLACK);             /* rail clamp */
        cylx(s, -0.0175, -0.0415, zs, 0.0030, 0.0020, M_STEEL);                    /* clamp bolt */
        box(s, 0, -0.0612, 0.25, 0.0205, 0.0150, 0.20, 0.003, M_STEEL);             /* receiver */
        box(s, 0, -0.0465, 0.25, 0.0110, 0.0020, 0.20, 0.0008, M_BLACK);            /* rail */
        rail_teeth(s, -0.0440, 0.06, 28, 0.0110, M_BLACK);
        s->glass = 1;
        s->gz = zs + 0.012; s->gx = 0.0175; s->gy = 0.0155; s->gr = 0.0045;
        break;
    }
    case SIGHT_RD_PISTOL: {  /* mini red dot cut into a pistol slide */
        const double zs = 0.14;
        s->zf = 3.0;
        p = box(s, 0, -0.0035, zs, 0.0140, 0.0165, 0.012, 0.004, M_BLACK);          /* hood */
        cut_box(p, 0, 0.0, zs, 0.0105, 0.0115, 0.05);
        p->cr = 0.0032;
        box(s, 0, -0.0125, zs - 0.007, 0.0030, 0.0016, 0.003, 0.0006, M_BLACK);     /* emitter */
        cylx(s, -0.0148, -0.009, zs, 0.0028, 0.0015, M_POLY);                       /* button */
        box(s, 0, -0.0215, zs, 0.0130, 0.0045, 0.016, 0.0018, M_BLACK);             /* plate */
        box(s, 0, -0.0345, 0.17, 0.0125, 0.0095, 0.10, 0.0022, M_BLACK);            /* slide */
        for (int k = 0; k < 6; ++k)                                                  /* rear serrations */
            box(s, -0.0128, -0.0345, 0.080 + k * 0.004, 0.0006, 0.0085, 0.0010, 0.0002, M_STEEL);
        box(s, 0, -0.026, 0.235, 0.0013, 0.0032, 0.0025, 0.0004, M_STEEL);          /* co-witness front post */
        box(s, 0, -0.054, 0.15, 0.012, 0.008, 0.05, 0.003, M_POLY);                 /* frame */
        s->glass = 1;
        s->gz = zs + 0.006; s->gx = 0.0105; s->gy = 0.0115; s->gr = 0.0032;
        break;
    }
    default: {  /* LONGBOW: sniper backup irons, low notch blade, thin eared post */
        const double zr = 0.10, zf = 0.42;
        s->zf = zf;
        box(s, 0, -0.030, 0.32, 0.014, 0.009, 0.22, 0.0015, M_STEEL);
        box(s, 0, -0.0195, 0.30, 0.0105, 0.0015, 0.12, 0.0005, M_BLACK);
        rail_teeth(s, -0.0165, 0.20, 10, 0.0105, M_BLACK);
        box(s, 0, -0.060, 0.03, 0.030, 0.025, 0.05, 0.006, M_OLIVE);
        p = box(s, 0, -0.0065, zr, 0.017, 0.0065, 0.0018, 0.0005, M_STEEL);
        cut_box(p, 0, 0.0015, zr, 0.0016, 0.0035, 0.01);
        box(s, 0, -0.0155, zr, 0.019, 0.003, 0.006, 0.0008, M_STEEL);
        cylz(s, 0, -0.020, 0.60, 0.0085, 0.20, M_STEEL);
        box(s, 0, -0.0145, zf, 0.004, 0.004, 0.006, 0.0006, M_STEEL);
        box(s, 0, -0.0048, zf, 0.0008, 0.0048, 0.0008, 0.0002, M_STEEL);
        box2(s, 0.0055, -0.002, zf, 0.0008, 0.0075, 0.002, 0.0002, M_STEEL, 0.0);
        break;
    }
    }
}

/* ---- distance field ---- */

static double len2(double x, double y) { return sqrt(x * x + y * y); }
static double len3(double x, double y, double z) { return sqrt(x * x + y * y + z * z); }
static double dmax(double a, double b) { return a > b ? a : b; }
static double dmin(double a, double b) { return a < b ? a : b; }

static double sd_box(double x, double y, double z, const double h[3], double r)
{
    const double qx = fabs(x) - (h[0] - r), qy = fabs(y) - (h[1] - r), qz = fabs(z) - (h[2] - r);
    return len3(dmax(qx, 0), dmax(qy, 0), dmax(qz, 0)) + dmin(dmax(qx, dmax(qy, qz)), 0.0) - r;
}

static double sd_cyl(double a, double b, double axial, double rad, double hl)
{
    const double d0 = len2(a, b) - rad, d1 = fabs(axial) - hl;
    return dmin(dmax(d0, d1), 0.0) + len2(dmax(d0, 0), dmax(d1, 0));
}

static double prim_d(const Prim *p, const double w[3])
{
    double x = w[0] - p->c[0], y = w[1] - p->c[1], z = w[2] - p->c[2];
    if (p->roll != 0.0) {                                 /* object turned by roll: undo it */
        const double a = -p->roll * PI / 180.0, c = cos(a), s = sin(a);
        const double nx = c * x - s * y, ny = s * x + c * y;
        x = nx; y = ny;
    }
    if (p->pitch != 0.0) {
        const double a = -p->pitch * PI / 180.0, c = cos(a), s = sin(a);
        const double ny = c * y - s * z, nz = s * y + c * z;
        y = ny; z = nz;
    }
    double d;
    switch (p->type) {
    case P_CYLZ: d = sd_cyl(x, y, z, p->h[0], p->h[2]); break;
    case P_CYLX: d = sd_cyl(y, z, x, p->h[1], p->h[0]); break;
    case P_SPH:  d = len3(x, y, z) - p->h[0]; break;
    default:     d = sd_box(x, y, z, p->h, p->r); break;
    }
    if (p->cut == C_CYLZ) {
        d = dmax(d, -(len2(w[0] - p->cc[0], w[1] - p->cc[1]) - p->ch[0]));
    } else if (p->cut == C_BOX) {
        d = dmax(d, -sd_box(w[0] - p->cc[0], w[1] - p->cc[1], w[2] - p->cc[2], p->ch, p->cr));
    }
    return d;
}

static double scene_d(const Scene *s, const double w[3], int *mat)
{
    double best = 1e9;
    int m = 0;
    for (int i = 0; i < s->n; ++i) {
        const double d = prim_d(&s->p[i], w);
        if (d < best) { best = d; m = s->p[i].mat; }
    }
    if (mat) *mat = m;
    return best;
}

/* ---- shading ---- */

static double hash3(int x, int y, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (double)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0;
}

static double vnoise(double x, double y, double z)
{
    const int ix = (int)floor(x), iy = (int)floor(y), iz = (int)floor(z);
    double fx = x - ix, fy = y - iy, fz = z - iz;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy); fz = fz * fz * (3 - 2 * fz);
    double v = 0.0;
    for (int k = 0; k < 8; ++k) {
        const int dx = k & 1, dy = (k >> 1) & 1, dz = k >> 2;
        v += hash3(ix + dx, iy + dy, iz + dz) * (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * (dz ? fz : 1 - fz);
    }
    return v;
}

static void normal_at(const Scene *s, const double p[3], double n[3])
{
    const double e = 0.00012;
    for (int i = 0; i < 3; ++i) {
        double a[3] = { p[0], p[1], p[2] }, b[3] = { p[0], p[1], p[2] };
        a[i] += e; b[i] -= e;
        n[i] = scene_d(s, a, NULL) - scene_d(s, b, NULL);
    }
    const double l = len3(n[0], n[1], n[2]);
    for (int i = 0; i < 3; ++i) n[i] = l > 0 ? n[i] / l : (i == 1);
}

static double soft_shadow(const Scene *s, const double p[3], const double L[3])
{
    double res = 1.0, t = 0.0006;
    for (int i = 0; i < 48 && t < 0.25; ++i) {
        const double q[3] = { p[0] + L[0] * t, p[1] + L[1] * t, p[2] + L[2] * t };
        const double d = scene_d(s, q, NULL);
        if (d < 1e-6) return 0.0;
        res = dmin(res, 14.0 * d / t);
        t += dmax(d, 0.0004);
    }
    return res < 0 ? 0 : res;
}

static double ambient_occ(const Scene *s, const double p[3], const double n[3])
{
    double occ = 0.0, w = 1.0;
    for (int i = 1; i <= 5; ++i) {
        const double h = 0.0018 * i;
        const double q[3] = { p[0] + n[0] * h, p[1] + n[1] * h, p[2] + n[2] * h };
        occ += (h - scene_d(s, q, NULL)) * w;
        w *= 0.6;
    }
    occ = 1.0 - occ * 90.0;
    return occ < 0.15 ? 0.15 : (occ > 1.0 ? 1.0 : occ);
}

/* One ray: returns alpha (0 sky / 1 hit); rgb linear, depth z. */
static int trace(const Scene *s, const double dir[3], double rgb[3], double *depth)
{
    double t = 0.02;
    int mat = 0;
    for (int i = 0; i < 220 && t < 1.6; ++i) {
        const double p[3] = { dir[0] * t, dir[1] * t, dir[2] * t };
        const double d = scene_d(s, p, &mat);
        if (d < 2e-6 + t * 4e-5) {
            double n[3];
            normal_at(s, p, n);
            const Mat *m = &k_mat[mat];
            static const double L0[3] = { 0.0, 0.86, 0.50 };      /* sun high and a little ahead */
            const double ll = len3(L0[0], L0[1], L0[2]);
            const double L[3] = { L0[0] / ll, L0[1] / ll, L0[2] / ll };
            const double V[3] = { -dir[0], -dir[1], -dir[2] };
            const double ndl = dmax(0.0, n[0] * L[0] + n[1] * L[1] + n[2] * L[2]);
            const double sh = ndl > 0.0 ? soft_shadow(s, p, L) : 0.0;
            const double ao = ambient_occ(s, p, n);
            /* grain: parkerising, machining, cerakote speckle; wood grain along the barrel */
            double g = (vnoise(p[0] * 5200, p[1] * 5200, p[2] * 5200) - 0.5) * 0.55 +
                       (vnoise(p[0] * 1500, p[1] * 1500, p[2] * 1500) - 0.5) * 0.30 +
                       (vnoise(p[0] * 300, p[1] * 300, p[2] * 300) - 0.5) * 0.15;
            double alb[3] = { m->alb[0], m->alb[1], m->alb[2] };
            const double gk = 1.0 + m->grain * g * 1.6;
            if (m->wood) {
                const double gr = 0.5 + 0.5 * sin(p[0] * 2200.0 + 6.0 * vnoise(p[0] * 300, p[1] * 300, p[2] * 40));
                for (int k = 0; k < 3; ++k) alb[k] *= 0.75 + 0.45 * gr;
            }
            for (int k = 0; k < 3; ++k) alb[k] *= gk;
            /* edge wear: convex edges (positive Laplacian of the field) show brighter bare metal */
            double lap = -6.0 * scene_d(s, p, NULL);
            for (int k = 0; k < 3; ++k) {
                double a[3] = { p[0], p[1], p[2] }, b[3] = { p[0], p[1], p[2] };
                a[k] += 0.00035; b[k] -= 0.00035;
                lap += scene_d(s, a, NULL) + scene_d(s, b, NULL);
            }
            double wear = lap * 2600.0 * (0.6 + 0.8 * vnoise(p[0] * 900, p[1] * 900, p[2] * 900));
            wear = wear < 0 ? 0 : (wear > 1 ? 1 : wear);
            double spec_k = m->spec;
            if (mat == M_STEEL || mat == M_BLACK) {
                for (int k = 0; k < 3; ++k) alb[k] += (0.30 - alb[k]) * wear * 0.55;
                spec_k += wear * 0.5;
            } else if (mat == M_TAN || mat == M_OLIVE) {
                for (int k = 0; k < 3; ++k) alb[k] += (0.22 - alb[k]) * wear * 0.35;
            }
            const double sky[3] = { 0.55, 0.60, 0.70 }, gnd[3] = { 0.22, 0.19, 0.14 }, key[3] = { 1.65, 1.55, 1.40 };
            const double up = 0.5 + 0.5 * n[1];
            double H[3] = { L[0] + V[0], L[1] + V[1], L[2] + V[2] };
            const double hl = len3(H[0], H[1], H[2]);
            for (int k = 0; k < 3; ++k) H[k] /= hl;
            const double ndh = dmax(0.0, n[0] * H[0] + n[1] * H[1] + n[2] * H[2]);
            const double ndv = dmax(0.0, n[0] * V[0] + n[1] * V[1] + n[2] * V[2]);
            const double fres = 0.08 + 0.92 * pow(1.0 - ndv, 5.0);
            const double rough = 1.0 + 0.35 * g;                /* the grain breaks up the highlight */
            const double spec = spec_k * pow(ndh, m->shin * rough) * (m->shin + 8.0) / (8.0 * PI) * sh;
            const double rd = 2.0 * (n[0] * dir[0] + n[1] * dir[1] + n[2] * dir[2]);
            const double ry = dir[1] - rd * n[1];
            const double env = dmax(0.0, dmin(1.0, (ry + 0.2) / 0.8));
            for (int k = 0; k < 3; ++k) {
                const double amb = (sky[k] * up + gnd[k] * (1.0 - up)) * ao * 0.62;
                const double refl = spec_k * (gnd[k] + (sky[k] * 1.3 - gnd[k]) * env) * ao * (0.15 + 0.85 * fres) * 0.16;
                rgb[k] = alb[k] * (amb + key[k] * ndl * sh) + spec * key[k] * 0.45 + refl + m->alb[k] * m->emis;
            }
            *depth = p[2];
            return 1;
        }
        t += d * 0.85;
    }
    rgb[0] = rgb[1] = rgb[2] = 0.0;
    *depth = 0.0;
    return 0;
}

static double tonemap(double v)
{
    v = 1.0 - exp(-v * 1.15);
    return pow(v < 0 ? 0 : v, 1.0 / 2.2);
}

/* Renders gun w into out (SIGHT_W x SIGHT_H RGBA). */
static void render_sight(int w, uint8_t *out)
{
    static Scene sc;
    build(w, &sc);
    const double tf = tan(SIGHT_FOV_DEG * 0.5 * PI / 180.0);
    const int W = SIGHT_W, H = SIGHT_H;
    static float col[SIGHT_W * SIGHT_H][3], alp[SIGHT_W * SIGHT_H], coc[SIGHT_W * SIGHT_H];
    const double K = 0.30;                                /* depth-of-field strength, texels per dioptre */
    int j;
#pragma omp parallel for schedule(dynamic, 2)
    for (j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            double acc[3] = { 0, 0, 0 }, a = 0.0, zsum = 0.0;
            for (int sy = 0; sy < SS; ++sy)
                for (int sx = 0; sx < SS; ++sx) {
                    const double xr = SIGHT_REF_X0 + (i + (sx + 0.5) / SS) * ((427.0 - SIGHT_REF_X0) / W);
                    const double yr = SIGHT_REF_Y0 + (j + (sy + 0.5) / SS) * ((480.0 - SIGHT_REF_Y0) / H);
                    double d[3] = { (xr - 427.0) / 240.0 * tf, (240.0 - yr) / 240.0 * tf, 1.0 };
                    const double l = len3(d[0], d[1], d[2]);
                    for (int k = 0; k < 3; ++k) d[k] /= l;
                    double rgb[3], z;
                    if (trace(&sc, d, rgb, &z)) {
                        for (int k = 0; k < 3; ++k) acc[k] += rgb[k];
                        a += 1.0;
                        zsum += z;
                    } else if (sc.glass) {                    /* the lens: a faint blue-violet coating, brighter at the top */
                        const double gx = d[0] / d[2] * sc.gz, gy = d[1] / d[2] * sc.gz;
                        const double qx = fabs(gx) - (sc.gx - sc.gr), qy = fabs(gy) - (sc.gy - sc.gr);
                        const double sd = len2(dmax(qx, 0), dmax(qy, 0)) + dmin(dmax(qx, qy), 0.0) - sc.gr;
                        if (sd < 0.0) {
                            const double up = 0.5 + 0.5 * gy / sc.gy;          /* sky reflection at the top */
                            const double ga = 0.10 + 0.10 * up * up;
                            const double gc[3] = { 0.30 + 0.25 * up, 0.36 + 0.25 * up, 0.62 + 0.20 * up };
                            for (int k = 0; k < 3; ++k) acc[k] += gc[k] * ga;
                            a += ga;
                            zsum += sc.gz * ga;
                        }
                    }
                }
            const int idx = j * W + i;
            alp[idx] = (float)(a / (SS * SS));
            for (int k = 0; k < 3; ++k) col[idx][k] = a > 0 ? (float)(acc[k] / a) : 0.0f;
            double c = 0.0;
            if (a > 0) {
                const double z = zsum / a;
                c = K * fabs(1.0 / z - 1.0 / sc.zf);
                if (c > 7.0) c = 7.0;
            }
            coc[idx] = (float)c;
        }
    /* Depth of field: scatter-as-gather (a sample spreads over its own circle of confusion). */
    const int R = 7;
#pragma omp parallel for schedule(dynamic, 2)
    for (j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            double sw = 0.0, sa = 0.0, sc3[3] = { 0, 0, 0 };
            for (int dy = -R; dy <= R; ++dy)
                for (int dx = -R; dx <= R; ++dx) {
                    int x = i + dx, y = j + dy;
                    if (y < 0 || y >= H) continue;
                    if (x < 0) continue;
                    if (x >= W) x = 2 * W - 1 - x;             /* mirrored across the centre line */
                    const int k = y * W + x;
                    const double dist = sqrt((double)(dx * dx + dy * dy));
                    const double c = coc[k] < 0.5 ? 0.5 : coc[k];
                    if (dist > c + 0.5) continue;
                    const double wt = 1.0 / (c * c);
                    sw += wt;
                    sa += wt * alp[k];
                    for (int q = 0; q < 3; ++q) sc3[q] += wt * alp[k] * col[k][q];
                }
            uint8_t *o = out + ((size_t)j * W + i) * 4;
            const double a = sw > 0 ? sa / sw : 0.0;
            for (int q = 0; q < 3; ++q) {
                const double v = sa > 0 ? tonemap(sc3[q] / sa) : 0.0;
                const double dither = (hash3(i, j, q + 7 * w) - 0.5) / 255.0;
                const double vv = (v + dither) * 255.0 + 0.5;
                o[q] = (uint8_t)(vv < 0 ? 0 : (vv > 255 ? 255 : vv));
            }
            const double av = a * 255.0 + 0.5;
            o[3] = (uint8_t)(av > 255 ? 255 : av);
        }
}

/* The logo (user): design/logo/logo_title.bmp from tools/logo/make_logo.py, a 32-bit bottom-up BGRA BMP of
 * SIGHT_W x SIGHT_H, found from the output's folder (<repo>/assets/.. -> <repo>/design/logo). */
static int load_logo(const char *out_path, uint8_t *dst)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", out_path);
    char *sl = strrchr(p, '/'), *bs = strrchr(p, '\\');
    if (bs > sl) sl = bs;
    if (sl) sl[1] = '\0'; else p[0] = '\0';
    strncat(p, "../design/logo/logo_title.bmp", sizeof p - strlen(p) - 1);
    FILE *f = fopen(p, "rb");
    if (!f) { fprintf(stderr, "sights: %s missing (run tools/logo/make_logo.py)\n", p); return 0; }
    uint8_t hd[54];
    int ok = fread(hd, 1, 54, f) == 54 && hd[0] == 'B' && hd[1] == 'M';
    const int off = hd[10] | hd[11] << 8, w = hd[18] | hd[19] << 8, h = hd[22] | hd[23] << 8, bpp = hd[28];
    ok = ok && w == SIGHT_W && h == SIGHT_H && bpp == 32 && fseek(f, off, SEEK_SET) == 0;
    for (int y = SIGHT_H - 1; ok && y >= 0; --y)
        for (int x = 0; x < SIGHT_W && ok; ++x) {
            uint8_t px[4];
            ok = fread(px, 1, 4, f) == 4;
            uint8_t *o = dst + ((size_t)y * SIGHT_W + x) * 4;
            o[0] = px[2]; o[1] = px[1]; o[2] = px[0]; o[3] = px[3];
        }
    fclose(f);
    if (!ok) fprintf(stderr, "sights: %s is not a %dx%d 32-bit BMP\n", p, SIGHT_W, SIGHT_H);
    return ok;
}

int sights_write(const char *path)
{
    static uint8_t img[SIGHT_COUNT * SIGHT_BYTES];
    if (!load_logo(path, img + (size_t)SIGHT_LOGO * SIGHT_BYTES)) return 1;
    for (int w = 0; w < SIGHT_LOGO; ++w) {
        render_sight(w, img + (size_t)w * SIGHT_BYTES);
        printf("  sight %d/%d\n", w + 1, SIGHT_LOGO);
        fflush(stdout);
    }
    const OutSection sec[1] = { { SIGSEC_IMAGES, SIGHT_COUNT, SIGHT_BYTES, sizeof img, img } };
    uint32_t crc = 0, size = 0;
    const int r = mapfile_write(SIGHTSFILE_MAGIC, SIGHTSFILE_VERSION, 0, sec, 1, path, &crc, &size);
    if (r) { fprintf(stderr, "sights write failed (%d): %s\n", r, path); return 1; }
    printf("SIGHTS %s size=%u crc32=%08X %dx%d x %d\n", path, size, crc, SIGHT_W, SIGHT_H, SIGHT_COUNT);
    return 0;
}

/* Dev: one gun's picture as a BMP (mirrored to the full view) for a quick look. */
int sights_preview(const char *path, int w)
{
    static uint8_t img[SIGHT_BYTES];
    render_sight(w, img);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    const int W2 = SIGHT_W * 2, H = SIGHT_H, row = W2 * 3;
    const uint32_t size = 54u + (uint32_t)(row * H);
    uint8_t hd[54] = { 'B', 'M' };
    hd[2] = (uint8_t)size; hd[3] = (uint8_t)(size >> 8); hd[4] = (uint8_t)(size >> 16); hd[5] = (uint8_t)(size >> 24);
    hd[10] = 54; hd[14] = 40;
    hd[18] = (uint8_t)W2; hd[19] = (uint8_t)(W2 >> 8);
    hd[22] = (uint8_t)H; hd[23] = (uint8_t)(H >> 8);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    for (int y = H - 1; y >= 0; --y)
        for (int x = 0; x < W2; ++x) {
            const int sx = x < SIGHT_W ? x : W2 - 1 - x;
            const uint8_t *p = img + ((size_t)y * SIGHT_W + sx) * 4;
            const double a = p[3] / 255.0;
            /* over a sky-and-grass backdrop */
            const double bg[3] = { y < H * 0.45 ? 200 : 110, y < H * 0.45 ? 205 : 118, y < H * 0.45 ? 214 : 70 };
            const uint8_t px[3] = { (uint8_t)(p[2] * a + bg[2] * (1 - a)), (uint8_t)(p[1] * a + bg[1] * (1 - a)),
                                    (uint8_t)(p[0] * a + bg[0] * (1 - a)) };
            fwrite(px, 1, 3, f);
        }
    fclose(f);
    return 0;
}
