/*
 * Survive Royale - every tunable lives here (PLAN.md section 2.6).
 * M0 holds only identity/build settings; later milestones add their groups
 * (display, pacing, quality, memory, world, camera, player, drop, match, AI,
 * controls) to this one file. Never scatter magic numbers elsewhere.
 */
#ifndef SR_CONFIG_H
#define SR_CONFIG_H

/* ---- Identity ---------------------------------------------------------- */
#define GAME_NAME     "Survive Royale"
#define GAME_VERSION  "0.0.1-m0"
#define LOG_TAG       "SurviveRoyale"

/* ---- Build ------------------------------------------------------------- */
#ifndef SR_RELEASE
#define SR_RELEASE 0              /* set by jni/Android.mk */
#endif
#if SR_RELEASE
#define BUILD_TYPE_STR "release"
#else
#define BUILD_TYPE_STR "dev"
#endif

#endif /* SR_CONFIG_H */
