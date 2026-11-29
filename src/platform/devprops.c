/* Survive Royale - dev property overrides (see devprops.h). */
#include "platform/devprops.h"

#include <string.h>

void devprop_init(DevProp *p, const char *key)
{
    p->key = key;
    p->last[0] = '\0';
}

int devprop_changed(DevProp *p, char out[PROP_VALUE_MAX])
{
    out[0] = '\0';
    __system_property_get(p->key, out);
    if (strcmp(out, p->last) == 0) return 0;
    memcpy(p->last, out, PROP_VALUE_MAX);
    return 1;
}
