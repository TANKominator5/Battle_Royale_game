/*
 * Survive Royale - the helicopter ride (M20, PLAN.md 7.4 timer / section 8).
 * One baked flight path per match (picked from the match seed); the
 * helicopter flies it at FLIGHT_SPEED_MPS. The player jumps with JUMP, or is
 * ejected automatically when the helicopter is about to leave the island
 * (FLIGHT_EJECT_MARGIN_M before the last land) or after FLIGHT_MAX_S.
 */
#ifndef SR_FLIGHT_H
#define SR_FLIGHT_H

#include <stdint.h>

#include "world/map.h"

enum { MATCH_MENU = 0, MATCH_FLIGHT, MATCH_DROP, MATCH_GROUND, MATCH_DEAD, MATCH_OVER };

typedef struct Flight {
    int   path;                 /* index into World.flight */
    float x0, z0, dx, dz;       /* start, unit direction */
    float len, alt;
    float s, s_prev;            /* distance flown, m (now / last step, for interpolation) */
    float eject_s;              /* auto-eject at this distance */
    float yaw_deg;              /* heading (game yaw convention) */
    float rotor_deg, tail_deg;  /* blade angles for the model */
} Flight;

void flight_start(Flight *f, const World *w, uint32_t seed);
/* Advances the helicopter; returns 1 when the player must be ejected. */
int  flight_step(Flight *f, float dt);
void flight_pos(const Flight *f, float alpha, float out[3]);   /* skids, world metres, between steps */
float flight_time_left(const Flight *f);          /* seconds until the auto-eject */

#endif /* SR_FLIGHT_H */
