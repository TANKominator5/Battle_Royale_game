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

static float  g_buf[(int)(SND_RATE * 6.0)];      /* the LMG reload is 5 s */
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

static void finish(double drive, double target);

/* A crisp click (user: reloads must be clicky): an impulse and a 1-2 ms burst of bright noise, no tone. */
static void click(double t0, double amp, double f)
{
    const int i0 = at(t0);
    if (i0 >= 0 && i0 + 2 < g_n) { g_buf[i0] += (float)amp; g_buf[i0 + 1] -= (float)(amp * 0.8); g_buf[i0 + 2] += (float)(amp * 0.3); }
    noise(t0, 0.008, amp * 0.9, 0, 0.0008, 1, f * 0.7, 0.7);
    noise(t0, 0.012, amp * 0.6, 0, 0.0016, 2, f, 1.0);
}

/* Mechanical clack: a sharp click, a second smaller one a few ms later (parts seating), and a short dry body at f
 * (bigger parts lower). Mostly transient - real gun parts click, they do not ring. */
static void clack(double t0, double amp, double f, double dec, double bright)
{
    click(t0, amp * (0.7 + 0.5 * bright), 3200 + f);
    click(t0 + 0.004 + 0.003 * bright, amp * 0.45, 2600 + f * 1.4);
    noise(t0, dec * 5, amp * 0.45, 0.0002, dec * 0.45, 2, f, 1.4);
    tone(t0, f * 0.25, f * 0.18, 0.004, amp * 0.25, 0.0004, dec * 0.5, dec * 5);
}

/* Friction: metal or polymer sliding, a band of noise sweeping f0 -> f1 under a smooth swell. */
static void scrape(double t0, double dur, double amp, double f0, double f1)
{
    Biquad q;
    bq_init(&q, 2, f0, 2.2);
    const int i0 = at(t0), n = at(dur);
    for (int i = 0; i < n && i0 + i < g_n; ++i) {
        const double u = (double)i / n;
        if ((i & 31) == 0) bq_set(&q, 2, f0 + (f1 - f0) * u, 2.2);
        const double env = sin(3.14159265 * u);
        if (i0 + i >= 0) g_buf[i0 + i] += (float)(bq(&q, rnd()) * amp * env * env);
    }
}

/* Cloth / pouch: low rustle with a few soft ticks (hand into the vest). */
static void rustle(double t0, double dur, double amp)
{
    amp *= 0.6;                                   /* user: keep the clicks in front */
    noise(t0, dur, amp, dur * 0.3, dur * 0.4, 2, 1300, 0.6);
    noise(t0, dur, amp * 0.6, dur * 0.3, dur * 0.4, 0, 500, 0.7);
    crackle(t0, dur * 0.8, 5, amp * 0.5, 1200, 2600);
}

/* An empty magazine or a casing hitting the ground: a dull drop and one small bounce. */
static void drop_thud(double t0, double amp, double f)
{
    clack(t0, amp, f, 0.012, 0.3);
    clack(t0 + 0.09, amp * 0.35, f * 1.1, 0.008, 0.2);
}

/* Brass casings falling (revolver): small, short, damped pings - kept low so they do not ring. */
static void casings(double t0, int n, double amp)
{
    for (int k = 0; k < n; ++k) {
        const double t = t0 + urnd(0, 0.18), f = urnd(3000, 4200);
        tone(t, f, f, 0, amp * urnd(0.5, 1.0), 0.0003, 0.010, 0.05);
        noise(t, 0.01, amp * 0.5, 0, 0.002, 2, f * 0.6, 1.5);
    }
}

/* ---- reloads, one per gun (user): events at the fractions of the gun's reload time the animation uses
 * (src/game/anim.c: 0.12 at the magazine, 0.35 at the vest, 0.6 under the gun, 0.70 slap, 0.78-0.86 handle;
 * shotguns: four trips to the port at 0.125 / 0.375 / 0.625 / 0.875). Times mirror k_weapons[].reload_s. */
static const double k_reload_s[11] = { 1.6, 2.4, 2.2, 1.9, 2.6, 2.8, 3.0, 5.0, 3.5, 2.8, 3.5 };

