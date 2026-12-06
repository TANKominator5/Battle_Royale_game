/*
 * Survive Royale - weapons (M22, PLAN.md 7.1; user after M21d: no over-the-
 * shoulder ADS, a SCOPE button instead; red dot / 2x / 4x sights, iron
 * sights on every gun; every gun its own recoil).
 *
 * The weapon controller runs in the fixed sim step: fire rate (semi / auto /
 * pump / bolt), magazine and reload from the bag, the scope toggle, spread
 * (hip / scoped, moving, in the air, crouched, bloom) and recoil (vertical
 * kick that climbs over a burst, horizontal jitter and drift, part of it
 * recovers after the burst, a short view punch). Hitscan itself is done by
 * the caller with world_raycast (it owns the camera). No allocation.
 */
#ifndef SR_WEAPONS_H
#define SR_WEAPONS_H

#include <stdint.h>

#include "game/inventory.h"

enum { WM_SEMI = 0, WM_AUTO, WM_PUMP };      /* PUMP: semi with a pump / bolt between shots */

typedef struct WeaponDef {
    float   dmg;                 /* per bullet / pellet (M23) */
    float   rpm;
    uint8_t mag;
    uint8_t mode;                /* WM_* */
    uint8_t pellets;             /* shotguns 12, else 1 */
    float   reload_s;
    float   range_full, range_zero, floor;   /* damage falloff (M23) */
    float   spread_hip, spread_aim;          /* degrees (cone half-angle) */
    float   iron_fov;            /* vertical FOV through the iron sights */
    /* recoil (degrees): kick up per shot, its growth over a burst, random
     * sideways, steady sideways drift, share that recovers, recovery speed,
     * view punch */
    float   kick, climb, side, drift, recover, recover_dps, punch;
    float   draw_s;              /* taking it in hand */
} WeaponDef;

extern const WeaponDef k_weapons[ITEM_WEAPON_COUNT];

/* Vertical FOV for a sight on weapon item w (scope 0 = iron sights). */
float weapon_scope_fov(int weapon_item, int scope_item);

typedef struct WeaponInput {
    uint8_t fire_held, fire_pressed, reload_pressed, scope_pressed;
    uint8_t can_fire;            /* on the ground, not vaulting, inventory closed */
    uint8_t moving, in_air, crouched;
} WeaponInput;

typedef struct WeaponCtl {
    uint8_t  slot_seen;          /* active slot last step (switching resets the state) */
    uint8_t  weapon_seen;
    uint8_t  scoped;
    uint8_t  reloading;
    uint8_t  burst;              /* shots in the current burst */
    float    scope_k;            /* 0 hip .. 1 through the sight (eased) */
    float    cooldown;           /* until the next shot may fire */
    float    reload_t;           /* reload time left */
    float    since_shot;
    float    bloom;              /* extra spread from recent shots, degrees */
    float    rec_pitch, rec_yaw; /* recoil still to recover */
    float    punch;              /* view punch, degrees (render only) */
    uint32_t rng;
    uint32_t shots;              /* total (stats) */
} WeaponCtl;

typedef struct ShotOut {
    int   fired;                 /* rays to cast this step (pellets), 0 = none */
    float spread_deg;            /* cone half-angle for these rays */
    float kick_pitch, kick_yaw;  /* apply to the camera after casting the rays */
} ShotOut;

void  weapon_reset(WeaponCtl *c);
/* One sim step. Applies recovery to *pitch / *yaw; returns the shot (if any). */
void  weapon_step(WeaponCtl *c, Inventory *v, const WeaponInput *in, float dt, float *pitch, float *yaw, ShotOut *out);
/* Current spread (for the crosshair), degrees. */
float weapon_spread(const WeaponCtl *c, const Inventory *v, const WeaponInput *in);
/* Uniform random in [-1, 1) from the controller's generator. */
float weapon_rand(WeaponCtl *c);

int   weapons_selftest(void);           /* dev builds: fire rate, recoil, reload, sight; logs PASS/FAIL */

#endif /* SR_WEAPONS_H */
