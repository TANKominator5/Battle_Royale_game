/*
 * Survive Royale baker - sound effects (M30). Every sound is synthesised from
 * own recipes: filtered noise bursts, damped resonances, pitch sweeps and
 * envelopes, plus an outdoor tail and terrain echoes for the gunshots. Output
 * is mono 16-bit at SND_RATE in sounds.bin (shared/soundsfile.h). Deterministic.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "baker.h"
#include "soundsfile.h"

#define R      ((double)SND_RATE)
#define TWO_PI 6.283185307179586

/* ---- noise and filters ---------------------------------------------------- */

static uint64_t g_rng = 0x5EED5EED5EEDull;
static void   seed(uint64_t s) { g_rng = s * 0x9E3779B97F4A7C15ull + 0x1234567ull; }
static double rnd(void)                         /* uniform [-1, 1) */
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17;
    return (double)(g_rng >> 11) * (2.0 / 9007199254740992.0) - 1.0;
}
static double urnd(double a, double b) { return a + (b - a) * 0.5 * (rnd() + 1.0); }

typedef struct Biquad { double b0, b1, b2, a1, a2, x1, x2, y1, y2; } Biquad;

static void bq_set(Biquad *q, int type, double f, double Q)   /* RBJ: 0 low, 1 high, 2 band (0 dB peak) */
{
    if (f > R * 0.45) f = R * 0.45;
    const double w = TWO_PI * f / R, c = cos(w), al = sin(w) / (2.0 * Q);
    double b0, b1, b2;
    if (type == 0) { b0 = (1 - c) / 2; b1 = 1 - c; b2 = (1 - c) / 2; }
    else if (type == 1) { b0 = (1 + c) / 2; b1 = -(1 + c); b2 = (1 + c) / 2; }
    else { b0 = al; b1 = 0; b2 = -al; }
    const double a0 = 1 + al;
    q->b0 = b0 / a0; q->b1 = b1 / a0; q->b2 = b2 / a0; q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0;
}
static void bq_init(Biquad *q, int type, double f, double Q) { memset(q, 0, sizeof *q); bq_set(q, type, f, Q); }
static double bq(Biquad *q, double x)
{
    const double y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2;
    q->x2 = q->x1; q->x1 = x; q->y2 = q->y1; q->y1 = y;
    return y;
}

/* ---- the sound being built -------------------------------------------------- */

static float  g_buf[(int)(SND_RATE * 4.0)];
static int    g_n;
static int    g_loop;                              /* loops: no fade at the end (the seam is folded) */

static void begin(double secs) { g_n = (int)(secs * R); g_loop = 0; memset(g_buf, 0, sizeof g_buf); }
static int  at(double t) { return (int)(t * R); }

/* Filtered noise burst: attack then exponential decay, from t0 for dur seconds. */
static void noise(double t0, double dur, double amp, double att, double dec, int type, double f, double Q)
{
    Biquad q, q2;
    bq_init(&q, type, f, Q);
    bq_init(&q2, type, f, Q);
    const int i0 = at(t0), n = at(dur);
    for (int i = 0; i < n && i0 + i < g_n; ++i) {
        const double t = i / R;
        const double env = (att > 0 ? 1.0 - exp(-t / att) : 1.0) * exp(-t / dec);
        double x = rnd();
        x = bq(&q, x);
        if (type != 2) x = bq(&q2, x);           /* 4-pole low / high pass */
        if (i0 + i >= 0) g_buf[i0 + i] += (float)(x * amp * env);
    }
}

/* Damped sine, frequency gliding from f0 towards f1 with time constant glide. */
static void tone(double t0, double f0, double f1, double glide, double amp, double att, double dec, double dur)
{
    const int i0 = at(t0), n = at(dur);
    double ph = 0.0;
    for (int i = 0; i < n && i0 + i < g_n; ++i) {
        const double t = i / R;
        const double f = f1 + (f0 - f1) * (glide > 0 ? exp(-t / glide) : 0.0);
        ph += TWO_PI * f / R;
        const double env = (att > 0 ? 1.0 - exp(-t / att) : 1.0) * exp(-t / dec);
        g_buf[i0 + i] += (float)(sin(ph) * amp * env);
    }
}

