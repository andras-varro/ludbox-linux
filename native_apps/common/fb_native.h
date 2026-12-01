/* fb_native.h - the display's own resolution, for apps that draw at it.
 *
 * Only a Raspberry Pi 4/400 has a display whose size is not the boot mode: the
 * firmware framebuffer (bcm2708_fb) can be re-PUT to any size at runtime and the
 * HDMI monitor shows it 1:1. The size to ask for is the monitor's preferred
 * detailed timing from its EDID, read through the firmware mailbox (/dev/vcio).
 * Every other board (the RW20's omapfb above all) never reaches the device half:
 * fb_native_probe() returns -1 before opening anything.
 *
 * Plain C types only: framebuffer.h is included from ScummVM's C++. */
#ifndef FB_NATIVE_H
#define FB_NATIVE_H

#include <stddef.h>
#include <stdint.h>
#include "board.h"

/* The mode every app starts in on a Pi (the boot mode). */
#define FB_BOOT_W 800
#define FB_BOOT_H 480

/* Largest surface drawn natively: bigger monitors are divided down by an
 * integer (3840x2160 -> 1920x1080) so the back buffer and the per-frame copy
 * stay affordable. */
#define FB_NATIVE_MAX_W 1920
#define FB_NATIVE_MAX_H 1200

/* Pure. Preferred detailed timing of a 128-byte EDID base block (offset 54).
 * Validates the 00 FF*6 00 header, the checksum and a nonzero pixel clock.
 * Returns 0 and writes *w and *h, or -1 (short buffer, bad header, bad checksum,
 * zero pixel clock, zero size) leaving them untouched. */
int edid_preferred_size(const uint8_t *edid, size_t len, int *w, int *h);

/* Pure. The surface size an app should use. Non-rpi4 boards: the boot size.
 * rpi4: the EDID size; one that exceeds FB_NATIVE_MAX_W/H is divided by the
 * smallest integer that makes both fit; a result smaller than the boot size, or
 * an EDID size <= 0, falls back to the boot size. */
void fb_native_decide(BoardId board, int boot_w, int boot_h,
                      int edid_w, int edid_h, int *out_w, int *out_h);

/* Device half: asks the firmware (/dev/vcio, GET_EDID_BLOCK 0) and runs the two
 * pure functions above with the boot size. Returns 0 and the size to draw at,
 * or -1 (not an rpi4 - nothing opened; no /dev/vcio; no valid EDID). */
int fb_native_probe(int *w, int *h);

/* Pure. Clamps a requested surface size to [FB_BOOT .. FB_NATIVE_MAX] per axis
 * and rounds each down to even (the firmware scaler and the 4:2:0 video paths
 * want even sizes; the boot size is even, so the floor survives the rounding). */
void fb_size_clamp(int *w, int *h);

#endif
