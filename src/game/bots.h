/*
 * Survive Royale - bots (M24, PLAN.md 7.3): pool of BOT_MAX, LAND / LOOT / ROAM.
 *   LAND: at a random time in [5, 60] s after PLAY a bot appears on one of the
 *         baked landing points (20 of 40 picked per match).
 *   LOOT: nearest unclaimed ground-floor loot within 80 m; an item inside a
 *         building is reached through its door waypoint (closed doors are
 *         opened); picks up through the same inventory rules as the player.
 *         -> ROAM after 45-90 s or 4 pickups, or when nothing is left nearby.
 *   ROAM: walks to another site (town, farm, compound) and on to the next.
 * Movement uses the player's physics (slopes, water, colliders, doors) with a
 * seek heading and two feelers (+-30 deg, 4 m). Stuck: side-step -> new goal
 * -> hidden teleport to a landing point after 8 s (only when the player is
 * far). Decisions run round-robin (near 10 Hz, far 2 Hz); physics every step.
 * Combat comes in M25; bots take damage now and drop their gear on death.
 * Fixed pool, no allocation.
 */
#ifndef SR_BOTS_H
#define SR_BOTS_H

#include <stdint.h>

#include "game/anim.h"
#include "game/damage.h"
#include "game/game.h"
#include "game/inventory.h"
#include "game/loot.h"
#include "game/nav.h"

#define BOT_MAX 20

enum { BS_WAIT = 0, BS_LOOT, BS_ROAM, BS_DEAD, BS_GONE };

typedef struct Bot {
    Player    p;
    float     yaw;               /* heading, degrees (game convention) */
    uint8_t   state;
    uint8_t   phase;             /* LOOT: 0 to the door waypoint, 1 to the item */
    uint8_t   tick;              /* decision slot */
    uint8_t   pickups;
    int       land;              /* landing point */
    float     spawn_t;           /* match time it lands */
    float     state_t, state_len;
    float     goal[3];
    int       goal_loot, goal_site;
    float     prog_x, prog_z, prog_t, stuck_t, side_t, side_dir;
    uint8_t   escalate;          /* stuck: 1 side-step done, 2 new goal wanted, 3 teleport wanted */
    float     prog_best;         /* closest to the current target at the last progress check */
    uint16_t  path[NAV_PATH_MAX];
    uint8_t   path_len, path_i;  /* ROAM: road route, then the goal */
    float     dead_t;
    Health    health;
    Inventory inv;
    AnimState anim;
} Bot;

typedef struct Bots {
    Bot       b[BOT_MAX];
    int       n;
    uint32_t  rng;
    uint32_t  frame;
    uint8_t   claimed[GAME_MAX_LOOT];   /* 1 + bot index of the bot going for the item */
    Nav       nav;
    int       teleports, stuck_events;
    uint8_t   hold;              /* dev: bots stand still (render gate) */
} Bots;

void bots_new_match(Bots *bs, const World *w, uint32_t seed);
/* One sim step. player: the player's feet (stuck teleports only happen far from it). */
void bots_step(Bots *bs, GameState *g, const World *w, float match_t, float dt, const float player[3]);
/* Alive bots (waiting to land included). */
int  bots_alive(const Bots *bs);
/* Damage from the player: drops the bot's gear on death. Returns 1 if it died. */
int  bots_hit(Bots *bs, int i, GameState *g, float dmg, int zone);

#endif /* SR_BOTS_H */
