/* vid_plan.c — see vid_plan.h. */
#include "vid_plan.h"

int vid_display_w(int video_w, int sar_n, int sar_d)
{
    if (video_w <= 0 || sar_n <= 0 || sar_d <= 0) return video_w & ~1;
    long long w = ((long long)video_w * sar_n * 2 + sar_d) / (2LL * sar_d);   /* nearest; long is 32 bits on ARM */
    if (w > 4096) w = 4096;
    return (int)w & ~1;
}

VidPlan vid_plan(int video_w, int video_h, int sar_n, int sar_d, bool is_pi)
{
    VidPlan p = { 800, 480, 2, 0 };
    int dw = vid_display_w(video_w, sar_n, sar_d);
    p.disp_w = dw;
    if (!is_pi) {   /* the RW20 panel never changes size: a picture past 400x240 is drawn one-to-one on it */
        if (video_w > 400 || video_h > 240) p.unit = 1;
        return p;
    }
    if (video_w <= 400 && video_h <= 240) return p;
    p.unit = 1;
    if (dw > p.fb_w) p.fb_w = dw;
    if (video_h > p.fb_h) p.fb_h = video_h & ~1;
    return p;
}
