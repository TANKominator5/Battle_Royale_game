/*
 * Survive Royale - player settings (M28), kept in the app's private data
 * folder (settings.bin, 13 bytes since M30; no permission needed). A missing or bad
 * file means the defaults.
 */
#ifndef SR_SETTINGS_H
#define SR_SETTINGS_H

#include <stdint.h>

typedef struct Settings {
    uint8_t auto_q;     /* adaptive quality on */
    uint8_t half;       /* FPS cap: 0 = 57, 1 = 28 (locked half rate), 2 = uncapped (swap interval 0, user) */
    uint8_t res;        /* RES ladder index (SET_RES_FIRST..RES_LADDER_COUNT-1) */
    uint8_t dist;       /* view distance index (VIEW_DIST_OPTIONS) */
    uint8_t sens;       /* look sensitivity index (LOOK_SENS_OPTIONS) */
    uint8_t show_fps;   /* small FPS counter */
    uint8_t sound;      /* M30: sound volume index (SOUND_VOL_OPTIONS) */
} Settings;

void settings_default(Settings *s);
/* Returns 1 if a valid file was read (else the defaults are set). */
int  settings_load(Settings *s, const char *dir);
int  settings_save(const Settings *s, const char *dir);

#endif /* SR_SETTINGS_H */
