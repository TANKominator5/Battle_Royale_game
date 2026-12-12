/*
 * Survive Royale - damage, armour, healing (M23, PLAN.md 7.1-7.2).
 *   damage = base x falloff(distance) x zone x (1 - armour reduction)
 *   zones: head (above 1.5 m, x2.0, sniper x2.5) / torso x1.0 / legs (below
 *   0.9 m) x0.8; crouched soldiers scale the heights.
 *   armour: helmet protects the head, vest the torso; durability drops by the
 *   damage before reduction and the item breaks (is removed) at 0.
 *   meds: bandage 4 s +10 (cap 75), first-aid kit 6 s -> 75, health shot 4 s
 *   then +40 over 20 s (cap 100), electrolyte 3 s then +25 over 15 s (cap 100). Using one slows you; firing, jumping or the
 *   sprint lock cancels it.
 * The same code serves the player and (M24+) the bots. No allocation.
 */
#ifndef SR_DAMAGE_H
#define SR_DAMAGE_H

#include <stdint.h>

#include "game/inventory.h"

enum { ZONE_LEGS = 0, ZONE_TORSO, ZONE_HEAD };

typedef struct Health {
    float hp;                    /* 0..100 */
    int   med;                   /* item being used, 0 = none */
    float use_t, use_len;        /* progress of the current use */
    float boost;                 /* health-shot / electrolyte HP still to come */
    float boost_rate;            /* ... per second */
    float hurt_dir[4];           /* bearings (deg, world) of recent damage */
    float hurt_t[4];             /* seconds left on screen */
    int   hurt_next;
} Health;

void  health_reset(Health *h);

/* Ray (unit d) against a standing / crouched soldier (vertical cylinder at
 * feet). Returns 1 with the distance and hit zone. */
int   soldier_ray(const float o[3], const float d[3], const float feet[3], float crouch, float max_t,
                  float *t, int *zone);

/* Damage of one bullet / pellet of weapon index w at a distance to a zone, before armour. */
float damage_base(int w, float dist, int zone);

/* Applies armour from the inventory (wears it, may break it) and takes the
 * rest off hp. src_bearing: world bearing towards the attacker (degrees) for
 * the direction indicator, or < -999 for none. Returns the HP lost. */
float damage_take(Health *h, Inventory *v, float dmg, int zone, float src_bearing);

/* Starts the best med for the current HP (bots). Returns the item or 0. */
int   health_use(Health *h, const Inventory *v);
/* 1 if this med (ITEM_BANDAGE / ITEM_FIRSTAID / ITEM_HEALTHSHOT) could be started now:
 * alive, nothing else in use, one in the bag, and under its cap (bandage and
 * first-aid kit below MED_CAP_SMALL; health shot below 100 with no boost running). */
int   health_can_use(const Health *h, const Inventory *v, int item);
/* Starts the chosen med (the player's med picker) if health_can_use. Returns 1 if started. */
int   health_use_item(Health *h, const Inventory *v, int item);
void  health_cancel(Health *h);
/* One step: med progress (completes -> item consumed), health-shot boost, indicator timers. */
void  health_step(Health *h, Inventory *v, float dt);

/* Armour durability of a fresh item (helmet / vest L1-L3). */
int   armour_max(int item);

int   damage_selftest(void);

#endif /* SR_DAMAGE_H */
