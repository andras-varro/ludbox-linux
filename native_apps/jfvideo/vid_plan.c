/* vid_plan.c — see vid_plan.h. */
#include "vid_plan.h"

VidPlan vid_plan(int video_w, int video_h, bool is_pi)
{
    VidPlan p = { 800, 480, 2 };
    if (!is_pi) {   /* the RW20 panel never changes size: a picture past 400x240 is drawn one-to-one on it */
        if (video_w > 400 || video_h > 240) p.unit = 1;
        return p;
    }
    if (video_w <= 400 && video_h <= 240) return p;
    p.unit = 1;
    if (video_w > p.fb_w) p.fb_w = video_w & ~1;
    if (video_h > p.fb_h) p.fb_h = video_h & ~1;
    return p;
}
