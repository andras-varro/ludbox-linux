#ifndef VNC_SETTINGS_BACK_H
#define VNC_SETTINGS_BACK_H

/* The one decision behind Back and Leave on the Settings page, header-only so a host test can
 * reach it without a framebuffer.  Back (Esc, pad B or the on-screen BACK button) does not
 * discard: edits are written quietly, and an unchanged working copy writes nothing. */

#include <stdbool.h>
#include <string.h>
#include "config.h"

static inline bool vnc_settings_back_needs_save(const VNCConfig *working, const VNCConfig *live)
{
    return memcmp(working, live, sizeof(VNCConfig)) != 0;
}

#endif
