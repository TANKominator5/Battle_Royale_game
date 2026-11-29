/*
 * Survive Royale - dev-only runtime overrides via system properties, so tests
 * can be driven over adb without touching the phone:
 *   adb shell setprop debug.sr.res  640x360   (or "native"; "" = default)
 *   adb shell setprop debug.sr.swap 0|1|2
 *   adb shell setprop debug.sr.pace full|half
 *   adb shell setprop debug.sr.load <ms of CPU busy-work per frame>
 *   adb shell setprop debug.sr.ptime 0|1     (half rate: presentation time)
 * Properties are polled about once per second; an empty value restores the
 * default. Release builds ignore them (SR_DEV_TOOLS = 0).
 */
#ifndef SR_DEVPROPS_H
#define SR_DEVPROPS_H

#include <sys/system_properties.h>

typedef struct DevProp {
    const char *key;
    char        last[PROP_VALUE_MAX];
} DevProp;

void devprop_init(DevProp *p, const char *key);

/* Reads the property; returns 1 if it differs from the last read value.
 * The current value is copied to out. */
int  devprop_changed(DevProp *p, char out[PROP_VALUE_MAX]);

#endif /* SR_DEVPROPS_H */
