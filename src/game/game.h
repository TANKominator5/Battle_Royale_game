/*
 * Survive Royale - game state.
 * M9: the player (fixed 60 Hz steps, interpolated for rendering) walking on
 * the baked terrain: camera-relative run, gravity, jump, 40 deg slope limit,
 * wading limit. The M1-M3 test objects (pacing bar, marker) remain for the
 * dev M3 scene.
 */
#ifndef SR_GAME_H
#define SR_GAME_H

#include <stdint.h>

#include "game/loot.h"
#include "world/map.h"

/* Per-step input snapshot. Edge flags are latched until a sim step uses them. */
typedef struct GameInput {
    float    move_x, move_y;       /* -1..1 (stick) */
    uint8_t  fire_held;
    uint8_t  sprint;               /* sprint lock: forward at PLAYER_SPRINT_SPEED */
    uint8_t  crouch;               /* crouched: slower (M19) */
    uint8_t  jump_pressed;         /* latched edge */
    uint8_t  healing;              /* M23: using a med - slower */
} GameInput;

typedef struct Player {
    float    x, y, z;              /* feet, metres */
    float    px, py, pz;           /* previous step (interpolation) */
    float    vy;
    uint8_t  on_ground;
    uint8_t  blocked;              /* last step refused (slope / water / edge) */
    uint8_t  vaulting;             /* climbing through a window (user after M21c) */
    float    impact;               /* M23: falling speed at the last landing (m/s), read and cleared by the caller */
    float    vault_t;
    float    vault_from[3], vault_to[3];   /* start; landing point (y = floor or ground beyond) */
    float    vault_sill, vault_top;        /* the window opening */
    float    vault_nx, vault_nz;           /* unit climb direction */
    float    vault_yaw;                    /* body facing while vaulting, degrees (0 = -Z) */
    float    vault_key[3];                 /* distance along the climb: feet over the sill, drop starts, hand hold */
    int      vault_pane;                   /* the window's pane collider (camera passes through it) */
    uint8_t  vault_long;                   /* upper floor: the vault ends falling */
} Player;

/* 1 if JUMP would vault through a window now (the button reads VAULT). */
int  player_can_vault(const Player *p, const World *w, float yaw_deg);
/* Vault progress 0..1 (0 when not vaulting). */
float player_vault_u(const Player *p);
/* Where the hands go on the sill: forward (along the climb) and up from the feet, metres. */
void  player_vault_hand(const Player *p, float out[2]);

#define DOOR_SPEED_DEG   300.0f  /* swing speed */
#define DOOR_REACH_M     1.8f    /* OPEN button appears within this distance */

typedef struct GameState {
    float    bar_x, bar_x_prev;    /* 0..1 of screen width (left edge) */
    float    bar_dir;
    float    px, py, px_prev, py_prev;   /* M3 marker, reference units */
    float    yaw_deg, pitch_deg;   /* camera */
    float    jump_t;               /* seconds left of the jump flash */
    uint8_t  firing;
    uint32_t ticks;
    Player   player;
    int      player_spawned;
    /* Doors (M13b): 0 = closed .. 90 = open; colliders switched off while not closed. */
    float    door_angle[MAP_MAX_DOORS];
    uint8_t  door_open[MAP_MAX_DOORS];
    uint8_t  coll_off[MAP_MAX_COLLIDERS];
    LootState loot;                /* items on the ground this match (M16) */
} GameState;

/* Descent (M21): freefall (stick forward glides far while looking level and dives
 * while looking down, back brakes, sideways drifts), the parachute opens by itself
 * at CHUTE_AUTO_OPEN_M above the ground and glides down. Lands on terrain or a floor. */
typedef struct Descent {
    uint8_t chute;            /* parachute out */
    float   open;             /* 0..1 canopy unfolding */
    float   vh, vs, vy;       /* forward / side / vertical speed, m/s (vy < 0 = down) */
    float   dive;             /* 0..1: looking down with the stick pushed */
    float   start_h;          /* height above the ground at the jump (altitude meter scale) */
    float   height;           /* current height above the ground */
} Descent;

void descent_start(Descent *d, const Player *p, const World *w);
/* Returns 1 on the step it lands. */
int  descent_step(Descent *d, Player *p, const World *w, const GameInput *in, float dt, float yaw_deg, float pitch_deg);

void game_reset(GameState *g);
void game_step(GameState *g, float dt_s, const GameInput *in);
void game_apply_look(GameState *g, float dx_ref, float dy_ref);

void player_spawn(Player *p, const World *w);

/* Doors: animate and switch blockers; nearest door within reach (-1 if none);
 * toggle (refused while the player stands in the doorway). */
void doors_step(GameState *g, const World *w, float dt_s);
int  door_nearest(const GameState *g, const World *w, float x, float y, float z);
int  door_toggle(GameState *g, const World *w, int door);
/* Leaf geometry at an angle: unit vector from the hinge along the leaf. */
void door_leaf_dir(const MapDoor *d, float angle_deg, float *dx, float *dz);
void player_step(Player *p, const World *w, const GameInput *in, float dt_s, float yaw_deg);

/* Dev: walks the real player_step up synthetic ramps (30 deg must climb,
 * 45 deg must block) and into synthetic water. Returns failures (0 = pass). */
int  player_selftest(void);

#endif /* SR_GAME_H */
