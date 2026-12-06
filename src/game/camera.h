/*
 * Survive Royale - third-person camera (PLAN.md 5.4, signature element 1).
 * The only gameplay camera (user decision M9): pivot at head height behind
 * the player with a right-shoulder offset; ADS pulls it in and narrows the
 * FOV. A terrain collision march pulls the camera in front of slopes so the
 * view never ends up inside a hill. Buildings/trees join the collision in M12.
 */
#ifndef SR_CAMERA_H
#define SR_CAMERA_H

#include "game/game.h"
#include "world/map.h"

typedef struct CameraView {
    float pos[3];
    float yaw_deg, pitch_deg, fov_deg;
    float pulled;                  /* 0 = at the desired distance, 1 = fully pulled in */
} CameraView;

void camera_third_person(CameraView *c, const World *w, const float target_feet[3],
                         float yaw_deg, float pitch_deg, int ads);
/* Window vault (after M31): call after camera_third_person while the player vaults. The
 * camera closes in behind the head and follows it through the opening (past the window's
 * own pane, never through a wall), easing in from and out to the normal camera. */
void camera_vault(CameraView *c, const World *w, const Player *p, const float feet[3], float pitch_deg);

#endif /* SR_CAMERA_H */
