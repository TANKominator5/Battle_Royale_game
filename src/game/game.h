/*
 * Survive Royale - game state.
 * M1-M3 test scene: a pacing bar (smoothness), a marker moved by the
 * joystick (fixed 60 Hz steps, interpolated) and a camera turned by look
 * drags (applied per rendered frame for low latency).
 */
#ifndef SR_GAME_H
#define SR_GAME_H

#include <stdint.h>

/* Per-step input snapshot. Edge flags are latched until a sim step uses them. */
typedef struct GameInput {
    float    move_x, move_y;       /* -1..1 (stick) */
    uint8_t  fire_held;
    uint8_t  jump_pressed;         /* latched edge */
} GameInput;

typedef struct GameState {
    float    bar_x, bar_x_prev;    /* 0..1 of screen width (left edge) */
    float    bar_dir;
    float    px, py, px_prev, py_prev;   /* marker, reference units */
    float    yaw_deg, pitch_deg;   /* camera */
    float    jump_t;               /* seconds left of the jump flash */
    uint8_t  firing;
    uint32_t ticks;
} GameState;

void game_reset(GameState *g);
void game_step(GameState *g, float dt_s, const GameInput *in);
void game_apply_look(GameState *g, float dx_ref, float dy_ref);

#endif /* SR_GAME_H */
