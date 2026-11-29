/* Survive Royale - third-person camera (see camera.h). */
#include "game/camera.h"

#include <math.h>

#include "config.h"
#include "world/collide.h"

#define COLLIDE_STEPS 12

void camera_third_person(CameraView *c, const World *w, const float t[3], float yaw_deg, float pitch_deg, int ads)
{
    const float y = yaw_deg * 3.14159265f / 180.0f, p = pitch_deg * 3.14159265f / 180.0f;
    const float fx = sinf(y) * cosf(p), fy = sinf(p), fz = -cosf(y) * cosf(p);
    const float rx = cosf(y), rz = sinf(y);
    const float back = ads ? CAM_ADS_BACK_M : CAM_BACK_M, side = ads ? CAM_ADS_RIGHT_M : CAM_RIGHT_M;

    const float pivot[3] = { t[0], t[1] + CAM_PIVOT_Y, t[2] };
    float want[3] = { pivot[0] - fx * back + rx * side,
                      pivot[1] - fy * back + CAM_UP_M,
                      pivot[2] - fz * back + rz * side };
    /* Looking up puts the camera below the pivot: keep the full distance and
     * skim the ground instead of pulling into the player's back. */
    float floor_y = world_height(w, want[0], want[2]);
    if (floor_y < MAP_SEA_LEVEL_M) floor_y = MAP_SEA_LEVEL_M;      /* never below the water surface */
    floor_y += CAM_GROUND_PAD_M;
    if (want[1] < floor_y) want[1] = floor_y;

    /* March pivot -> desired position (hills in between); stop one step before the terrain. */
    float ok = 1.0f;
    for (int i = 1; i <= COLLIDE_STEPS; ++i) {
        const float k = (float)i / COLLIDE_STEPS;
        const float px = pivot[0] + (want[0] - pivot[0]) * k;
        const float py = pivot[1] + (want[1] - pivot[1]) * k;
        const float pz = pivot[2] + (want[2] - pivot[2]) * k;
        if (py < world_height(w, px, pz) + CAM_GROUND_PAD_M) { ok = (float)(i - 1) / COLLIDE_STEPS; break; }
    }
    if (ok < 0.15f) ok = 0.15f;
    for (int k = 0; k < 3; ++k) c->pos[k] = pivot[k] + (want[k] - pivot[k]) * ok;
    /* Walls / buildings (CAMERA colliders; thin trunks do not pull the camera in). */
    {
        const float dx = c->pos[0] - pivot[0], dy = c->pos[1] - pivot[1], dz = c->pos[2] - pivot[2];
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (len > 0.01f) {
            const float dir[3] = { dx / len, dy / len, dz / len };
            RayHit hit;
            if (world_raycast(w, pivot, dir, len, MAP_COLL_CAMERA, 0, &hit)) {
                float tw = hit.t - CAM_WALL_PAD_M;
                if (tw < 0.3f) tw = 0.3f;
                for (int k = 0; k < 3; ++k) c->pos[k] = pivot[k] + dir[k] * tw;
                ok = tw / (back > 0.01f ? back : 1.0f);
            }
        }
    }
    float ground = world_height(w, c->pos[0], c->pos[2]);
    if (ground < MAP_SEA_LEVEL_M) ground = MAP_SEA_LEVEL_M;
    ground += CAM_GROUND_PAD_M;
    if (c->pos[1] < ground) c->pos[1] = ground;

    c->yaw_deg = yaw_deg;
    c->pitch_deg = pitch_deg;
    c->fov_deg = ads ? CAM_ADS_FOV_DEG : VIEW_FOV_DEG;
    c->pulled = 1.0f - ok;
}
