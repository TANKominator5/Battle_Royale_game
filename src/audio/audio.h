/*
 * Survive Royale - sound effects (M30, PLAN.md: optional OpenSL ES audio).
 *
 * sounds.bin (baked, mono 16-bit at SND_RATE) stays mapped from the APK. One
 * OpenSL ES buffer-queue player outputs stereo at SND_RATE; its callback
 * (the system's audio thread) mixes up to AUDIO_VOICES one-shots and
 * AUDIO_LOOPS looping channels. The game thread never touches a voice: it
 * posts commands into a lock-free single-producer ring and sets the loops'
 * targets with atomic stores; the mixer ramps every gain change (no clicks).
 * No allocation after audio_init.
 *
 * FEATURE_AUDIO 0 builds every call to nothing (and links no OpenSL ES).
 */
#ifndef SR_AUDIO_H
#define SR_AUDIO_H

#include <stdint.h>

#include "config.h"

struct AAssetManager;

enum { AUDIO_LOOP_HELI = 0, AUDIO_LOOP_WIND, AUDIO_LOOP_AMBIENT, AUDIO_LOOPS };

#if FEATURE_AUDIO

typedef struct AudioStats {
    float    mix_ms_per_frame;   /* mixer thread CPU per 17.4 ms of audio (mean since the last read) */
    float    mix_ms_max;         /* worst callback, per 17.4 ms of audio */
    int      voices_max;
    uint32_t plays, dropped, callbacks;
} AudioStats;

typedef struct Audio Audio;      /* opaque, static storage inside audio_sles.c */

Audio *audio_init(struct AAssetManager *am);            /* NULL when sound is unavailable */
void   audio_shutdown(Audio *a);
void   audio_set_active(Audio *a, int playing);         /* lifecycle: pause / resume the output */
void   audio_set_master(Audio *a, float volume);        /* 0..1 (settings) */
/* One-shot: gains 0..~2 for each ear, rate 1 = as baked. */
void   audio_play(Audio *a, int sound, float gain_l, float gain_r, float rate);
/* Looping channel: the sound, its gains and rate; gain 0 fades it out. */
void   audio_loop(Audio *a, int slot, int sound, float gain_l, float gain_r, float rate);
void   audio_stop_all(Audio *a);                        /* one-shots cut (new match) */
void   audio_stats(Audio *a, AudioStats *out);          /* reads and resets the means */

#else

typedef struct Audio Audio;
static inline Audio *audio_init(struct AAssetManager *am) { (void)am; return 0; }
static inline void   audio_shutdown(Audio *a) { (void)a; }
static inline void   audio_set_active(Audio *a, int p) { (void)a; (void)p; }
static inline void   audio_set_master(Audio *a, float v) { (void)a; (void)v; }
static inline void   audio_play(Audio *a, int s, float l, float r, float k) { (void)a; (void)s; (void)l; (void)r; (void)k; }
static inline void   audio_loop(Audio *a, int sl, int s, float l, float r, float k) { (void)a; (void)sl; (void)s; (void)l; (void)r; (void)k; }
static inline void   audio_stop_all(Audio *a) { (void)a; }

#endif /* FEATURE_AUDIO */

#endif /* SR_AUDIO_H */
