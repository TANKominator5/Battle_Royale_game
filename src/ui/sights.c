/* Survive Royale - iron sights, one per gun (see sights.h). */
#include "ui/sights.h"

#include "ui/font.h"
#include "uifile.h"

#define CX 427.0f
#define CY 240.0f

/* steel (black / blued) */
#define K_HI   0x6C7074FFu
#define K_MID  0x3E4246FFu
#define K_LO   0x222427FFu
#define K_BLK  0x131415FFu
#define K_EDGE 0x8E9296FFu
/* polished stainless */
#define S_HI   0xC4C8CCFFu
#define S_MID  0x92969AFFu
#define S_LO   0x5C6064FFu
/* tan polymer */
#define T_HI   0xA8987AFFu
#define T_MID  0x857659FFu
#define T_LO   0x5A4F3CFFu
/* olive */
#define O_HI   0x7C8660FFu
#define O_MID  0x59623FFFu
#define O_LO   0x363C26FFu
#define WHITE  0xF2F2EEFFu

typedef struct S { Batch *b; float kx, ky, dy; } S;

/* Quad: corners top-left, top-right, bottom-left, bottom-right; ct at the top, cb at the bottom. */
static void Q(const S *s, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
              uint32_t ct, uint32_t cb)
{
    const float x[4] = { x0 * s->kx, x1 * s->kx, x2 * s->kx, x3 * s->kx };
    const float y[4] = { (y0 + s->dy) * s->ky, (y1 + s->dy) * s->ky, (y2 + s->dy) * s->ky, (y3 + s->dy) * s->ky };
    const uint32_t c[4] = { ct, ct, cb, cb };
    batch_quad4(s->b, x, y, c);
}

static void R(const S *s, float x, float y, float w, float h, uint32_t ct, uint32_t cb)
{
    Q(s, x, y, x + w, y, x, y + h, x + w, y + h, ct, cb);
}

/* Horizontal gradient (left -> right): rounded-looking posts and tubes. */
static void RH(const S *s, float x, float y, float w, float h, uint32_t cl, uint32_t cr)
{
    const float xs[4] = { x * s->kx, (x + w) * s->kx, x * s->kx, (x + w) * s->kx };
    const float ys[4] = { (y + s->dy) * s->ky, (y + s->dy) * s->ky, (y + h + s->dy) * s->ky, (y + h + s->dy) * s->ky };
    const uint32_t c[4] = { cl, cr, cl, cr };
    batch_quad4(s->b, xs, ys, c);
}

/* Lens-mask quarters: opaque outside a circle of radius r at (cx, cy), inside its bounding square. */
static void round_hole(const S *s, float cx, float cy, float r, uint32_t c)
{
    const float S0 = (float)UI_QUARTER_S, x0 = (float)UI_MASK_X, y0 = (float)UI_MASK_Y;
    for (int q = 0; q < 4; ++q) {
        const int right = q & 1, bottom = q >> 1;
        batch_textured(s->b, (right ? cx : cx - r) * s->kx, (bottom ? cy : cy - r) * s->ky + s->dy * s->ky, r * s->kx, r * s->ky,
                       right ? x0 + S0 : x0, bottom ? y0 + S0 : y0, right ? x0 : x0 + S0, bottom ? y0 : y0 + S0, c);
    }
}

/* Ring of radius r, about t thick (stacked thin rings from ui.bin). */
static void ring(const S *s, float cx, float cy, float r, float t, uint32_t c)
{
    const float S0 = (float)UI_QUARTER_S, x0 = (float)UI_RING_X, y0 = (float)UI_RING_Y;
    for (float rr = r; rr > r - t + 0.01f; rr -= 0.08f * rr) {
        for (int q = 0; q < 4; ++q) {
            const int right = q & 1, bottom = q >> 1;
            batch_textured(s->b, (right ? cx : cx - rr) * s->kx, ((bottom ? cy : cy - rr) + s->dy) * s->ky, rr * s->kx, rr * s->ky,
                           right ? x0 + S0 : x0, bottom ? y0 + S0 : y0, right ? x0 : x0 + S0, bottom ? y0 : y0 + S0, c);
        }
        if (rr < 3.0f) break;
    }
}

