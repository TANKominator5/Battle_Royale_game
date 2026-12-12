/*
 * Survive Royale - death crate panel (user after milestone 3). PICK UP reads OPEN next to a crate;
 * the panel lists what is inside on the inventory panel's grid (same place and size), each cell with
 * a TAKE button, plus TAKE ALL and X in the header. Layout is shared by drawing and hit testing.
 */
#ifndef SR_CRATE_UI_H
#define SR_CRATE_UI_H

#include "game/loot.h"
#include "ui/batch.h"

#define CRATEUI_MAX 12

enum { CRATEUI_NONE = 0, CRATEUI_TAKE, CRATEUI_ALL, CRATEUI_CLOSE, CRATEUI_INSIDE };

void crateui_draw(Batch *b, int32_t w, int32_t h, const LootState *l, int crate);

/* Tap at reference (x, y): CRATEUI_TAKE (*item = the loot index), CRATEUI_ALL, CRATEUI_CLOSE,
 * CRATEUI_INSIDE (on the panel, nothing to do) or CRATEUI_NONE (outside). */
int  crateui_hit(const LootState *l, int crate, float x, float y, int *item);

#endif /* SR_CRATE_UI_H */
