/*
 * Survive Royale - frame rendering. M1: clears only (no shaders yet):
 * full clear (tile-friendly), scissored grass band, scissored pacing bar.
 */
#ifndef SR_RENDER_FRAME_H
#define SR_RENDER_FRAME_H

#include <stdint.h>

#include "game/game.h"
#include "platform/gl_info.h"

void render_frame(const GameState *g, float alpha, int32_t w, int32_t h);

/* Tell the tile-based GPU not to write depth/stencil back to memory. */
void render_end_frame(const GlCaps *caps);

#endif /* SR_RENDER_FRAME_H */
