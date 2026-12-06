/* Survive Royale - the helicopter ride (see flight.h). */
#include "game/flight.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "world/collide.h"

void flight_start(Flight *f, const World *w, uint32_t seed)
{
    memset(f, 0, sizeof *f);
    const int n = w->nflight > 0 ? w->nflight : 1;
    f->path = (int)(seed % (uint32_t)n);
    const MapFlight *p = &w->flight[f->path];
    float dx = p->x1 - p->x0, dz = p->z1 - p->z0;
    f->len = sqrtf(dx * dx + dz * dz);
    if (f->len < 1.0f) f->len = 1.0f;
    f->dx = dx / f->len; f->dz = dz / f->len;
    f->x0 = p->x0; f->z0 = p->z0;
    f->alt = p->alt + FLIGHT_ALT_EXTRA_M;
    f->yaw_deg = atan2f(f->dx, -f->dz) * 57.29578f;
    /* Auto-eject before the helicopter leaves the island: the last land along the path. */
    float last_land = f->len * 0.5f;
    for (float s = 0.0f; s <= f->len; s += 8.0f) {
        const float x = f->x0 + f->dx * s, z = f->z0 + f->dz * s;
        if (x < 1.0f || z < 1.0f || x > 999.0f || z > 999.0f) continue;
        if (world_height(w, x, z) > MAP_SEA_LEVEL_M + 0.5f) last_land = s;
    }
    f->eject_s = last_land - FLIGHT_EJECT_MARGIN_M;
    const float cap = FLIGHT_MAX_S * FLIGHT_SPEED_MPS;
    if (f->eject_s > cap) f->eject_s = cap;
    if (f->eject_s < 0.0f) f->eject_s = 0.0f;
}

int flight_step(Flight *f, float dt)
{
    f->s_prev = f->s;
    f->s += FLIGHT_SPEED_MPS * dt;
    f->rotor_deg += 1500.0f * dt;                  /* ~4 rev/s: reads as spinning at 57 Hz */
    f->tail_deg += 2100.0f * dt;
    if (f->rotor_deg > 360.0f) f->rotor_deg -= 360.0f;
    if (f->tail_deg > 360.0f) f->tail_deg -= 360.0f;
    return f->s >= f->eject_s;
}

void flight_pos(const Flight *f, float alpha, float out[3])
{
    float s = f->s_prev + (f->s - f->s_prev) * alpha;
    if (s > f->len) s = f->len;
    out[0] = f->x0 + f->dx * s;
    out[1] = f->alt;
    out[2] = f->z0 + f->dz * s;
}

float flight_time_left(const Flight *f)
{
    const float t = (f->eject_s - f->s) / FLIGHT_SPEED_MPS;
    return t > 0.0f ? t : 0.0f;
}