static void disc(const S *s, float cx, float cy, float r, uint32_t c)
{
    batch_shape(s->b, SHAPE_DISC, cx * s->kx, (cy + s->dy) * s->ky, r * s->kx, c);
}

/* A plate with a round aperture of radius r at the aim point: plate box x0..x1, y0..y1. */
static void aperture_plate(const S *s, float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    R(s, x0, y0, x1 - x0, (CY - r) - y0, c, c);
    R(s, x0, CY + r, x1 - x0, y1 - (CY + r), c, c);
    R(s, x0, CY - r, (CX - r) - x0, 2.0f * r, c, c);
    R(s, CX + r, CY - r, x1 - (CX + r), 2.0f * r, c, c);
    round_hole(s, CX, CY, r, c);
}

/* Receiver / slide / rail running from the rear sight to the bottom of the screen. */
static void receiver(const S *s, float top, float half_top, float half_bot, uint32_t ct, uint32_t cb)
{
    Q(s, CX - half_top, top, CX + half_top, top, CX - half_bot, 480.0f, CX + half_bot, 480.0f, ct, cb);
    Q(s, CX - half_top, top, CX + half_top, top, CX - half_top - 2.0f, top + 3.0f, CX + half_top + 2.0f, top + 3.0f,
      K_EDGE, ct);                                         /* lit top edge */
}

/* Front post with its tip on the aim point. */
static void post(const S *s, float w, float h, uint32_t cl, uint32_t cr)
{
    RH(s, CX - w * 0.5f, CY, w, h, cl, cr);
}

/* ---- the eleven sights ---- */

static void viper(const S *s)               /* pistol: 3-dot, U notch on a slide */
{
    receiver(s, 300.0f, 96.0f, 124.0f, K_MID, K_LO);
    for (int i = 0; i < 7; ++i) R(s, CX - 84.0f + (float)i * 26.0f, 408.0f, 6.0f, 72.0f, K_LO, K_BLK);   /* serrations */
    post(s, 12.0f, 40.0f, K_HI, K_LO);
    disc(s, CX, CY + 6.0f, 3.6f, WHITE);
    R(s, CX - 82.0f, CY, 68.0f, 60.0f, K_HI, K_MID);        /* rear blade, notch 28 x 22 */
    R(s, CX + 14.0f, CY, 68.0f, 60.0f, K_HI, K_MID);
    R(s, CX - 14.0f, CY + 22.0f, 28.0f, 38.0f, K_MID, K_MID);
    R(s, CX - 82.0f, CY, 164.0f, 2.5f, K_EDGE, K_EDGE);
    disc(s, CX - 44.0f, CY + 15.0f, 5.5f, WHITE);
    disc(s, CX + 44.0f, CY + 15.0f, 5.5f, WHITE);
}

static void cobra(const S *s)               /* stainless revolver: ramp front with red insert, top-strap groove */
{
    Q(s, CX - 5.0f, CY, CX + 5.0f, CY, CX - 9.0f, CY + 28.0f, CX + 9.0f, CY + 28.0f, S_MID, S_LO);
    R(s, CX - 4.0f, CY + 1.0f, 8.0f, 9.0f, 0xD8382AFFu, 0xA82A20FFu);
    Q(s, CX - 46.0f, 266.0f, CX + 46.0f, 266.0f, CX - 160.0f, 480.0f, CX + 160.0f, 480.0f, S_HI, S_LO);   /* top strap */
    Q(s, CX - 10.0f, 266.0f, CX + 10.0f, 266.0f, CX - 34.0f, 480.0f, CX + 34.0f, 480.0f, K_LO, K_BLK);    /* groove */
    Q(s, CX - 46.0f, 266.0f, CX - 10.0f, 266.0f, CX - 48.0f, 270.0f, CX - 11.0f, 270.0f, WHITE, S_HI);
    Q(s, CX + 10.0f, 266.0f, CX + 46.0f, 266.0f, CX + 11.0f, 270.0f, CX + 48.0f, 270.0f, WHITE, S_HI);
    RH(s, CX - 26.0f, 418.0f, 52.0f, 62.0f, S_MID, S_LO);  /* hammer spur */
    for (int i = 0; i < 4; ++i) R(s, CX - 26.0f, 424.0f + (float)i * 12.0f, 52.0f, 4.0f, S_LO, K_LO);
}