/* Metallic hit: a few inharmonic damped resonances and a click. */
static void metal(double t0, const double *f, int nf, double amp, double dec)
{
    for (int k = 0; k < nf; ++k) tone(t0, f[k], f[k], 0, amp / (1.0 + 0.6 * k), 0.0003, dec / (1.0 + 0.3 * k), dec * 8);
    noise(t0, 0.01, amp * 0.6, 0, 0.0015, 1, 2500, 0.7);
}

/* Dense crackle: n short filtered ticks spread over [t0, t0 + span] (grass, gravel, tearing). */
static void crackle(double t0, double span, int n, double amp, double f_lo, double f_hi)
{
    for (int k = 0; k < n; ++k)
        noise(t0 + urnd(0, span), 0.012, amp * urnd(0.4, 1.0), 0.0002, urnd(0.0015, 0.004), 2, urnd(f_lo, f_hi), 1.4);
}

static double peak(void) { double p = 1e-9; for (int i = 0; i < g_n; ++i) p = fmax(p, fabs(g_buf[i])); return p; }

/* Soft saturation for punch, then the peak to `target`. */
static void finish(double drive, double target)
{
    double p = peak();
    if (drive > 0.0) {
        const double k = drive / p, norm = tanh(drive);
        for (int i = 0; i < g_n; ++i) g_buf[i] = (float)(tanh(g_buf[i] * k) / norm);
        p = peak();
    }
    for (int i = 0; i < g_n; ++i) g_buf[i] = (float)(g_buf[i] * target / p);
    const int fade = at(0.004);                     /* no click at the end */
    for (int i = 0; i < fade && i < g_n && !g_loop; ++i) g_buf[g_n - 1 - i] *= (float)i / (float)fade;
}

/* Seamless loop: render len + xf, fold the extra xf back over the start. */
static void loop_fold(double len, double xf)
{
    const int n = at(len), f = at(xf);
    for (int i = 0; i < f; ++i) {
        const double k = (double)i / f;
        g_buf[i] = (float)(g_buf[i] * k + g_buf[n + i] * (1.0 - k));
    }
    g_n = n;
    g_loop = 1;
}

/* ---- gunshots --------------------------------------------------------------- */

typedef struct GunP {
    double len;
    double crack, crack_dec, crack_hp;      /* supersonic / muzzle crack */
    double body_f, body_q, body, body_dec;  /* the report */
    double boom_f, boom, boom_dec;          /* low punch */
    double tail, tail_lp, tail_dec;         /* outdoor tail */
    double echo1, echo2, echo;              /* terrain reflections */
    double action;                          /* pump / bolt after the shot (s), 0 = none */
    double drive;
} GunP;