/* Box magazine change: release, pull out (and drop), pouch, insert, seat; f = the gun's pitch, h = heft. */
static void mag_change(double T, double f, double h, int drop)
{
    clack(0.10 * T, 0.45, f * 1.4, 0.006, 0.8);                           /* release button */
    scrape(0.12 * T, 0.10, 0.30 * h, f * 0.9, f * 0.6);                   /* magazine slides out */
    if (drop) drop_thud(0.12 * T + 0.32, 0.35 * h, f * 0.5);              /* it lands */
    rustle(0.30 * T, 0.16 * T, 0.30);                                     /* the new one from the vest */
    scrape(0.58 * T, 0.08, 0.30 * h, f * 0.6, f * 0.95);                  /* into the well */
    clack(0.66 * T, 0.75 * h, f, 0.010, 0.7);                             /* catch */
    clack(0.70 * T, 0.95 * h, f * 0.8, 0.014, 0.6);                       /* slapped home */
}

/* Charging handle / bolt: back (scrape + clack), forward (heavier slam). */
static void charge(double t_back, double t_fwd, double f, double h)
{
    scrape(t_back - 0.04, 0.06, 0.30 * h, f * 1.2, f * 0.8);
    clack(t_back, 0.70 * h, f * 1.2, 0.008, 0.9);
    scrape(t_fwd - 0.03, 0.04, 0.25 * h, f * 0.8, f * 1.1);
    clack(t_fwd, 1.00 * h, f * 0.9, 0.012, 0.8);
}