static void hornet(const S *s)              /* SMG: hooded front ring, drum diopter rear */
{
    ring(s, CX, CY, 30.0f, 6.0f, K_LO);
    post(s, 6.0f, 30.0f, K_MID, K_LO);
    R(s, CX - 7.0f, CY + 28.0f, 14.0f, 22.0f, K_MID, K_LO);
    aperture_plate(s, CX - 96.0f, CY - 92.0f, CX + 96.0f, CY + 96.0f, 46.0f, K_MID);
    ring(s, CX, CY, 52.0f, 6.0f, K_HI);                    /* bevel round the aperture */
    R(s, CX - 96.0f, CY - 92.0f, 192.0f, 3.0f, K_EDGE, K_EDGE);
    for (int i = -1; i <= 1; i += 2) RH(s, CX + (float)i * 112.0f - 16.0f, CY - 110.0f, 32.0f, 260.0f,
                                       i < 0 ? K_HI : K_MID, i < 0 ? K_MID : K_LO);   /* wings */
    receiver(s, CY + 96.0f, 110.0f, 160.0f, K_MID, K_BLK);
}

static void mamba(const S *s)               /* tan machine pistol: eared post, square notch */
{
    post(s, 10.0f, 44.0f, K_MID, K_LO);
    for (int i = -1; i <= 1; i += 2) {
        const float x = CX + (float)i * 22.0f;
        Q(s, x - 4.0f, CY - 18.0f, x + 4.0f, CY - 18.0f, x - 6.0f, CY + 44.0f, x + 6.0f, CY + 44.0f, K_MID, K_LO);
    }
    R(s, CX - 30.0f, CY + 38.0f, 60.0f, 10.0f, K_MID, K_LO);
    R(s, CX - 96.0f, CY, 80.0f, 72.0f, T_HI, T_MID);
    R(s, CX + 16.0f, CY, 80.0f, 72.0f, T_HI, T_MID);
    R(s, CX - 16.0f, CY + 30.0f, 32.0f, 42.0f, T_MID, T_MID);
    R(s, CX - 96.0f, CY, 192.0f, 2.5f, 0xC8BA9CFFu, 0xC8BA9CFFu);
    receiver(s, CY + 72.0f, 104.0f, 168.0f, T_MID, T_LO);
}

static void raptor(const S *s)              /* AR: A-frame front tower, winged peep, ribbed rail */
{
    post(s, 6.0f, 56.0f, K_HI, K_LO);
    for (int i = -1; i <= 1; i += 2)
        Q(s, CX + (float)i * 12.0f - 4.0f, CY - 16.0f, CX + (float)i * 12.0f + 4.0f, CY - 16.0f,
          CX + (float)i * 30.0f - 6.0f, CY + 60.0f, CX + (float)i * 30.0f + 6.0f, CY + 60.0f, K_MID, K_LO);
    R(s, CX - 36.0f, CY + 52.0f, 72.0f, 12.0f, K_MID, K_LO);
    aperture_plate(s, CX - 62.0f, CY - 58.0f, CX + 62.0f, CY + 52.0f, 24.0f, K_MID);
    ring(s, CX, CY, 27.0f, 3.0f, K_HI);
    R(s, CX - 62.0f, CY - 58.0f, 124.0f, 3.0f, K_EDGE, K_EDGE);
    for (int i = -1; i <= 1; i += 2) {                     /* protective wings */
        const float x = CX + (float)i * 78.0f;
        Q(s, x - 14.0f, CY - 86.0f, x + 14.0f, CY - 86.0f, x - 20.0f, CY + 92.0f, x + 20.0f, CY + 92.0f,
          i < 0 ? K_HI : K_MID, K_LO);
    }
    R(s, CX - 98.0f, CY + 52.0f, 196.0f, 40.0f, K_MID, K_LO);
    receiver(s, CY + 92.0f, 74.0f, 140.0f, K_LO, K_BLK);
    for (int i = 0; i < 8; ++i) {                          /* rail slots */
        const float y = CY + 104.0f + (float)i * 18.0f, f = (y - (CY + 92.0f)) / (480.0f - (CY + 92.0f));
        const float hw = 74.0f + (140.0f - 74.0f) * f;
        R(s, CX - hw + 4.0f, y, 2.0f * hw - 8.0f, 4.0f + 3.0f * f, K_MID, K_MID);
    }
}