static const GunP k_guns[11] = {
    /* VIPER 9: 9 mm pistol, sharp and short */
    { 0.70, 0.90, 0.0030, 2500,  900, 1.2, 0.70, 0.025, 140, 0.50, 0.030, 0.25, 1500, 0.18, 0.11, 0.26, 0.16, 0,    1.6 },
    /* COBRA: heavy revolver, deep */
    { 0.90, 1.00, 0.0040, 1800,  600, 1.0, 0.90, 0.035,  95, 0.80, 0.050, 0.35, 1100, 0.28, 0.13, 0.31, 0.20, 0,    2.0 },
    /* HORNET: SMG, light and quick */
    { 0.50, 0.80, 0.0025, 3000, 1100, 1.3, 0.60, 0.020, 160, 0.40, 0.025, 0.20, 1700, 0.12, 0.10, 0.22, 0.12, 0,    1.5 },
    /* MAMBA: machine pistol, snappy */
    { 0.45, 0.75, 0.0025, 3400, 1300, 1.5, 0.55, 0.018, 180, 0.35, 0.020, 0.18, 1900, 0.10, 0.10, 0.21, 0.10, 0,    1.4 },
    /* RAPTOR: assault rifle */
    { 0.80, 1.00, 0.0030, 2000,  750, 0.9, 0.85, 0.030, 110, 0.70, 0.040, 0.35, 1300, 0.22, 0.12, 0.28, 0.20, 0,    2.2 },
    /* FALCON: bullpup, a touch brighter */
    { 0.75, 1.00, 0.0030, 2200,  850, 1.0, 0.80, 0.028, 120, 0.65, 0.038, 0.32, 1400, 0.20, 0.12, 0.27, 0.18, 0,    2.1 },
    /* HAWK: marksman rifle, big report */
    { 1.00, 1.10, 0.0035, 1800,  650, 0.9, 0.90, 0.040,  90, 0.85, 0.060, 0.45, 1100, 0.35, 0.15, 0.34, 0.22, 0,    2.4 },
    /* GRIZZLY: light machine gun */
    { 0.75, 1.00, 0.0030, 1900,  700, 0.8, 0.90, 0.032,  95, 0.80, 0.045, 0.38, 1200, 0.24, 0.12, 0.28, 0.20, 0,    2.4 },
    /* BULLDOG: pump shotgun, boom + pump */
    { 1.30, 0.80, 0.0050, 1200,  450, 0.7, 1.00, 0.050,  70, 1.00, 0.080, 0.50,  900, 0.35, 0.14, 0.33, 0.25, 0.45, 2.6 },
    /* JACKAL: double barrel */
    { 1.00, 0.80, 0.0050, 1300,  500, 0.7, 1.00, 0.048,  75, 1.00, 0.075, 0.48,  950, 0.32, 0.14, 0.32, 0.24, 0,    2.6 },
    /* LONGBOW: sniper, supersonic crack, long tail, bolt */
    { 1.60, 1.20, 0.0020, 2600,  550, 0.8, 1.00, 0.050,  70, 1.00, 0.090, 0.55, 1000, 0.50, 0.18, 0.42, 0.28, 0.70, 2.6 },
};

static void metal_slide(double t0, double amp)     /* pump / bolt / charging handle */
{
    static const double f1[3] = { 1900, 2700, 4100 }, f2[3] = { 1600, 2500, 3700 };
    noise(t0, 0.07, amp * 0.5, 0.004, 0.02, 2, 2400, 1.5);
    metal(t0 + 0.02, f1, 3, amp * 0.7, 0.018);
    noise(t0 + 0.15, 0.06, amp * 0.5, 0.004, 0.018, 2, 2100, 1.5);
    metal(t0 + 0.17, f2, 3, amp, 0.022);
    tone(t0 + 0.17, 180, 180, 0, amp * 0.4, 0.0005, 0.02, 0.1);
}

static void gunshot(const GunP *g)
{
    begin(g->len + 0.05);
    g_buf[0] += 1.0f;
    g_buf[1] -= 0.6f;
    noise(0, 0.04, g->crack, 0.0001, g->crack_dec, 1, g->crack_hp, 0.7);
    noise(0, 0.25, g->body, 0.0005, g->body_dec, 2, g->body_f, g->body_q);
    noise(0, 0.25, g->body * 0.5, 0.0005, g->body_dec * 1.3, 0, g->body_f * 1.8, 0.7);
    tone(0, g->boom_f * 2.2, g->boom_f, 0.012, g->boom, 0.0008, g->boom_dec, 0.4);
    noise(0.002, g->len, g->tail, 0.006, g->tail_dec, 0, g->tail_lp, 0.7);
    /* terrain echoes: low-passed copies of the first 60 ms */
    static float dry[(int)(SND_RATE * 0.06)];
    const int nd = at(0.06);
    memcpy(dry, g_buf, sizeof(float) * (size_t)nd);
    for (int e = 0; e < 2; ++e) {
        Biquad lp;
        bq_init(&lp, 0, 1100, 0.7);
        const int o = at(e ? g->echo2 : g->echo1);
        const double a = g->echo * (e ? 0.6 : 1.0);
        for (int i = 0; i < nd + 400 && o + i < g_n; ++i) g_buf[o + i] += (float)(bq(&lp, i < nd ? dry[i] : 0.0) * a);
    }
    finish(g->drive, 0.95);
    if (g->action > 0) {                         /* pump / bolt after the drive, at its own level */
        const int n0 = g_n;
        metal_slide(g->action, 0.20);
        g_n = n0;
    }
}