static void reload_sound(int w)
{
    const double T = k_reload_s[w];
    begin(T + 0.25);
    switch (w) {
    case 0:   /* VIPER 9: pistol - light mag, slide release snaps forward */
        mag_change(T, 1500, 0.7, 1);
        clack(0.84 * T, 1.0, 1700, 0.009, 1.0);
        break;
    case 1:   /* COBRA: revolver - cylinder out, casings fall, speed loader, cylinder snaps shut, hammer */
        clack(0.08 * T, 0.6, 1300, 0.010, 0.8);
        scrape(0.10 * T, 0.08, 0.25, 1600, 1100);
        clack(0.18 * T, 0.5, 1100, 0.008, 0.6);                             /* ejector rod */
        casings(0.19 * T, 6, 0.10);
        rustle(0.32 * T, 0.18 * T, 0.30);
        scrape(0.58 * T, 0.07, 0.25, 900, 1400);
        clack(0.63 * T, 0.6, 1000, 0.010, 0.5);                             /* rounds in */
        clack(0.76 * T, 1.0, 1250, 0.012, 0.9);                             /* cylinder shut */
        clack(0.88 * T, 0.55, 1900, 0.006, 1.0);                            /* hammer back */
        break;
    case 2:   /* HORNET: SMG - long straight mag, cocking tube slapped down */
        mag_change(T, 1250, 0.85, 1);
        charge(0.80 * T, 0.87 * T, 1400, 0.9);
        break;
    case 3:   /* MAMBA: machine pistol - mag in the grip, small bolt */
        mag_change(T, 1600, 0.7, 1);
        charge(0.80 * T, 0.86 * T, 1800, 0.7);
        break;
    case 4:   /* RAPTOR: assault rifle - curved mag rocked in, heavy charging handle */
        mag_change(T, 1050, 1.0, 1);
        charge(0.80 * T, 0.87 * T, 1150, 1.0);
        break;
    case 5:   /* FALCON: bullpup - mag behind the grip (duller), side handle */
        mag_change(T, 900, 1.0, 1);
        charge(0.81 * T, 0.88 * T, 1300, 0.95);
        break;
    case 6:   /* HAWK: marksman rifle - heavy box mag, stiff handle */
        mag_change(T, 850, 1.1, 1);
        charge(0.80 * T, 0.88 * T, 1000, 1.15);
        break;
    case 7:   /* GRIZZLY: machine gun - feed cover up, box out, belt links, cover down, handle */
        clack(0.07 * T, 0.9, 900, 0.014, 0.7);                              /* feed cover open */
        scrape(0.12 * T, 0.18, 0.35, 900, 600);                             /* box off */
        crackle(0.13 * T, 0.20, 10, 0.25, 1500, 3200);                       /* belt links rattle */
        drop_thud(0.12 * T + 0.45, 0.5, 400);
        rustle(0.28 * T, 0.18 * T, 0.35);
        scrape(0.52 * T, 0.12, 0.35, 600, 900);
        clack(0.56 * T, 0.8, 800, 0.012, 0.5);                               /* box clipped on */
        crackle(0.60 * T, 0.25, 12, 0.25, 1500, 3200);                       /* belt laid in */
        clack(0.72 * T, 1.1, 750, 0.018, 0.7);                               /* cover slammed */
        charge(0.83 * T, 0.89 * T, 950, 1.2);
        break;
    case 8:   /* BULLDOG: pump shotgun - four shells thumbed into the tube, then the pump racked */
        for (int k = 0; k < 4; ++k) {
            const double t = (0.125 + 0.25 * k) * T;
            rustle(t - 0.22, 0.14, 0.18);
            scrape(t - 0.03, 0.05, 0.25, 1100, 800);
            clack(t, 0.75, 950, 0.010, 0.6);
        }
        scrape(0.93 * T, 0.10, 0.35, 700, 500);
        clack(0.95 * T, 0.9, 800, 0.012, 0.8);                               /* pump back */
        clack(0.95 * T + 0.14, 1.0, 950, 0.014, 0.8);                       /* and forward */
        break;
    case 9:   /* JACKAL: double barrel - break open, shells pop out and drop, two in, snapped shut */
        clack(0.05 * T, 0.8, 900, 0.014, 0.7);
        scrape(0.07 * T, 0.10, 0.25, 800, 500);
        noise(0.12 * T, 0.03, 0.25, 0.001, 0.008, 2, 1800, 1.5);             /* extractors pop */
        drop_thud(0.12 * T + 0.20, 0.25, 700);
        drop_thud(0.12 * T + 0.27, 0.20, 760);
        for (int k = 0; k < 2; ++k) {
            const double t = (0.375 + 0.25 * k) * T;
            rustle(t - 0.25, 0.15, 0.18);
            scrape(t - 0.02, 0.04, 0.22, 1000, 700);
            clack(t, 0.6, 800, 0.010, 0.4);
        }
        clack(0.92 * T, 1.1, 850, 0.018, 0.8);                               /* shut */
        break;
    default:  /* LONGBOW: bolt-action sniper - bolt up and back, mag swap, bolt forward and down */
        clack(0.06 * T, 0.7, 1100, 0.008, 0.8);                              /* bolt handle up */
        scrape(0.07 * T, 0.12, 0.35, 1300, 900);
        clack(0.07 * T + 0.12, 0.8, 1000, 0.010, 0.8);                       /* back */
        mag_change(T, 900, 1.0, 1);
        scrape(0.83 * T, 0.12, 0.35, 900, 1300);
        clack(0.83 * T + 0.12, 1.0, 1000, 0.012, 0.8);                       /* forward */
        clack(0.83 * T + 0.24, 0.8, 1200, 0.009, 0.9);                       /* and down */
        break;
    }
    finish(2.2, 0.85);                            /* squeeze the click peaks so the clicks are heard */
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
    /* user: "make each one unique" */
    double body2_f, body2;                  /* a second band: each gun's own colour */
    double sub;                             /* very low thump (chest) */
    double hiss;                            /* gas blast hiss (revolver gap, short barrels) */
    double mech, mech_f, mech_t;            /* the action cycling after the shot (autos), its pitch and delay */
} GunP;

