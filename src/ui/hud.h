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

/* Med picker: the column's slots are the meds with a count > 0, in k_med_items order from the
 * bottom (index i = k_med_items[i]). Shared by drawing and the touch code. */
enum { HUD_MEDS = 4, HUD_MEDCOL_CLOSE = HUD_MEDS };
/* Bounding box (x, y, w, h, reference units) of the column for these counts; 0 if empty. */
int  hud_medcol_rect(const int count[HUD_MEDS], float r[4]);
/* What a tap at (x, y) hits: med index 0..3, HUD_MEDCOL_CLOSE (the arrow), or -1. */
int  hud_medcol_hit(const int count[HUD_MEDS], float x, float y);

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
    int         mag;               /* M22: rounds loaded (-1 = no weapon) */
    float       reload_k;          /* 0 = not reloading, else 0..1 progress */
    float       reload_left;       /* seconds left, shown inside RELOAD */
    int         sight;             /* M22 view through the sight: 0 none, 1 iron, 2 red dot, 3 2x, 4 4x */
    float       crosshair;         /* hip crosshair gap, reference units (<0 = dot only) */
    float       kick;              /* recoil punch (degrees): the sight jumps */
    int         iron_baked;        /* the caller drew the baked iron sight picture (M22c) */
    /* M23 */
    float       boost;             /* health-shot HP still to come */
    int         med;               /* med in use (ITEM_*), 0 = none */
    float       med_k;             /* its progress 0..1 */
    int         hitmark;           /* 0 none, 1 hit, 2 headshot, 3 kill */
    float       hurt_rel[4];       /* damage directions relative to the view (deg, clockwise) */
    float       hurt_a[4];         /* their strength 0..1 */
    int         dead;              /* the death screen */
    int         result;            /* end screen: 1 WINNER, 2 YOU SURVIVED */
    int         kills;             /* bots the player killed */
    float       time_left;         /* seconds to the 10:00 end */
    /* M27 */
    int         paused;            /* the pause menu */
    int         place, players;    /* end screens: rank (1 = last alive) of players */
    int         bots_left;         /* YOU SURVIVED: bots still alive */
    const char *killer;            /* ELIMINATED: the killer's gun, NULL = none / unknown */
    int         fell;              /* ELIMINATED by fall damage */
    int         helmet, vest, pack;   /* levels 0..3 */
    int         marker;            /* the player's map marker: shown on the compass */
    float       marker_bearing;    /* degrees, 0 = north */
    /* med picker (user after M31; square MED + list, user after milestone 3): index i = item k_med_items[i] */
    int         med_btn;           /* MED is the square med button (not CANCEL, not hidden) */
    int         med_sel;           /* the med on it (ITEM_*), 0 = none carried */
    int         med_sel_count, med_sel_usable;
    int         bag_btn;           /* the round BAG is shown */
    int         reload_btn;        /* RELOAD is on screen */
    float       bag_k;             /* backpack load 0..1 (its rim) */
    int         med_open;          /* the med column above MED is shown */
    int         med_count[HUD_MEDS];   /* meds in the bag */
    int         med_usable[HUD_MEDS];  /* could be started now (else greyed) */
    float       med_left;          /* seconds left of the med in use */
} HudState;

void hud_draw(Batch *b, int32_t w, int32_t h, const HudState *s);
/* Drawn after the buttons: the med on MED and its arrow, the med list, BAG's load rim and level. */
void hud_top(Batch *b, int32_t w, int32_t h, const HudState *s);

/* Start screen title (M20): drawn over the slow orbit of the island. */
void hud_menu(Batch *b, int32_t w, int32_t h);
/* M28: the settings page behind its buttons (names, the level in use, a note). */
void hud_settings(Batch *b, int32_t w, int32_t h, int auto_q, const char *now_line);
/* M28: small FPS counter (top left, right of the pause button). */
void hud_fps(Batch *b, int32_t w, int32_t h, int fps, int res_w, int res_h);

#endif /* SR_HUD_H */
