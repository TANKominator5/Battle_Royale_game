/* Survive Royale - game state (see game.h). */
#include "game/game.h"

#include <string.h>

#include "config.h"

void game_reset(GameState *g)
{
    memset(g, 0, sizeof *g);
    g->bar_dir = 1.0f;
}

void game_step(GameState *g, float dt_s)
{
    const float max_x = 1.0f - M1_BAR_WIDTH_FRAC;
    g->bar_x_prev = g->bar_x;
    g->bar_x += g->bar_dir * M1_BAR_SPEED * dt_s;
    if (g->bar_x > max_x) { g->bar_x = 2.0f * max_x - g->bar_x; g->bar_dir = -1.0f; }
    if (g->bar_x < 0.0f)  { g->bar_x = -g->bar_x;              g->bar_dir = 1.0f; }
    g->ticks++;
}