static const GunP k_guns[11] = {
    /* VIPER 9: 9 mm pistol - tight, snappy pop, slide clack */
    { 0.60, 0.95, 0.0025, 3000, 1150, 1.4, 0.75, 0.022, 150, 0.45, 0.028, 0.22, 1600, 0.16, 0.10, 0.24, 0.14, 0,    1.8,
      2400, 0.30, 0.15, 0.20, 0.30, 1900, 0.035 },
    /* COBRA: heavy revolver - deep boom, hiss from the cylinder gap, long tail */
    { 0.95, 1.00, 0.0045, 1600,  520, 1.0, 0.95, 0.040,  85, 0.90, 0.060, 0.38, 1000, 0.30, 0.14, 0.33, 0.22, 0,    2.3,
      1500, 0.35, 0.45, 0.55, 0,    0,    0 },
    /* HORNET: SMG - light quick "pap", busy bolt */
    { 0.45, 0.70, 0.0022, 3200, 1250, 1.6, 0.55, 0.018, 170, 0.35, 0.022, 0.18, 1800, 0.11, 0.09, 0.21, 0.10, 0,    1.4,
      2800, 0.25, 0.10, 0.10, 0.35, 2100, 0.028 },
    /* MAMBA: machine pistol - very snappy high "tak" */
    { 0.40, 0.70, 0.0018, 3800, 1500, 1.8, 0.50, 0.015, 200, 0.30, 0.018, 0.15, 2100, 0.09, 0.09, 0.20, 0.09, 0,    1.3,
      3200, 0.30, 0.05, 0.15, 0.40, 2400, 0.022 },
    /* RAPTOR: assault rifle - full crack and mid boom, bolt carrier thump */
    { 0.85, 1.00, 0.0030, 2100,  760, 1.0, 0.85, 0.030, 105, 0.75, 0.042, 0.36, 1300, 0.22, 0.12, 0.29, 0.20, 0,    2.3,
      1800, 0.35, 0.30, 0.20, 0.35, 1500, 0.045 },
    /* FALCON: bullpup - brighter, harder crack near the ear, shorter bark */
    { 0.75, 1.10, 0.0028, 2600,  950, 1.2, 0.75, 0.026, 125, 0.60, 0.036, 0.30, 1500, 0.19, 0.12, 0.27, 0.18, 0,    2.0,
      2300, 0.40, 0.20, 0.30, 0.30, 1700, 0.040 },
    /* HAWK: marksman rifle - heavy crack, deep boom, rolling tail */
    { 1.10, 1.20, 0.0035, 1800,  620, 0.9, 0.95, 0.042,  85, 0.90, 0.065, 0.48, 1050, 0.38, 0.15, 0.35, 0.24, 0,    2.5,
      1400, 0.30, 0.50, 0.25, 0.30, 1300, 0.060 },
    /* GRIZZLY: light machine gun - chunky low report, heavy bolt */
    { 0.80, 0.95, 0.0030, 1900,  680, 0.8, 0.95, 0.034,  92, 0.85, 0.046, 0.40, 1150, 0.25, 0.12, 0.28, 0.20, 0,    2.5,
      1300, 0.40, 0.45, 0.15, 0.55, 1100, 0.050 },
    /* BULLDOG: pump shotgun - wide deep blast, then the pump */
    { 1.35, 0.75, 0.0050, 1100,  420, 0.7, 1.00, 0.055,  68, 1.00, 0.085, 0.52,  850, 0.36, 0.14, 0.33, 0.26, 0.45, 2.7,
       900, 0.40, 0.60, 0.30, 0,    0,    0 },
    /* JACKAL: double barrel - the deepest boom, open-air roar */
    { 1.10, 0.80, 0.0055, 1000,  380, 0.7, 1.00, 0.060,  62, 1.00, 0.090, 0.55,  800, 0.40, 0.15, 0.34, 0.26, 0,    2.8,
       820, 0.45, 0.70, 0.45, 0,    0,    0 },
    /* LONGBOW: sniper - huge supersonic crack, deep boom, long echo, the bolt */
    { 1.70, 1.30, 0.0018, 2800,  560, 0.8, 1.00, 0.050,  68, 1.00, 0.095, 0.58,  950, 0.55, 0.19, 0.44, 0.30, 0.70, 2.7,
      1250, 0.30, 0.65, 0.20, 0,    0,    0 },
};

