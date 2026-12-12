/*
 * Survive Royale - the player's inventory (M17, PLAN.md 7.2).
 *   2 weapon slots (one active or none = empty hands);
 *   worn helmet / vest / backpack (picking up another swaps: the old one is
 *   dropped where you stand);
 *   ammo and meds stacked in the backpack, limited by its capacity
 *   (none 50 / L1 150 / L2 200 / L3 250 weight units).
 * Fixed-size state, no allocation; drops go back into the LootState pool.
 */
#ifndef SR_INVENTORY_H
#define SR_INVENTORY_H

#include <stdint.h>

#include "game/items.h"
#include "game/loot.h"

#define INV_NO_SLOT  0xFFu

typedef struct Inventory {
    uint8_t  weapon[2];          /* ITEM_* or ITEM_NONE */
    uint8_t  mag[2];             /* M22: rounds loaded in each weapon */
    uint8_t  scope[2];           /* M22: fitted sight (ITEM_SCOPE_*) or 0 = iron sights */
    uint8_t  active;             /* 0 / 1, or INV_NO_SLOT = empty hands (the knife if carried, else fists) */
    uint8_t  melee;              /* ITEM_KNIFE carried, or ITEM_NONE (user: melee) */
    uint8_t  helmet, vest, pack; /* worn ITEM_* or ITEM_NONE */
    uint16_t helmet_dur, vest_dur;   /* M23: armour durability left */
    uint16_t count[ITEM_COUNT];  /* stacked ammo and meds */
} Inventory;

typedef enum PickResult { PICK_NONE = 0, PICK_ALL, PICK_PART, PICK_FULL } PickResult;

void  inv_reset(Inventory *v);
float inv_weight(const Inventory *v);
float inv_capacity(const Inventory *v);
/* Extra room a worn vest gives (user after milestone 3). */
float inv_vest_room(int vest_item);
/* Takes the sight off the gun in slot s into the bag (onto the ground if there is no room). 1 if detached. */
int   inv_detach_scope(Inventory *v, LootState *l, int s, const float pos[3], float yaw_deg);

/* How many units of loot item i would fit (0 = backpack full). */
int   inv_room_for(const Inventory *v, int item, int count);

/* Picks up loot item idx; anything it replaces is dropped at pos. */
PickResult inv_pickup(Inventory *v, LootState *l, int idx, const float pos[3], float yaw_deg);

/* Drops the weapon in slot s at pos (no-op if empty); its loaded rounds and sight go into the bag first. */
void  inv_drop_weapon(Inventory *v, LootState *l, int s, const float pos[3], float yaw_deg);

/* Drops the worn helmet / vest / backpack (kind = IK_*); a backpack only if the
 * load fits without it. Returns 1 if something was dropped. */
int   inv_drop_gear(Inventory *v, LootState *l, int kind, const float pos[3], float yaw_deg);
/* Drops the whole stack of an ammo / med item (in ground stacks of <= 255). */
int   inv_drop_stack(Inventory *v, LootState *l, int item, const float pos[3], float yaw_deg);

/* M22 sights. Fits a sight from the bag on the weapon in hand (the one it
 * replaces goes back into the bag). Returns 1 if fitted. */
int   inv_fit_scope(Inventory *v, int scope_item);
/* 1 if weapon item w can take the sight. */
int   inv_scope_fits(int weapon_item, int scope_item);

/* Nearest item within reach on the player's floor, preferring what lies in
 * front (fx, fz = facing). -1 if none. */
int   loot_nearest(const LootState *l, float x, float y, float z, float fx, float fz, float reach);

/* Level 0..3 of the worn helmet / vest / backpack (for the soldier's look). */
int   inv_level(int item);

int   inventory_selftest(void);           /* dev builds: pickup rules, logs PASS/FAIL */

#endif /* SR_INVENTORY_H */