static void falcon(const S *s)              /* olive bullpup: hooded post, ring on a carry handle */
{
    post(s, 6.0f, 40.0f, K_MID, K_LO);
    R(s, CX - 26.0f, CY - 24.0f, 52.0f, 8.0f, O_MID, O_LO);
    RH(s, CX - 26.0f, CY - 24.0f, 7.0f, 64.0f, O_HI, O_LO);
    RH(s, CX + 19.0f, CY - 24.0f, 7.0f, 64.0f, O_MID, O_LO);
    ring(s, CX, CY, 46.0f, 14.0f, O_MID);
    ring(s, CX, CY, 46.0f, 2.5f, O_HI);
    R(s, CX - 30.0f, CY + 40.0f, 60.0f, 60.0f, O_MID, O_LO);
    receiver(s, CY + 100.0f, 70.0f, 130.0f, O_MID, O_LO);
}

static void hawk(const S *s)                /* tan marksman: globe front, diopter cup rear */
{
    ring(s, CX, CY, 24.0f, 5.0f, K_LO);
    post(s, 4.0f, 24.0f, K_MID, K_LO);
    R(s, CX - 5.0f, CY + 22.0f, 10.0f, 30.0f, K_MID, K_LO);
    aperture_plate(s, CX - 84.0f, CY - 84.0f, CX + 84.0f, CY + 84.0f, 34.0f, K_LO);
    ring(s, CX, CY, 40.0f, 6.0f, K_MID);
    ring(s, CX, CY, 84.0f, 18.0f, K_MID);                  /* round cup edge */
    R(s, CX - 40.0f, CY + 84.0f, 80.0f, 30.0f, K_MID, K_LO);
    receiver(s, CY + 114.0f, 90.0f, 150.0f, T_MID, T_LO);
}

static void grizzly(const S *s)             /* LMG: heavy guarded post, ladder leaf */
{
    post(s, 10.0f, 56.0f, K_HI, K_LO);
    for (int i = -1; i <= 1; i += 2) {
        const float x = CX + (float)i * 33.0f;
        Q(s, x - 6.0f, CY - 26.0f, x + 6.0f, CY - 26.0f, x - 8.0f, CY + 60.0f, x + 8.0f, CY + 60.0f, K_MID, K_LO);
    }
    R(s, CX - 42.0f, CY + 52.0f, 84.0f, 14.0f, K_MID, K_LO);
    R(s, CX - 114.0f, CY, 92.0f, 92.0f, K_HI, K_MID);
    R(s, CX + 22.0f, CY, 92.0f, 92.0f, K_HI, K_MID);
    R(s, CX - 22.0f, CY + 30.0f, 44.0f, 62.0f, K_MID, K_MID);
    R(s, CX - 114.0f, CY, 228.0f, 3.0f, K_EDGE, K_EDGE);
    for (int i = -1; i <= 1; i += 2) RH(s, CX + (float)i * 124.0f - 7.0f, CY - 50.0f, 14.0f, 150.0f, K_HI, K_LO);  /* ladder */
    for (int k = 0; k < 4; ++k) R(s, CX - 124.0f, CY - 46.0f + (float)k * 12.0f, 10.0f, 3.0f, K_EDGE, K_EDGE);
    receiver(s, CY + 92.0f, 132.0f, 200.0f, K_MID, K_BLK);
    for (int i = 0; i < 5; ++i) R(s, CX - 100.0f + (float)i * 50.0f, CY + 110.0f, 8.0f, 130.0f, K_LO, K_BLK);   /* cover ribs */
}