static void gunshot(const GunP *g, int bolt)
{
    begin(g->len + 0.05);
    g_buf[0] += 1.0f;
    g_buf[1] -= 0.6f;
    noise(0, 0.04, g->crack, 0.0001, g->crack_dec, 1, g->crack_hp, 0.7);
    noise(0, 0.25, g->body, 0.0005, g->body_dec, 2, g->body_f, g->body_q);
    noise(0, 0.25, g->body * 0.5, 0.0005, g->body_dec * 1.3, 0, g->body_f * 1.8, 0.7);
    noise(0, 0.20, g->body2, 0.0004, g->body_dec * 0.8, 2, g->body2_f, 1.2);
    tone(0, g->boom_f * 2.2, g->boom_f, 0.012, g->boom, 0.0008, g->boom_dec, 0.4);
    tone(0, 58, 42, 0.03, g->sub, 0.002, 0.07, 0.35);
    if (g->hiss > 0) noise(0, 0.05, g->hiss, 0.0003, 0.012, 1, 5000, 0.7);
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
    const int n0 = g_n;                          /* mechanics after the drive, at their own level */
    if (g->mech > 0) clack(g->mech_t, g->mech * 0.25, g->mech_f, 0.007, 0.6);
    if (g->action > 0) {
        const double t = g->action;
        if (bolt) {                              /* bolt: up, back, forward, down */
            clack(t, 0.14, 1100, 0.007, 0.8);
            scrape(t + 0.02, 0.10, 0.07, 1300, 900);
            clack(t + 0.13, 0.16, 1000, 0.009, 0.8);
            scrape(t + 0.22, 0.09, 0.07, 900, 1300);
            clack(t + 0.32, 0.18, 1000, 0.010, 0.8);
            clack(t + 0.42, 0.13, 1200, 0.007, 0.9);
        } else {                                 /* pump: back and forward */
            scrape(t, 0.09, 0.08, 700, 500);
            clack(t + 0.08, 0.18, 800, 0.011, 0.8);
            scrape(t + 0.14, 0.07, 0.07, 500, 800);
            clack(t + 0.21, 0.20, 950, 0.013, 0.8);
        }
    }
    g_n = n0;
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

/* Footsteps (user: some sounded glassy - the floor steps had ringing tones): heel and sole as noise and a short low
 * thump only, nothing that rings. */
static void step_grass(uint64_t s)
{
    seed(s);
    begin(0.22);
    tone(0, 85, 60, 0.01, 0.40, 0.002, 0.025, 0.10);                       /* heel into soft ground */
    noise(0, 0.12, 0.45, 0.003, 0.035, 0, 550, 0.7);                       /* earth */
    noise(0.01, 0.14, 0.22, 0.010, 0.040, 2, 1400, 0.6);                   /* blades brushing */
    crackle(0.006, 0.09, 7, 0.22, 1300, 3000);                             /* stalks */
    finish(0, 0.85);
}

static void step_floor(int concrete)
{
    seed(concrete ? 77 : 78);
    begin(0.20);
    if (concrete) {
        tone(0, 150, 110, 0.008, 0.55, 0.001, 0.016, 0.08);                /* heel on slab */
        noise(0, 0.05, 0.55, 0.0005, 0.008, 2, 1000, 0.9);                 /* sole slap */
        noise(0.012, 0.09, 0.28, 0.006, 0.025, 2, 2400, 0.8);              /* gritty scuff */
        crackle(0.015, 0.05, 4, 0.12, 1500, 3000);
    } else {
        noise(0, 0.08, 0.70, 0.001, 0.020, 2, 380, 1.1);                   /* hollow boards */
        tone(0, 120, 90, 0.010, 0.45, 0.001, 0.030, 0.10);
        noise(0, 0.04, 0.35, 0.0005, 0.007, 2, 1100, 0.9);                 /* sole */
        noise(0.015, 0.08, 0.15, 0.005, 0.020, 2, 1800, 0.8);              /* scuff */
    }
    finish(0, 0.85);
}

static void build(int id)
{
    seed(1000 + (uint64_t)id);
    if (id <= SND_SHOT_LONGBOW) { gunshot(&k_guns[id], id == SND_SHOT_LONGBOW); return; }
    if (id >= SND_RELOAD_VIPER && id <= SND_RELOAD_LONGBOW) { reload_sound(id - SND_RELOAD_VIPER); return; }
    switch (id) {
    case SND_FAR_LIGHT:  far_shot(900, 0.15, 90); break;
    case SND_FAR_MEDIUM: far_shot(650, 0.22, 75); break;
    case SND_FAR_HEAVY:  far_shot(420, 0.32, 60); break;
    case SND_DRY:                                 /* hammer falls on nothing */
        begin(0.10);
        clack(0, 0.9, 1800, 0.006, 1.0);
        finish(0, 0.75);
        break;
    case SND_EQUIP_GUN:                           /* sling rustle, the gun shouldered, a check of the action */
        begin(0.32);
        rustle(0, 0.18, 0.4);
        clack(0.17, 0.7, 1100, 0.010, 0.6);
        finish(0, 0.75);
        break;
    case SND_IMPACT_DIRT:
        begin(0.25);
        noise(0, 0.20, 0.9, 0.0005, 0.04, 0, 350, 0.7);
        tone(0, 160, 110, 0.01, 0.6, 0.0005, 0.03, 0.15);
        crackle(0.002, 0.05, 8, 0.25, 2500, 5000);                       /* grit */
        finish(1.2, 0.9);
        break;
    case SND_IMPACT_HARD:                         /* user: wall hits sounded glassy - a bullet into plaster / brick / wood:
                                                   * a hard snap, the dull body of the wall, chips and grit spraying */
        begin(0.40);
        g_buf[0] += 1.0f; g_buf[1] -= 0.7f;
        noise(0, 0.02, 0.9, 0.0001, 0.0025, 1, 2200, 0.7);                 /* snap */
        noise(0, 0.10, 0.8, 0.0003, 0.018, 2, 1100, 0.9);                  /* the wall's body */
        noise(0, 0.12, 0.6, 0.0005, 0.025, 0, 600, 0.7);
        tone(0, 210, 140, 0.01, 0.6, 0.0005, 0.022, 0.12);                 /* dull thud */
        crackle(0.003, 0.05, 12, 0.35, 1800, 4200);                        /* chips flying */
        crackle(0.06, 0.22, 10, 0.12, 900, 2200);                          /* grit pattering down */
        noise(0.004, 0.20, 0.12, 0.01, 0.07, 0, 900, 0.7);                 /* dust */
        finish(1.3, 0.9);
        break;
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
        begin(0.25);
        noise(0, 0.12, 0.35, 0.01, 0.04, 2, 1500, 0.7);
        crackle(0.0, 0.10, 5, 0.15, 1500, 3000);
        clack(0.09, 0.30, 1200, 0.008, 0.4);                             /* set down in the bag (no ring) */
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
    case SND_DOOR: {                              /* user: fix the door - handle, a soft hinge creak, air, the stop */
        begin(0.85);
        click(0.00, 0.5, 3000);                                          /* handle turns */
        clack(0.04, 0.6, 700, 0.012, 0.4);                               /* latch clears */
        Biquad r1, r2;
        bq_init(&r1, 2, 420, 3.0);
        bq_init(&r2, 2, 900, 3.0);
        double ph = 0.0;
        for (int i = at(0.10), e = at(0.55); i < e; ++i) {   /* hinge: slow stick-slip through the wood, low and soft */
            const double t = i / R - 0.10, u = t / 0.45;
            ph += (70 + 50 * sin(3.14159 * u)) / R;
            double x = 0.15 * rnd();
            if (ph >= 1.0) { ph -= 1.0; x += 0.8 + 0.3 * rnd(); }
            const double env = sin(3.14159 * u) * 0.5;
            g_buf[i] += (float)((bq(&r1, x) + 0.5 * bq(&r2, x)) * env);
        }
        noise(0.10, 0.50, 0.25, 0.10, 0.20, 0, 350, 0.7);                /* air as it swings */
        noise(0.62, 0.12, 0.55, 0.001, 0.022, 2, 320, 1.0);              /* wooden knock as it stops */
        tone(0.62, 110, 85, 0.01, 0.45, 0.001, 0.035, 0.15);
        finish(0.6, 0.8);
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
        begin(0.45);
        clack(0, 0.5, 1600, 0.006, 0.6);                                 /* cap off (no ring) */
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
    "shot_bulldog", "shot_jackal", "shot_longbow", "far_light", "far_medium", "far_heavy", "dry_fire", "reload_viper9", "reload_cobra",
    "reload_hornet", "reload_mamba", "reload_raptor", "reload_falcon", "reload_hawk", "reload_grizzly", "reload_bulldog",
    "reload_jackal", "reload_longbow",
    "equip_gun", "impact_dirt", "impact_hard", "bullet_whiz", "hurt", "hitmark", "headshot", "kill", "step_grass1",
    "step_grass2", "step_grass3", "step_wood", "step_concrete", "land", "heli_loop", "wind_loop", "chute_open", "pickup",
    "gear", "door", "bandage", "syringe", "ui_click", "death", "win",
};

int sounds_write(const char *path, const char *wav_dir)
{
    static int16_t pcm[SND_RATE * 120];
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