static void far_shot(double lp, double dec, double boom_f)
{
    begin(1.4);
    tone(0, boom_f * 1.8, boom_f, 0.02, 1.0, 0.003, 0.12, 0.6);
    noise(0, 0.9, 0.8, 0.004, dec, 0, lp, 0.7);
    noise(0, 0.05, 0.25, 0.0005, 0.01, 2, lp * 2.0, 1.0);
    noise(0.25, 1.0, 0.35, 0.03, dec * 1.6, 0, lp * 0.7, 0.7);   /* rolling echo */
    noise(0.55, 0.8, 0.20, 0.05, dec * 1.8, 0, lp * 0.6, 0.7);
    finish(1.5, 0.95);
}

/* ---- everything else -------------------------------------------------------- */

static void step_grass(uint64_t s)
{
    seed(s);
    begin(0.20);
    tone(0, 90, 65, 0.01, 0.45, 0.002, 0.03, 0.12);
    noise(0, 0.10, 0.40, 0.002, 0.03, 0, 600, 0.7);
    crackle(0.004, 0.08, 9, 0.45, 2000, 4500);
    finish(0, 0.85);
}

static void step_floor(int concrete)
{
    seed(concrete ? 77 : 78);
    begin(0.18);
    tone(0, concrete ? 190 : 150, concrete ? 150 : 115, 0.01, 0.75, 0.001, 0.025, 0.12);
    noise(0, 0.08, 0.50, 0.001, 0.015, 0, concrete ? 1300 : 900, 0.7);
    static const double fw[2] = { 1600, 2900 }, fc[2] = { 2200, 3600 };
    metal(0.002, concrete ? fc : fw, 2, 0.22, 0.006);
    if (!concrete) tone(0, 260, 260, 0, 0.20, 0.001, 0.04, 0.15);       /* wooden boards ring */
    else noise(0.01, 0.06, 0.18, 0.004, 0.02, 1, 3500, 0.7);            /* gritty scuff */
    finish(0, 0.85);
}

