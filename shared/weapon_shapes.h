/*
 * Survive Royale - weapon side profiles (own designs, generic invented
 * weapons). One table drives both the guns lying on the ground (game: each
 * box is extruded by its thickness, the gun lies on its side) and the HUD
 * silhouettes (baker: the profile rasterised into ui.bin), so they match.
 * Order = item order (ITEM_PISTOL .. ITEM_SNIPER in src/game/items.h).
 *
 * Profile units: metres. x along the gun (stock -> muzzle = -x -> +x),
 * y up in the side view (lying on the ground this becomes the horizontal
 * axis across the gun), t = thickness (lying on the ground: height).
 */
#ifndef SR_WEAPON_SHAPES_H
#define SR_WEAPON_SHAPES_H

#include <stdint.h>

#define WEAPON_SHAPE_COUNT  11
#define WEAPON_SHAPE_BOXES  8

typedef struct WBox {
    float   x0, x1, y0, y1, t;      /* profile rectangle, thickness */
    uint8_t r, g, b;
} WBox;

typedef struct WeaponShape {
    int  n;
    WBox b[WEAPON_SHAPE_BOXES];
} WeaponShape;

#define WS_METAL   0x2E, 0x30, 0x32
#define WS_POLY    0x3C, 0x3E, 0x3A
#define WS_WOOD    0x70, 0x4C, 0x2E
#define WS_OLIVE   0x44, 0x4E, 0x34
#define WS_TAN     0x8A, 0x7A, 0x5C
#define WS_GLASS   0x22, 0x22, 0x24

