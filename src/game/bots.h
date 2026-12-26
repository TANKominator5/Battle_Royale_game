/*
 * Survive Royale - bots (M24 + M25, PLAN.md 7.3).
 *   LAND:   at a random time in [5, 60] s after PLAY on one of 20 of the 40
 *           baked landing points.
 *   LOOT:   nearest unclaimed ground-floor loot within 80 m (door waypoint
 *           first, closed doors opened) -> ROAM after 45-90 s or 4 pickups.
 *   ROAM:   to another site, along the roads for long trips.
 *   INVESTIGATE (M25): a shot heard within 120 m or damage taken: go to the
 *           point, look round for 5 s.
 *   ATTACK: a visible enemy (player or bot) and a gun with ammo: turn, react
 *           after 0.5-0.9 s, stop-and-shoot bursts (3-6 auto, 1-3 semi),
 *           strafe between bursts, close in beyond the gun's range; accuracy
 *           = the gun's spread x 2.5 (x 1.5 moving), damage x 0.7; reloads.
 *   CHASE:  the enemy went out of sight: go to where it was last seen (10 s).
 *   FLEE:   HP < 30% with an enemy about: break away, heal out of sight.
 * Perception at decision time: <= 150 m, 110 deg cone (all round when close
 * or just hit), one line-of-sight ray; at most 2 rays per decision.
 * Movement: the player's physics, seek + 2 feelers, stuck escalation.
 * Decisions 10 Hz within 200 m of the player, 2 Hz beyond; physics every
 * step near the player, every other step (double dt) beyond (M26 AI LOD).
 * M26 (PLAN 7.3-7.4):
 *   hints: every 60 +- 10 s (30 s with <= 3 bots left) K = 2 + t/120 armed
 *          bots get the player's position +- 30-60 m and investigate;
 *   far duels: bots that meet > 200 m from the player settle it in an
 *          abstract 3-8 s duel weighted by HP, armour and gun; the winner
 *          always lives (bots never wipe each other out);
 *   HUNT: the last bot gets the player's exact position every 3 s, walks
 *          straight in, never flees, heals only out of sight; if it has no
 *          usable gun after 30 s of looting it picks one up (fallback).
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

#define BOT_MAX     20
#define BOT_PLAYER  100          /* target id of the player */
#define BOT_SHOTS   16           /* shot events kept for the effects */

enum { BS_WAIT = 0, BS_LOOT, BS_ROAM, BS_DEAD, BS_GONE, BS_INVEST, BS_CHASE, BS_ATTACK, BS_FLEE };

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
    /* combat (M25) */
    int       target;            /* BOT_PLAYER, a bot index, or -1 */
    uint8_t   sees;              /* the target was visible at the last decision */
    uint8_t   burst_left;
    uint8_t   scanning;          /* INVESTIGATE / CHASE: arrived, looking round */
    float     last_seen[3], seen_age;
    float     react_t, shot_cd, pause_t, reload_t;
    float     strafe_dir, hurt_t;
    float     alert[3];          /* where a shot or a hit came from */
    int       duel_with;         /* M26 far duel: the other bot, -1 none */
    float     duel_t;            /* seconds until the duel is decided */
    Health    health;
    Inventory inv;
    AnimState anim;
} Bot;

typedef struct BotShot { float from[3], to[3], normal[3]; uint8_t hit, surface, weapon, first; } BotShot;   /* weapon: index 0..10; first: the trigger pull (M30 sound) */

/* What the bots need to know about the player (and may change: damage). */
typedef struct BotCtx {
    float      player[3];
    int        player_alive;     /* on the ground and alive: a target */
    float      player_crouch;
    Health    *player_health;
    Inventory *player_inv;
    int        god;              /* dev: the player takes no damage */
    int64_t  (*clock_ns)(void);  /* M31 profiling: thread CPU clock, NULL = not timed */
} BotCtx;

typedef struct Bots {
    Bot       b[BOT_MAX];
    int       n;
    uint32_t  rng;
    uint32_t  frame;
    uint8_t   claimed[GAME_MAX_LOOT];   /* 1 + bot index of the bot going for the item */
    Nav       nav;
    int       teleports, stuck_events;
    uint8_t   hold;              /* dev: bots stand still (render gate) */
    BotShot   shots[BOT_SHOTS];
    uint32_t  shot_count;        /* total; the last BOT_SHOTS are in shots[] */
    int       kills_by_player, kills_by_bots, player_killed_by;
    int       rays;              /* line-of-sight rays (stats) */
    int64_t   perc_ns;           /* M31: perception CPU (when BotCtx.clock_ns is set), cumulative */
    /* M26 */
    float     next_hint;         /* match time of the next hint */
    int       hunt;              /* index of the bot hunting the player (one at a time, user after milestone 3), -1 none */
    float     next_hunt;         /* match time the next hunter may be sent */
    float     hunt_t, hunt_loot_t;
    int       hints_sent, duels_done, hunt_guns;
} Bots;

static inline int bot_active(const Bot *b)
{
    return b->state == BS_LOOT || b->state == BS_ROAM || b->state == BS_INVEST || b->state == BS_CHASE ||
           b->state == BS_ATTACK || b->state == BS_FLEE;
}

void bots_new_match(Bots *bs, const World *w, uint32_t seed);
/* One sim step. */
void bots_step(Bots *bs, GameState *g, const World *w, float match_t, float dt, const BotCtx *ctx);
/* Alive bots (waiting to land included). */
int  bots_alive(const Bots *bs);
/* Damage to bot i from attacker (BOT_PLAYER or a bot index) standing at from.
 * Drops the bot's gear on death. Returns 1 if it died. */
int  bots_hit(Bots *bs, int i, GameState *g, float dmg, int zone, int attacker, const float from[3]);
/* A gunshot at pos: bots within BOT_HEAR_M that are not fighting go and look. */
void bots_noise(Bots *bs, const float pos[3], int source);

#endif /* SR_BOTS_H */
