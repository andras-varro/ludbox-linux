/*
 * vid_plan.h — how a decoded picture meets the surface (pure).  The RW20 keeps its 800x480 panel and draws a picture bigger
 * than 400x240 one-to-one on it (the stream is asked at 800x480, so the picture fills the panel); a small one stays doubled.
 * A Raspberry Pi 4/400 draws a picture bigger than 400x240 on a surface of the picture's own DISPLAY size and lets
 * the firmware scale it to the monitor in hardware; a small one stays doubled on 800x480.
 * The display width is the stored width times the sample aspect ratio: a 720x576 picture of 64:45 pixels is 1024 wide,
 * so a 16:9 episode fills a 16:9 surface instead of sitting in a 4:3 one.
 */
#ifndef ARCA_VID_PLAN_H
#define ARCA_VID_PLAN_H

#include <stdbool.h>

typedef struct { int fb_w, fb_h; int unit; int disp_w; } VidPlan;   /* surface size to ask for; pixels per picture pixel (1 or 2); picture width as shown */

/** The width a picture of `video_w` stored pixels is shown at with pixels of sar_n:sar_d, rounded to even; sar <= 0 means square. */
int vid_display_w(int video_w, int sar_n, int sar_d);

/** `is_pi` = board_profile() == BOARD_RPI4.  The surface is never below 800x480 and its dimensions are even. */
VidPlan vid_plan(int video_w, int video_h, int sar_n, int sar_d, bool is_pi);

#endif
