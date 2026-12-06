/*
 * Survive Royale - fog distances for this frame (M20). On the ground they are
 * FOG_START_M / FOG_END_M; in the helicopter the fog moves out so the island
 * below is not washed out. Set once per frame by the app before drawing.
 */
#ifndef SR_FOG_H
#define SR_FOG_H

typedef struct FogParams { float start, end; } FogParams;
extern FogParams g_fog;

#endif /* SR_FOG_H */
