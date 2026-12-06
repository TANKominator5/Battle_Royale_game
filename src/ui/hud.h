/*
 * Survive Royale - HUD v1 (M18, PLAN.md section 8). Drawn into the UI batch
 * (same texture and draw call as the controls), layout in reference units
 * (854 x 480) scaled to the render size:
 *   compass        top centre, 15 degree ticks, N/NE/E... labels, heading
 *   alive / timer  top right
 *   health bar     bottom centre, 10 segments, red below 25 HP
 *   weapon / ammo  bottom right: the weapon in hand and its ammo in the bag
 *   gear           bottom left: helmet / vest / backpack levels
 * Text uses the baked HUD font (ui.bin). No allocation, no printf.
 */
#ifndef SR_HUD_H
#define SR_HUD_H

#include <stdint.h>

#include "ui/batch.h"

enum { HUD_GROUND = 0, HUD_FLIGHT, HUD_DROP };

typedef struct HudState {
    int         mode;              /* HUD_*: what the current match phase shows */
    float       auto_jump_s;       /* helicopter: seconds until the auto-eject */
    float       height_m;          /* descent: height above the ground */
    float       start_m;           /* ... at the jump (altitude meter scale) */
    float       fall_kmh;          /* ... vertical speed */
    int         chute;
    float       hp;                /* 0..100 */
    float       yaw_deg;           /* camera heading, 0 = north (-Z) */
    int         alive;             /* players + bots alive */
    float       time_s;            /* match time */
    const char *weapon;            /* label of the weapon in hand, or NULL */
    int         weapon_icon;       /* its silhouette index, -1 = none */
    int         ammo;              /* its ammo in the bag (-1 = none) */
    int         helmet, vest, pack;   /* levels 0..3 */
} HudState;

void hud_draw(Batch *b, int32_t w, int32_t h, const HudState *s);

/* Start screen title (M20): drawn over the slow orbit of the island. */
void hud_menu(Batch *b, int32_t w, int32_t h);

#endif /* SR_HUD_H */
