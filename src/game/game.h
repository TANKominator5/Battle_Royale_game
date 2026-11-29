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

#include "world/map.h"

/* Per-step input snapshot. Edge flags are latched until a sim step uses them. */
typedef struct GameInput {
    float    move_x, move_y;       /* -1..1 (stick) */
    uint8_t  fire_held;
    uint8_t  jump_pressed;         /* latched edge */
} GameInput;

typedef struct Player {
    float    x, y, z;              /* feet, metres */
    float    px, py, pz;           /* previous step (interpolation) */
    float    vy;
    uint8_t  on_ground;
    uint8_t  blocked;              /* last step refused (slope / water / edge) */
} Player;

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
} GameState;

void game_reset(GameState *g);
void game_step(GameState *g, float dt_s, const GameInput *in);
void game_apply_look(GameState *g, float dx_ref, float dy_ref);

void player_spawn(Player *p, const World *w);
void player_step(Player *p, const World *w, const GameInput *in, float dt_s, float yaw_deg);

/* Dev: walks the real player_step up synthetic ramps (30 deg must climb,
 * 45 deg must block) and into synthetic water. Returns failures (0 = pass). */
int  player_selftest(void);

#endif /* SR_GAME_H */