static void build(int id)
{
    seed(1000 + (uint64_t)id);
    if (id <= SND_SHOT_LONGBOW) { gunshot(&k_guns[id]); return; }
    switch (id) {
    case SND_FAR_LIGHT:  far_shot(900, 0.15, 90); break;
    case SND_FAR_MEDIUM: far_shot(650, 0.22, 75); break;
    case SND_FAR_HEAVY:  far_shot(420, 0.32, 60); break;
    case SND_DRY: {
        static const double f[2] = { 3200, 4700 };
        begin(0.08);
        metal(0, f, 2, 0.6, 0.006);
        metal(0.03, f, 2, 0.3, 0.005);
        finish(0, 0.8);
        break;
    }
    case SND_RELOAD: {
        static const double rel[2] = { 2300, 3600 }, ins[3] = { 1500, 2600, 3900 }, slam[2] = { 1700, 3100 };
        begin(1.2);
        metal(0, rel, 2, 0.5, 0.010);
        noise(0.08, 0.14, 0.25, 0.01, 0.05, 2, 1800, 2.0);               /* magazine out */
        noise(0.40, 0.14, 0.22, 0.02, 0.05, 2, 1700, 2.0);               /* new one in */
        metal(0.55, ins, 3, 0.9, 0.020);
        tone(0.55, 180, 180, 0, 0.40, 0.0005, 0.03, 0.12);
        noise(0.85, 0.08, 0.30, 0.005, 0.025, 2, 2200, 1.5);             /* charging handle back */
        static const double hb[2] = { 2800, 4200 };
        metal(0.87, hb, 2, 0.5, 0.012);
        metal(0.98, slam, 2, 0.9, 0.025);                                /* forward */
        tone(0.98, 150, 150, 0, 0.45, 0.0005, 0.03, 0.12);
        finish(0, 0.8);
        break;
    }
    case SND_EQUIP_GUN: {
        static const double f[2] = { 2500, 3800 };
        begin(0.28);
        noise(0, 0.18, 0.30, 0.03, 0.06, 2, 1200, 0.8);
        crackle(0.02, 0.12, 6, 0.15, 1500, 3000);
        metal(0.16, f, 2, 0.5, 0.010);
        finish(0, 0.75);
        break;
    }
    case SND_IMPACT_DIRT:
        begin(0.25);
        noise(0, 0.20, 0.9, 0.0005, 0.04, 0, 350, 0.7);
        tone(0, 160, 110, 0.01, 0.6, 0.0005, 0.03, 0.15);
        crackle(0.002, 0.05, 8, 0.25, 2500, 5000);                       /* grit */
        finish(1.2, 0.9);
        break;
    case SND_IMPACT_HARD: {
        static const double f[3] = { 2900, 4400, 6100 };
        begin(0.32);
        noise(0, 0.08, 0.8, 0.0003, 0.015, 2, 2600, 1.5);
        metal(0, f, 3, 0.5, 0.06);
        tone(0.01, 3000, 1800, 0.12, 0.10, 0.01, 0.12, 0.3);             /* faint ricochet */
        finish(1.0, 0.9);
        break;
    }
    case SND_WHIZ: {
        begin(0.30);
        const int a = at(0.0004), b = at(0.0012);
        for (int i = 0; i < b; ++i) g_buf[i] += (float)(i < a ? 1.0 : 1.0 - 2.0 * (i - a) / (double)(b - a));
        Biquad q;
        bq_init(&q, 2, 3500, 2.0);
        for (int i = 0; i < g_n; ++i) {                                  /* whoosh sweeping down (Doppler) */
            const double t = i / R;
            if ((i & 31) == 0) bq_set(&q, 2, 1200 + 2300 * exp(-t / 0.06), 2.0);
            g_buf[i] += (float)(bq(&q, rnd()) * 0.35 * (1 - exp(-t / 0.01)) * exp(-t / 0.07));
        }
        finish(0, 0.9);
        break;
    }
    case SND_HURT:
        begin(0.35);
        noise(0, 0.15, 0.8, 0.0005, 0.03, 2, 700, 1.0);
        tone(0, 120, 85, 0.02, 1.0, 0.001, 0.07, 0.3);
        noise(0, 0.03, 0.25, 0.0002, 0.008, 1, 2500, 0.7);
        finish(1.4, 0.9);
        break;
    case SND_HITMARK: {
        static const double f[1] = { 2100 };
        begin(0.08);
        metal(0, f, 1, 0.9, 0.012);
        finish(0, 0.75);
        break;
    }
    case SND_HEADSHOT: {
        static const double f[3] = { 3300, 4950, 6600 }, t[1] = { 2100 };
        begin(0.25);
        metal(0, t, 1, 0.6, 0.010);
        metal(0.005, f, 3, 0.9, 0.09);
        finish(0, 0.8);
        break;
    }
    case SND_KILL: {
        static const double t[1] = { 2100 }, f[2] = { 1400, 2100 };
        begin(0.25);
        metal(0, t, 1, 0.8, 0.012);
        metal(0.07, f, 2, 0.9, 0.035);
        finish(0, 0.8);
        break;
    }
    case SND_STEP_GRASS1: step_grass(11); break;
    case SND_STEP_GRASS2: step_grass(12); break;
    case SND_STEP_GRASS3: step_grass(13); break;
    case SND_STEP_FLOOR1: step_floor(0); break;
    case SND_STEP_FLOOR2: step_floor(1); break;
    case SND_LAND:
        begin(0.40);
        tone(0, 80, 55, 0.02, 1.0, 0.002, 0.08, 0.3);
        noise(0, 0.25, 0.8, 0.002, 0.06, 0, 500, 0.7);
        crackle(0.005, 0.12, 14, 0.4, 1800, 4500);
        finish(1.2, 0.9);
        break;
    case SND_HELI_LOOP: {                        /* 11 blade slaps at 5.5 Hz = exactly 2.0 s */
        begin(2.2);
        for (int k = 0; k < 13; ++k) {
            const double t = k / 5.5;
            noise(t, 0.16, 0.8, 0.008, 0.05, 0, 700, 0.8);
            tone(t, 70, 55, 0.02, 0.5, 0.004, 0.06, 0.16);
        }
        for (int i = 0; i < g_n; ++i) {          /* turbine whine (whole cycles in 2 s) */
            const double t = i / R;
            g_buf[i] += (float)(0.06 * (sin(TWO_PI * 1650 * t) + 0.5 * sin(TWO_PI * 3300 * t)) *
                                (0.8 + 0.2 * sin(TWO_PI * 5.5 * t)));
        }
        noise(0, 2.2, 0.35, 0, 1e9, 0, 120, 0.7);                         /* rumble */
        loop_fold(2.0, 0.2);
        finish(0, 0.7);
        break;
    }
    case SND_WIND_LOOP: {
        begin(3.4);
        Biquad lp, lp2, bp;
        bq_init(&lp, 0, 450, 0.7);
        bq_init(&lp2, 0, 450, 0.7);
        bq_init(&bp, 2, 900, 6.0);
        for (int i = 0; i < g_n; ++i) {
            const double t = i / R;
            const double m = 0.6 + 0.25 * sin(TWO_PI * t / 3.0) + 0.15 * sin(TWO_PI * 2.0 * t / 3.0 + 1.0);
            const double x = rnd();
            g_buf[i] = (float)((bq(&lp2, bq(&lp, x)) * 1.0 + bq(&bp, x) * 0.08 * m) * m);
        }
        loop_fold(3.0, 0.4);
        finish(0, 0.7);
        break;
    }
    case SND_CHUTE_OPEN:
        begin(1.0);
        for (int i = 0; i < at(0.6); ++i) g_buf[i] = (float)rnd();
        {
            Biquad lp;
            bq_init(&lp, 0, 700, 0.7);
            for (int i = 0; i < at(0.6); ++i) {
                const double t = i / R;
                g_buf[i] = (float)(bq(&lp, g_buf[i]) * (0.5 + 0.5 * sin(TWO_PI * 22 * t)) * (1 - exp(-t / 0.05)) * exp(-t / 0.25) * 0.8);
            }
        }
        tone(0.18, 75, 55, 0.03, 1.0, 0.005, 0.12, 0.5);                 /* the canopy fills */
        noise(0.18, 0.4, 0.5, 0.005, 0.10, 0, 300, 0.7);
        finish(1.2, 0.9);
        break;
    case SND_PICKUP: {
        static const double f[1] = { 2200 };
        begin(0.25);
        noise(0, 0.12, 0.35, 0.01, 0.04, 2, 1500, 0.7);
        crackle(0.0, 0.10, 5, 0.15, 1500, 3000);
        metal(0.09, f, 1, 0.3, 0.008);
        finish(0, 0.75);
        break;
    }
    case SND_GEAR:
        begin(0.60);
        noise(0, 0.35, 0.35, 0.03, 0.12, 2, 1100, 0.7);
        crackle(0.10, 0.25, 40, 0.5, 1800, 4000);                        /* hook-and-loop rip */
        noise(0.42, 0.1, 0.4, 0.002, 0.03, 0, 400, 0.7);                 /* settles on the body */
        finish(1.0, 0.8);
        break;
    case SND_DOOR: {
        begin(0.90);
        Biquad r1, r2, r3;
        bq_init(&r1, 2, 600, 8.0);
        bq_init(&r2, 2, 1100, 8.0);
        bq_init(&r3, 2, 1900, 8.0);
        double ph = 0.0;
        for (int i = 0; i < at(0.65); ++i) {     /* creak: stick-slip pulses through the door's resonances */
            const double t = i / R;
            const double f = 140 + 180 * sin(3.14159 * t / 0.65);
            ph += f / R;
            double x = 0.0;
            if (ph >= 1.0) { ph -= 1.0; x = 1.0 + 0.3 * rnd(); }
            const double env = (1 - exp(-t / 0.03)) * (0.6 + 0.4 * sin(3.14159 * t / 0.65));
            g_buf[i] += (float)((bq(&r1, x) + 0.7 * bq(&r2, x) + 0.4 * bq(&r3, x)) * env * 2.0);
        }
        static const double l[2] = { 900, 1800 };
        tone(0.72, 140, 140, 0, 0.6, 0.0005, 0.05, 0.15);                 /* latch */
        metal(0.72, l, 2, 0.4, 0.02);
        finish(0, 0.8);
        break;
    }
    case SND_BANDAGE:
        begin(0.80);
        crackle(0.00, 0.30, 45, 0.6, 1800, 4500);                        /* tear */
        crackle(0.40, 0.28, 40, 0.5, 1600, 4000);
        noise(0, 0.75, 0.15, 0.05, 0.3, 2, 1200, 0.7);
        finish(0, 0.75);
        break;
    case SND_SYRINGE: {
        static const double f[1] = { 3000 };
        begin(0.45);
        metal(0, f, 1, 0.6, 0.008);
        noise(0.05, 0.35, 0.25, 0.03, 0.15, 1, 4000, 0.7);               /* hiss */
        finish(0, 0.7);
        break;
    }
    case SND_UI: {
        static const double f[2] = { 1800, 3600 };
        begin(0.05);
        metal(0, f, 2, 0.6, 0.006);
        finish(0, 0.6);
        break;
    }
    case SND_DEATH:
        begin(1.6);
        for (int k = 0; k < 2; ++k) {            /* heartbeat */
            tone(k * 0.28, 70, 55, 0.02, 1.0 - 0.3 * k, 0.004, 0.09, 0.3);
            noise(k * 0.28, 0.15, 0.4, 0.004, 0.05, 0, 200, 0.7);
        }
        {
            double ph = 0.0, ph2 = 0.0;
            for (int i = at(0.4); i < g_n; ++i) {
                const double t = i / R - 0.4;
                const double f = 73 + 25 * exp(-t / 0.4);
                ph += TWO_PI * f / R;
                ph2 += TWO_PI * f * 1.5 / R;
                const double env = (1 - exp(-t / 0.1)) * exp(-t / 0.5);
                g_buf[i] += (float)((sin(ph) + 0.5 * sin(ph2)) * 0.3 * env);
            }
        }
        finish(0, 0.8);
        break;
    case SND_WIN: {
        static const double notes[4] = { 523.25, 659.25, 783.99, 1046.5 };
        begin(1.8);
        for (int k = 0; k < 4; ++k) {            /* soft bells, rising */
            tone(k * 0.15, notes[k], notes[k], 0, 0.50, 0.003, 0.60, 1.5);
            tone(k * 0.15, notes[k] * 2.0, notes[k] * 2.0, 0, 0.20, 0.003, 0.35, 1.2);
            tone(k * 0.15, notes[k] * 2.76, notes[k] * 2.76, 0, 0.08, 0.002, 0.15, 0.6);
        }
        finish(0, 0.75);
        break;
    }
    default: begin(0.05); break;
    }
}

