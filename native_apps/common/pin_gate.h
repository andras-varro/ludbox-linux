/* pin_gate.h - the shared "ask for a PIN" screen with the wrong-try lockout (pin_lock.h), for the launcher and the
 * Control Panel.  Draws its own screens and messages, so it needs no page state.
 *
 * The person is offered: enter the PIN, use the admin password instead, or cancel.  A wrong PIN counts toward the
 * lockout, which is saved at once (a restart does not reset it); after PIN_LOCK_TRIES wrong tries the PIN is locked
 * for PIN_LOCK_SECONDS and the admin password stays available on the lock screen.  The admin password has its own
 * lockout inside the privileged helper; this screen adds none. */
#ifndef ARCA_PIN_GATE_H
#define ARCA_PIN_GATE_H
#include <stdbool.h>
#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"

typedef enum {
    PIN_GATE_OK,        /* the PIN or the admin password was right */
    PIN_GATE_CANCEL,    /* the person backed out */
    PIN_GATE_LOCKED,    /* the PIN is locked and the person gave up (or just locked it) */
    PIN_GATE_FAILED     /* no stored PIN, or its state could not be read */
} PinGateResult;

typedef enum { PIN_WHO_PROFILE, PIN_WHO_PARENT } PinWho;

/* profile_id is read only for PIN_WHO_PROFILE.  gm may be NULL (touch only). */
PinGateResult pin_gate_ask(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *title, PinWho who,
                           const char *profile_id);

/* The admin password on its own: masked keyboard, a CHECKING frame, then the helper's auth-check.  true only when the
 * helper accepts it; a failure shows its reason for a moment. */
bool pin_gate_admin_check(Framebuffer *fb, TouchInput *touch, GamepadManager *gm);

/* pin_gate_admin_check(), also handing back the verified password as a helper frame ("<pw>\n") in keep (keep_cap
 * bytes; emptied first, left empty on failure or when it is too small), for priv_call_fds_pw().  The caller owns
 * the secret: wipe it when done. */
bool pin_gate_admin_check_keep(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, char *keep, size_t keep_cap);

/* The wrong-PIN message's remaining tries, pure: "WRONG PIN - 3 TRIES LEFT" (one try: "1 TRY LEFT"). */
void pin_gate_wrong_text(int tries_left, char *out, unsigned cap);
#endif