static const WeaponShape k_weapon_shapes[WEAPON_SHAPE_COUNT] = {
    /* VIPER 9 (pistol): slide, frame, grip, trigger guard */
    { 4, { { -0.090f, 0.100f, 0.030f, 0.066f, 0.030f, WS_METAL },
           { -0.070f, 0.080f, 0.012f, 0.032f, 0.028f, WS_POLY },
           { -0.085f, -0.035f, -0.075f, 0.020f, 0.030f, WS_POLY },
           { -0.032f, 0.005f, -0.010f, 0.014f, 0.012f, WS_POLY } } },
    /* COBRA (heavy revolver): long barrel, cylinder, frame, wooden grip, hammer */
    { 5, { { 0.030f, 0.190f, 0.038f, 0.062f, 0.024f, WS_METAL },
           { -0.030f, 0.040f, 0.012f, 0.072f, 0.046f, WS_METAL },
           { -0.065f, 0.030f, 0.020f, 0.078f, 0.030f, WS_METAL },
           { -0.110f, -0.050f, -0.080f, 0.030f, 0.034f, WS_WOOD },
           { -0.080f, -0.058f, 0.068f, 0.090f, 0.014f, WS_METAL } } },
    /* HORNET (SMG): receiver, barrel, long straight magazine, grip, wire stock, butt */
    { 6, { { -0.100f, 0.180f, 0.000f, 0.065f, 0.040f, WS_METAL },
           { 0.180f, 0.300f, 0.022f, 0.042f, 0.022f, WS_METAL },
           { 0.020f, 0.058f, -0.170f, 0.000f, 0.028f, WS_POLY },
           { -0.068f, -0.030f, -0.100f, 0.000f, 0.032f, WS_POLY },
           { -0.300f, -0.100f, 0.012f, 0.028f, 0.014f, WS_METAL },
           { -0.320f, -0.290f, -0.040f, 0.050f, 0.020f, WS_METAL } } },
    /* MAMBA (compact machine pistol): boxy body, shroud, magazine in the grip, front grip */
    { 4, { { -0.100f, 0.130f, 0.000f, 0.072f, 0.042f, WS_TAN },
           { 0.130f, 0.190f, 0.020f, 0.052f, 0.030f, WS_METAL },
           { -0.055f, -0.012f, -0.165f, 0.000f, 0.030f, WS_POLY },
           { 0.070f, 0.102f, -0.065f, 0.000f, 0.030f, WS_POLY } } },
    /* RAPTOR (assault rifle): butt, stock, receiver, handguard, barrel, curved magazine (2), grip */
    { 8, { { -0.460f, -0.410f, -0.065f, 0.050f, 0.040f, WS_POLY },
           { -0.410f, -0.220f, -0.035f, 0.045f, 0.034f, WS_POLY },
           { -0.220f, 0.120f, -0.010f, 0.065f, 0.044f, WS_METAL },
           { 0.120f, 0.300f, 0.000f, 0.052f, 0.040f, WS_POLY },
           { 0.300f, 0.470f, 0.016f, 0.036f, 0.020f, WS_METAL },
           { 0.020f, 0.072f, -0.120f, -0.010f, 0.030f, WS_METAL },
           { 0.045f, 0.098f, -0.180f, -0.115f, 0.030f, WS_METAL },
           { -0.125f, -0.082f, -0.110f, -0.010f, 0.034f, WS_POLY } } },
    /* FALCON (bullpup rifle): long body, butt plate, magazine behind the grip, grip, barrel, carry handle */
    { 6, { { -0.320f, 0.180f, -0.012f, 0.082f, 0.050f, WS_OLIVE },
           { -0.345f, -0.320f, -0.035f, 0.082f, 0.046f, WS_POLY },
           { -0.250f, -0.188f, -0.130f, -0.012f, 0.030f, WS_METAL },
           { -0.060f, -0.018f, -0.110f, -0.012f, 0.032f, WS_POLY },
           { 0.180f, 0.330f, 0.022f, 0.042f, 0.020f, WS_METAL },
           { -0.160f, 0.090f, 0.082f, 0.112f, 0.020f, WS_OLIVE } } },
    /* HAWK (marksman rifle): stock, receiver, long handguard, barrel, short scope, box magazine, grip */
    { 7, { { -0.500f, -0.250f, -0.045f, 0.050f, 0.038f, WS_TAN },
           { -0.250f, 0.120f, 0.000f, 0.060f, 0.042f, WS_METAL },
           { 0.120f, 0.400f, 0.006f, 0.050f, 0.038f, WS_TAN },
           { 0.400f, 0.600f, 0.018f, 0.036f, 0.020f, WS_METAL },
           { -0.120f, 0.060f, 0.070f, 0.096f, 0.032f, WS_GLASS },
           { 0.000f, 0.052f, -0.105f, 0.000f, 0.030f, WS_METAL },
           { -0.155f, -0.112f, -0.105f, 0.000f, 0.034f, WS_POLY } } },
    /* GRIZZLY (light machine gun): stock, big receiver, heavy barrel, box magazine, bipod, carry handle, grip */
    { 7, { { -0.520f, -0.280f, -0.050f, 0.050f, 0.040f, WS_POLY },
           { -0.280f, 0.150f, -0.012f, 0.085f, 0.056f, WS_METAL },
           { 0.150f, 0.600f, 0.020f, 0.048f, 0.026f, WS_METAL },
           { -0.110f, 0.050f, -0.150f, -0.012f, 0.070f, WS_OLIVE },
           { 0.420f, 0.448f, -0.130f, 0.020f, 0.020f, WS_METAL },
           { -0.060f, 0.100f, 0.085f, 0.115f, 0.018f, WS_METAL },
           { -0.205f, -0.162f, -0.115f, -0.012f, 0.034f, WS_POLY } } },
    /* BULLDOG (pump shotgun): wooden stock, grip, receiver, barrel, tube magazine, wooden pump */
    { 6, { { -0.520f, -0.250f, -0.055f, 0.040f, 0.040f, WS_WOOD },
           { -0.260f, -0.200f, -0.070f, 0.000f, 0.036f, WS_WOOD },
           { -0.250f, 0.010f, -0.012f, 0.062f, 0.042f, WS_METAL },
           { 0.010f, 0.540f, 0.028f, 0.054f, 0.026f, WS_METAL },
           { 0.010f, 0.380f, -0.004f, 0.024f, 0.022f, WS_METAL },
           { 0.110f, 0.290f, -0.024f, 0.030f, 0.040f, WS_WOOD } } },
    /* JACKAL (double-barrel shotgun): wooden stock, grip, action, two stacked barrels, fore-end */
    { 6, { { -0.460f, -0.210f, -0.065f, 0.034f, 0.040f, WS_WOOD },
           { -0.225f, -0.165f, -0.075f, 0.000f, 0.036f, WS_WOOD },
           { -0.200f, -0.050f, -0.012f, 0.052f, 0.044f, WS_METAL },
           { -0.050f, 0.440f, 0.000f, 0.024f, 0.026f, WS_METAL },
           { -0.050f, 0.440f, 0.026f, 0.050f, 0.026f, WS_METAL },
           { -0.050f, 0.150f, -0.024f, 0.010f, 0.042f, WS_WOOD } } },
    /* LONGBOW (sniper rifle): olive stock + cheek rest, grip, receiver, long barrel, scope, mount, magazine */
    { 8, { { -0.580f, -0.210f, -0.055f, 0.045f, 0.040f, WS_OLIVE },
           { -0.500f, -0.300f, 0.045f, 0.070f, 0.030f, WS_OLIVE },
           { -0.215f, -0.170f, -0.085f, 0.000f, 0.034f, WS_OLIVE },
           { -0.210f, 0.120f, 0.000f, 0.055f, 0.040f, WS_METAL },
           { 0.120f, 0.640f, 0.017f, 0.037f, 0.020f, WS_METAL },
           { -0.170f, 0.130f, 0.078f, 0.112f, 0.034f, WS_GLASS },
           { -0.080f, 0.050f, 0.055f, 0.080f, 0.020f, WS_METAL },
           { -0.010f, 0.050f, -0.050f, 0.000f, 0.028f, WS_METAL } } },
};

#endif /* SR_WEAPON_SHAPES_H */