static const uint8_t k_loop[SND_COUNT] = { [SND_HELI_LOOP] = 1, [SND_WIND_LOOP] = 1 };

static void write_wav(const char *path, const int16_t *pcm, int n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const uint32_t data = (uint32_t)n * 2u, riff = 36u + data, rate = SND_RATE, byte_rate = SND_RATE * 2u;
    uint8_t h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0 };
    memcpy(h + 4, &riff, 4);
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4);
    h[32] = 2; h[34] = 16;
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
    fwrite(h, 1, 44, f);
    fwrite(pcm, 2, (size_t)n, f);
    fclose(f);
}

static const char *const k_names[SND_COUNT] = {
    "shot_viper9", "shot_cobra", "shot_hornet", "shot_mamba", "shot_raptor", "shot_falcon", "shot_hawk", "shot_grizzly",
    "shot_bulldog", "shot_jackal", "shot_longbow", "far_light", "far_medium", "far_heavy", "dry_fire", "reload",
    "equip_gun", "impact_dirt", "impact_hard", "bullet_whiz", "hurt", "hitmark", "headshot", "kill", "step_grass1",
    "step_grass2", "step_grass3", "step_wood", "step_concrete", "land", "heli_loop", "wind_loop", "chute_open", "pickup",
    "gear", "door", "bandage", "syringe", "ui_click", "death", "win",
};

