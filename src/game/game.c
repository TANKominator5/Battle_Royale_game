/* Survive Royale - game state (see game.h). */
#include "game/game.h"

#include <string.h>

#include "config.h"

void game_reset(GameState *g)
{
    memset(g, 0, sizeof *g);
    g->bar_dir = 1.0f;
    g->px = g->px_prev = DISPLAY_REF_W * 0.5f;
    g->py = g->py_prev = DISPLAY_REF_H * 0.75f;
}

void game_step(GameState *g, float dt_s, const GameInput *in)
{
    const float max_x = 1.0f - M1_BAR_WIDTH_FRAC;
    g->bar_x_prev = g->bar_x;
    g->bar_x += g->bar_dir * M1_BAR_SPEED * dt_s;
    if (g->bar_x > max_x) { g->bar_x = 2.0f * max_x - g->bar_x; g->bar_dir = -1.0f; }
    if (g->bar_x < 0.0f)  { g->bar_x = -g->bar_x;              g->bar_dir = 1.0f; }

    g->px_prev = g->px;
    g->py_prev = g->py;
    g->px += in->move_x * M3_PLAYER_SPEED * dt_s;
    g->py += in->move_y * M3_PLAYER_SPEED * dt_s;
    if (g->px < 12.0f) g->px = 12.0f;
    if (g->px > DISPLAY_REF_W - 12.0f) g->px = DISPLAY_REF_W - 12.0f;
    if (g->py < 12.0f) g->py = 12.0f;
    if (g->py > DISPLAY_REF_H - 12.0f) g->py = DISPLAY_REF_H - 12.0f;

    g->firing = in->fire_held;
    if (in->jump_pressed) g->jump_t = 0.3f;
    if (g->jump_t > 0.0f) g->jump_t -= dt_s;
    g->ticks++;
}

void game_apply_look(GameState *g, float dx_ref, float dy_ref)
{
    g->yaw_deg += dx_ref * LOOK_DEG_PER_UNIT;
    while (g->yaw_deg >= 360.0f) g->yaw_deg -= 360.0f;
    while (g->yaw_deg < 0.0f) g->yaw_deg += 360.0f;
    g->pitch_deg -= dy_ref * LOOK_DEG_PER_UNIT;          /* drag up = look up */
    if (g->pitch_deg > LOOK_PITCH_LIMIT) g->pitch_deg = LOOK_PITCH_LIMIT;
    if (g->pitch_deg < -LOOK_PITCH_LIMIT) g->pitch_deg = -LOOK_PITCH_LIMIT;
}
