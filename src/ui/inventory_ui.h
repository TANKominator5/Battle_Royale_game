/*
 * Survive Royale - inventory panel (M19, PLAN.md section 8). Opened with BAG;
 * the game does not pause. Panel (180, 60, 494 x 300) in reference units:
 * a header (title, load / capacity, close) and a 3 x 4 grid of 64-unit-tall
 * cells, one per weapon / worn item / backpack stack, each with a 64 x 64
 * DROP button. Every target is >= 64 reference units (except the header
 * close, which BAG also does). Layout is shared by drawing and hit testing.
 */
#ifndef SR_INVENTORY_UI_H
#define SR_INVENTORY_UI_H

#include "game/inventory.h"
#include "ui/batch.h"

#define INVUI_X  180.0f
#define INVUI_Y  60.0f
#define INVUI_W  494.0f
#define INVUI_H  300.0f
#define INVUI_MAX_ENTRIES 12

enum { INVE_WEAPON = 0, INVE_GEAR, INVE_STACK, INVE_SCOPE };   /* SCOPE: fitted on the gun in slot index */

typedef struct InvEntry {
    int kind;                 /* INVE_* */
    int index;                /* weapon slot 0/1, gear kind IK_*, or the stacked item */
    int item, count;
    int can_drop;
} InvEntry;

enum { INVUI_NONE = 0, INVUI_DROP, INVUI_CLOSE, INVUI_INSIDE, INVUI_FIT, INVUI_DETACH };

void invui_draw(Batch *b, int32_t w, int32_t h, const Inventory *v);

/* Tap at reference (x, y): INVUI_DROP (*e filled), INVUI_CLOSE, INVUI_INSIDE
 * (on the panel, nothing to do) or INVUI_NONE (outside). */
int  invui_hit(const Inventory *v, float x, float y, InvEntry *e);

#endif /* SR_INVENTORY_UI_H */
