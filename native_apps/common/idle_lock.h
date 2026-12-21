/* idle_lock.h — the lock screen an app shows after the panel was dark long
 * enough (lock_decide.h), and the profile-switch gate it shares with the
 * launcher.  Native apps only: framebuffer.c reaches idle_lock_run() through a
 * weak reference, so ScummVM and vnc_client, which do not link this, never lock.
 */
#ifndef ARCA_IDLE_LOCK_H
#define ARCA_IDLE_LOCK_H

#include <stdbool.h>
#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"
#include "profiles.h"
#include "lock_decide.h"

/* Does a wake after dark_ms in the dark lock?  Reads the registry and the
 * active profile's lock delay (one read per wake); false without profiles. */
bool idle_lock_due(long long dark_ms);

/* What the launcher home shows for a lock: the lock screen for a restricted active profile, else the picker
 * (lock_decide.h lock_home_view). */
LockView idle_lock_home_view(void);

/* The lock screen over the app's frozen frame (framebuffer.h fb_lock_check()).
 * Returns with the app's front and back buffers restored byte for byte and none
 * of the lock screen's input left for the app; SWITCH PROFILE ends the process. */
void idle_lock_run(Framebuffer *fb, long long dark_ms);

/* The gate for leaving the active profile `ap` (NULL: none): true to go on.  A
 * restricted profile may not hand the device to someone else on its own: the
 * parent decides (the parent PIN when one is set, else the admin password).  A
 * normal profile leaves freely. */
bool profile_switch_allowed(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                            const Profile *ap);

#endif
