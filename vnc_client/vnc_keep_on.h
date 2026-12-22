#ifndef VNC_KEEP_ON_H
#define VNC_KEEP_ON_H

/* "Keep screen on" for the VNC app, as pure decisions: how the config value is read, and when the
 * blanker must be told.  Header-only so a host test reaches it without a framebuffer or a device.
 *
 * Default off = the app never touches the blanker, so blanking and the lock behave as in every
 * other app.  On = the app disables blanking for the session (the behaviour before this setting).
 * The blanker is only called when the wanted state changes, so the default never calls it at all. */

#include <stdbool.h>
#include <string.h>
#include "config.h"

/* The config value: 1 for "on", 0 for "off", -1 for anything else (the caller keeps its value). */
static inline int vnc_keep_on_parse(const char *val) {
    if (strcmp(val, "on") == 0) return 1;
    if (strcmp(val, "off") == 0) return 0;
    return -1;
}

/* What to do with the blanker: nothing, hw_blank_set_enabled(false) to keep the panel lit, or
 * hw_blank_set_enabled(true) to hand blanking back after a switch from on to off. */
#define VNC_KEEP_NONE     0
#define VNC_KEEP_DISABLE  1
#define VNC_KEEP_ENABLE   2

static inline int vnc_keep_on_step(bool wanted, bool applied) {
    if (wanted == applied) return VNC_KEEP_NONE;
    return wanted ? VNC_KEEP_DISABLE : VNC_KEEP_ENABLE;
}

#endif
