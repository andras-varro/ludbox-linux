/* Retro "ADD": pick a file or folder on the device, say which system it belongs to, copy it into that system's
 * library folder (AddSys.roms).  One screen flow: browser -> system choice -> password (once per call) ->
 * duplicate check -> copy or unpack with a progress dialog.  Touch, mouse, pad and keyboard all work.
 * Returns the number of items added (the caller rescans), or -1 when the password prompt was cancelled. */
#ifndef RETRO_ADD_H
#define RETRO_ADD_H
#include <stddef.h>
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "add_logic.h"

int retro_add_run(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, Pointer *ptr,
                  const AddSys *sys, int nsys, int preselect_sys, char *msg, size_t msgn);
#endif
