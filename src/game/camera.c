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
    /* Walls / buildings (CAMERA colliders; thin trunks do not pull the camera in).
     * 1) A wall close on the right shrinks the shoulder offset (otherwise the
     *    camera would sit inside a side wall and see through it).
     * 2) From that shoulder point, cast back to the camera and stop in front of
     *    the first wall, floor or roof. */
    {
        RayHit hit;
        float side_eff = side;
        const float rdir[3] = { rx, 0.0f, rz };
        if (side > 0.0f && world_raycast(w, pivot, rdir, side + CAM_WALL_PAD_M, MAP_COLL_CAMERA, 0, &hit)) {
            side_eff = hit.t - CAM_WALL_PAD_M;
            if (side_eff < 0.0f) side_eff = 0.0f;
        }
        const float sh[3] = { pivot[0] + rx * side_eff, pivot[1], pivot[2] + rz * side_eff };
        const float tgt[3] = { c->pos[0] - rx * (side - side_eff) * ok, c->pos[1], c->pos[2] - rz * (side - side_eff) * ok };
        const float dx = tgt[0] - sh[0], dy = tgt[1] - sh[1], dz = tgt[2] - sh[2];
        const float len = sqrtf(dx * dx + dy * dy + dz * dz);
        for (int k = 0; k < 3; ++k) c->pos[k] = tgt[k];
        if (len > 0.01f) {
            const float dir[3] = { dx / len, dy / len, dz / len };
            if (world_raycast(w, sh, dir, len, MAP_COLL_CAMERA, 0, &hit)) {
                float tw = hit.t - CAM_WALL_PAD_M;
                if (tw < 0.15f) tw = 0.15f;
                for (int k = 0; k < 3; ++k) c->pos[k] = sh[k] + dir[k] * tw;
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

/* ---- Window vault (after M31) ------------------------------------------------ */

static float smooth_range(float a, float b, float v)
{
    float t = (v - a) / (b - a);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

void camera_vault(CameraView *c, const World *w, const Player *p, const float feet[3], float pitch_deg)
{
    const float u = player_vault_u(p);
    if (!p->vaulting || p->vault_pane < 0 || (uint32_t)p->vault_pane >= w->ncolliders) return;
    const Collider *pane = &w->colliders[p->vault_pane];
    const float nx = p->vault_nx, nz = p->vault_nz, lx = -nz, lz = nx;
    const float pcx = 0.5f * (pane->x0 + pane->x1), pcz = 0.5f * (pane->z0 + pane->z1);
    const float half_t = 0.5f * (fabsf(nx) > 0.5f ? pane->x1 - pane->x0 : pane->z1 - pane->z0);
    const float half_w = 0.5f * (fabsf(nx) > 0.5f ? pane->z1 - pane->z0 : pane->x1 - pane->x0);
    /* Pivot at the head, eased into the opening's height band while near the wall. */
    float piv[3] = { feet[0], feet[1] + CAM_PIVOT_Y, feet[2] };
    const float lo = p->vault_sill + VAULT_CAM_PAD_M, hi = p->vault_top - VAULT_CAM_PAD_M;
    const float band = smooth_range(0.0f, 0.3f, u) * (1.0f - smooth_range(0.85f, 1.0f, u));
    const float cl = piv[1] < lo ? lo : (piv[1] > hi ? hi : piv[1]);
    piv[1] += (cl - piv[1]) * band;
    /* Behind the head along the climb, closing in so the camera follows through the opening. */
    const float d = CAM_BACK_M + (VAULT_CAM_NEAR_M - CAM_BACK_M) * smooth_range(0.1f, 0.75f, u), k = d / CAM_BACK_M;
    const float pc = cosf(pitch_deg * 0.017453293f), ps = sinf(pitch_deg * 0.017453293f);
    float cam[3] = { piv[0] - nx * d * pc, piv[1] - ps * d + CAM_UP_M * k, piv[2] - nz * d * pc };
    /* Near the wall the camera eases into the middle of the opening (clear of the near plane). */
    const float al = fabsf((cam[0] - pcx) * nx + (cam[2] - pcz) * nz);
    const float kin = 1.0f - smooth_range(half_t + 0.1f, half_t + 0.6f, al);
    if (kin > 0.0f) {
        float ylo = p->vault_sill + VAULT_CAM_PAD_M, yhi = p->vault_top - VAULT_CAM_PAD_M;
        if (ylo > yhi) ylo = yhi = 0.5f * (p->vault_sill + p->vault_top);
        const float yc = cam[1] < ylo ? ylo : (cam[1] > yhi ? yhi : cam[1]);
        cam[1] += (yc - cam[1]) * kin;
        const float lat = (cam[0] - pcx) * lx + (cam[2] - pcz) * lz;
        const float lm = half_w - VAULT_CAM_PAD_M > 0.0f ? half_w - VAULT_CAM_PAD_M : 0.0f;
        const float lc = lat < -lm ? -lm : (lat > lm ? lm : lat);
        cam[0] += lx * (lc - lat) * kin;
        cam[2] += lz * (lc - lat) * kin;
    }
    /* Never through a wall: cast pivot -> camera past the window's own pane. */
    {
        float o[3] = { piv[0], piv[1], piv[2] }, dir[3] = { cam[0] - piv[0], cam[1] - piv[1], cam[2] - piv[2] };
        const float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len > 0.01f) {
            for (int k3 = 0; k3 < 3; ++k3) dir[k3] /= len;
            float done = 0.0f;
            for (int it = 0; it < 3; ++it) {
                RayHit hit;
                if (!world_raycast(w, o, dir, len - done, MAP_COLL_CAMERA, 0, &hit)) break;
                if (hit.kind == RAY_HIT_COLLIDER && hit.collider == p->vault_pane) {   /* through the window */
                    done += hit.t + 0.02f;
                    for (int k3 = 0; k3 < 3; ++k3) o[k3] = piv[k3] + dir[k3] * done;
                    if (done >= len) break;
                    continue;
                }
                float tw = done + hit.t - CAM_WALL_PAD_M;
                if (tw < 0.15f) tw = 0.15f;
                for (int k3 = 0; k3 < 3; ++k3) cam[k3] = piv[k3] + dir[k3] * tw;
                break;
            }
        }
    }
    /* Ease in from and back out to the normal camera (both on the same side of the wall then). */
    const float e = (1.0f - smooth_range(0.0f, 0.15f, u)) + smooth_range(0.85f, 1.0f, u);
    for (int k3 = 0; k3 < 3; ++k3) c->pos[k3] = cam[k3] + (c->pos[k3] - cam[k3]) * e;
    c->pulled = 1.0f - d / CAM_BACK_M;
}
