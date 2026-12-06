/*
 * Survive Royale - iron sights (user after M22: "make these better, each
 * unique"). Every gun has its own sight picture drawn as shaded vector art
 * in the UI batch (gradient quads, the ui.bin lens mask for round apertures):
 * the rear sight close to the eye at the bottom, the front sight far away
 * with its tip on the aim point (screen centre). Own designs.
 * Reference units (854 x 480); no allocation.
 */
#ifndef SR_SIGHTS_H
#define SR_SIGHTS_H

#include "ui/batch.h"

/* weapon: 0..ITEM_WEAPON_COUNT-1 (weapon_shapes order); kick: recoil punch in
 * degrees (the sight jumps a little). */
void sight_iron_draw(Batch *b, float kx, float ky, int weapon, float kick);

#endif /* SR_SIGHTS_H */