static void bulldog(const S *s)             /* pump shotgun: ghost ring, orange bead */
{
    RH(s, CX - 3.0f, CY + 4.0f, 6.0f, 46.0f, K_MID, K_LO);
    disc(s, CX, CY + 2.0f, 5.5f, 0xF08A22FFu);
    ring(s, CX, CY, 50.0f, 7.0f, K_LO);
    ring(s, CX, CY, 50.0f, 2.0f, K_HI);
    for (int i = -1; i <= 1; i += 2) {
        const float x = CX + (float)i * 70.0f;
        Q(s, x - 10.0f, CY - 60.0f, x + 10.0f, CY - 60.0f, x - 14.0f, CY + 74.0f, x + 14.0f, CY + 74.0f,
          i < 0 ? K_HI : K_MID, K_LO);
    }
    R(s, CX - 14.0f, CY + 48.0f, 28.0f, 26.0f, K_MID, K_LO);
    R(s, CX - 84.0f, CY + 74.0f, 168.0f, 24.0f, K_MID, K_LO);
    receiver(s, CY + 98.0f, 70.0f, 128.0f, K_LO, K_BLK);
}

static void jackal(const S *s)              /* double barrel: no rear sight, rib between the barrels, brass bead */
{
    for (int i = -1; i <= 1; i += 2) {                     /* the two barrels, seen along the top */
        Q(s, CX + (float)i * 8.0f - 10.0f, CY + 8.0f, CX + (float)i * 8.0f + 10.0f, CY + 8.0f,
          CX + (float)i * 92.0f - 64.0f, 480.0f, CX + (float)i * 92.0f + 64.0f, 480.0f, K_MID, K_LO);
        Q(s, CX + (float)i * 8.0f - 2.0f, CY + 8.0f, CX + (float)i * 8.0f + 2.0f, CY + 8.0f,
          CX + (float)i * 92.0f - 12.0f, 480.0f, CX + (float)i * 92.0f + 12.0f, 480.0f, K_HI, K_EDGE);   /* shine */
    }
    Q(s, CX - 3.0f, CY + 4.0f, CX + 3.0f, CY + 4.0f, CX - 26.0f, 480.0f, CX + 26.0f, 480.0f, K_LO, K_BLK);   /* rib */
    Q(s, CX - 1.0f, CY + 6.0f, CX + 1.0f, CY + 6.0f, CX - 6.0f, 480.0f, CX + 6.0f, 480.0f, K_MID, K_MID);
    disc(s, CX, CY + 1.0f, 5.0f, 0xD8B048FFu);
    R(s, CX - 190.0f, 452.0f, 380.0f, 28.0f, 0x6E4A2CFFu, 0x4A301CFFu);   /* the breech and wood */
}

static void longbow(const S *s)             /* olive sniper backup irons: thin eared post, low notch blade */
{
    post(s, 4.0f, 50.0f, K_MID, K_LO);
    RH(s, CX - 21.0f, CY - 20.0f, 5.0f, 70.0f, K_HI, K_LO);
    RH(s, CX + 16.0f, CY - 20.0f, 5.0f, 70.0f, K_MID, K_LO);
    R(s, CX - 21.0f, CY + 46.0f, 42.0f, 6.0f, K_MID, K_LO);
    R(s, CX - 126.0f, CY, 118.0f, 34.0f, K_HI, K_MID);
    R(s, CX + 8.0f, CY, 118.0f, 34.0f, K_HI, K_MID);
    R(s, CX - 8.0f, CY + 16.0f, 16.0f, 18.0f, K_MID, K_MID);
    R(s, CX - 126.0f, CY, 252.0f, 2.0f, K_EDGE, K_EDGE);
    R(s, CX - 136.0f, CY + 34.0f, 272.0f, 18.0f, K_MID, K_LO);
    receiver(s, CY + 52.0f, 56.0f, 144.0f, O_MID, O_LO);
    for (int i = 0; i < 4; ++i) R(s, CX - 40.0f, CY + 80.0f + (float)i * 34.0f, 80.0f, 8.0f, K_LO, K_LO);   /* scope rail */
}

void sight_iron_draw(Batch *b, float kx, float ky, int weapon, float kick)
{
    S s = { b, kx, ky, -kick * 5.0f };
    switch (weapon) {
    case 0:  viper(&s);   break;
    case 1:  cobra(&s);   break;
    case 2:  hornet(&s);  break;
    case 3:  mamba(&s);   break;
    case 4:  raptor(&s);  break;
    case 5:  falcon(&s);  break;
    case 6:  hawk(&s);    break;
    case 7:  grizzly(&s); break;
    case 8:  bulldog(&s); break;
    case 9:  jackal(&s);  break;
    default: longbow(&s); break;
    }
}