int sounds_write(const char *path, const char *wav_dir)
{
    static int16_t pcm[SND_RATE * 60];
    static uint8_t table[SND_COUNT * SND_REC_BYTES];
    uint32_t total = 0;
    double secs = 0.0;
    for (int id = 0; id < SND_COUNT; ++id) {
        build(id);
        if (total + (uint32_t)g_n > sizeof pcm / sizeof pcm[0]) { fprintf(stderr, "sounds: too long\n"); return 1; }
        for (int i = 0; i < g_n; ++i) {
            const double v = g_buf[i] * 32767.0 + (i & 1 ? 0.25 : -0.25);
            pcm[total + (uint32_t)i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : lrint(v)));
        }
        uint8_t *r = table + id * SND_REC_BYTES;
        memset(r, 0, SND_REC_BYTES);
        memcpy(r, &total, 4);
        const uint32_t n = (uint32_t)g_n;
        memcpy(r + 4, &n, 4);
        r[8] = k_loop[id];
        if (wav_dir) {
            char p[512];
            snprintf(p, sizeof p, "%s/%02d_%s.wav", wav_dir, id, k_names[id]);
            write_wav(p, pcm + total, g_n);
        }
        total += n;
        secs += g_n / R;
    }
    const OutSection sec[2] = { { SNDSEC_TABLE, SND_COUNT, SND_REC_BYTES, sizeof table, table },
                                { SNDSEC_PCM, total, 2, total * 2u, (const uint8_t *)pcm } };
    uint32_t crc = 0, size = 0;
    const int r = mapfile_write(SOUNDSFILE_MAGIC, SOUNDSFILE_VERSION, 0, sec, 2, path, &crc, &size);
    if (r) { fprintf(stderr, "sounds write failed (%d): %s\n", r, path); return 1; }
    printf("SOUNDS %s size=%u crc32=%08X %d sounds, %.1f s at %d Hz%s%s\n", path, size, crc, SND_COUNT, secs, SND_RATE,
           wav_dir ? ", wav previews in " : "", wav_dir ? wav_dir : "");
    return 0;
}
