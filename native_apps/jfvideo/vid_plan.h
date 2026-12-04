/*
 * vid_plan.h — how a decoded picture meets the surface (pure).  The RW20 keeps its 800x480 panel and draws a picture bigger
 * than 400x240 one-to-one on it (the stream is asked at 800x480, so the picture fills the panel); a small one stays doubled.
 * A Raspberry Pi 4/400 draws a picture bigger than 400x240 one-to-one on a surface of the picture's own size and lets
 * the firmware scale it to the monitor in hardware; a small one stays doubled on 800x480.
 */
#ifndef ARCA_VID_PLAN_H
#define ARCA_VID_PLAN_H

#include <stdbool.h>

typedef struct { int fb_w, fb_h; int unit; } VidPlan;   /* surface size to ask for; pixels per picture pixel (1 or 2) */

/** `is_pi` = board_profile() == BOARD_RPI4.  The surface is never below 800x480 and its dimensions are even. */
VidPlan vid_plan(int video_w, int video_h, bool is_pi);

#endif
