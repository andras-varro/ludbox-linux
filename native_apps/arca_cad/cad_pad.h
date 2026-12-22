/* cad_pad.h: the pad Ctrl+Alt+Del gesture, Select+Start held 2 s.  Pure: no I/O, no clock of its own. */
#ifndef CAD_PAD_H
#define CAD_PAD_H

#include <stdbool.h>
#include <stdint.h>

#define CADPAD_HOLD_MS 2000

typedef struct { bool on, fired, armed; uint32_t t0; } CadPad;

/* need_release: the chord may already be down (it is, when the screen opens on it, and when a listener starts
 * with a pad held), so it counts only after it has been seen released once. */
void cadpad_init(CadPad *p, bool need_release);
/* chord = Select and Start both down now.  True exactly once per hold, when CADPAD_HOLD_MS is reached; a release
 * starts the next hold from zero, and a repeated report of the same state changes nothing. */
bool cadpad_update(CadPad *p, bool chord, uint32_t now);
/* Milliseconds until the hold fires, or -1 when none is running (poll may then block forever). */
int cadpad_timeout(const CadPad *p, uint32_t now);
/* True while a fired hold has not been released yet (a listener then re-reads the buttons, because a grab by
 * the screen it opened hides the release). */
bool cadpad_wait_release(const CadPad *p);
#endif
