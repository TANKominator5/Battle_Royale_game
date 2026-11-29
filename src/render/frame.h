/*
 * Survive Royale - frame rendering. M1: clears only (no shaders yet):
 * full clear (tile-friendly), scissored grass band, scissored pacing bar.
 */
#ifndef SR_RENDER_FRAME_H
#define SR_RENDER_FRAME_H

#include <stdint.h>

#include "game/game.h"
#include "platform/gl_info.h"

/* Dev-mode status squares (top-left), until M2 brings text:
 *   white squares = resolution level (5 = native 854x480 ... 1 = 427x240, 0 = custom)
 *   one square    = pacing (green = full rate, orange = locked half rate)
 *   red squares   = simulated CPU load level (0, 1 = 10 ms, 2 = 20 ms) */
typedef struct DevIndicators {
    int enabled;
    int res_level;
    int pace_half;
    int load_level;
} DevIndicators;

void render_frame(const GameState *g, float alpha, int32_t w, int32_t h,
                  const DevIndicators *dev);

/* Tell the tile-based GPU not to write depth/stencil back to memory. */
void render_end_frame(const GlCaps *caps);

#endif /* SR_RENDER_FRAME_H */
