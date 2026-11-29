/*
 * Survive Royale - frame rendering. M1-M3 test scene: clears for sky/grass
 * (horizon follows camera pitch), then quads in the shared UI batch for the
 * "trees" (follow camera yaw), the joystick marker and the pacing bar.
 * Everything visible after the clears goes through one batch flush.
 */
#ifndef SR_RENDER_FRAME_H
#define SR_RENDER_FRAME_H

#include <stdint.h>

#include "game/game.h"
#include "platform/gl_info.h"
#include "ui/batch.h"

/* Clears + pushes scene quads into `b` (no flush). */
void render_frame(const GameState *g, float alpha, int32_t w, int32_t h, Batch *b);

/* Tell the tile-based GPU not to write depth/stencil back to memory. */
void render_end_frame(const GlCaps *caps);

#endif /* SR_RENDER_FRAME_H */
