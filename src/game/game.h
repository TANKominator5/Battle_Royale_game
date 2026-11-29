/*
 * Survive Royale - game state. M1: only a pacing test object (a bar that
 * sweeps across the screen at constant speed, rendered interpolated), so
 * judder from missed vsyncs or uneven sim steps is visible on the phone.
 */
#ifndef SR_GAME_H
#define SR_GAME_H

#include <stdint.h>

typedef struct GameState {
    float    bar_x, bar_x_prev;   /* 0..1 of screen width (left edge) */
    float    bar_dir;             /* +1 / -1 */
    uint32_t ticks;
} GameState;

void game_reset(GameState *g);
void game_step(GameState *g, float dt_s);

#endif /* SR_GAME_H */
