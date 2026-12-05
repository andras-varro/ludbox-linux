/* vid_plan_test.c — vid_plan(): the surface and the pixel unit per board and picture size. */
#include <stdio.h>
#include "vid_plan.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    VidPlan p;
    p = vid_plan(400, 240, 1, 1, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "RW20 400x240 doubled");
    p = vid_plan(1280, 720, 1, 1, false); CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 never changes the surface, whatever the size");
    p = vid_plan(400, 240, 1, 1, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "Pi small picture stays doubled");
    p = vid_plan(320, 180, 1, 1, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "Pi smaller picture stays doubled");
    p = vid_plan(1280, 720, 1, 1, true);  CHECK(p.fb_w == 1280 && p.fb_h == 720 && p.unit == 1, "Pi 1280x720 one-to-one on its own size");
    p = vid_plan(640, 360, 1, 1, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "Pi 640x360 one-to-one on 800x480");
    p = vid_plan(1279, 719, 1, 1, true);  CHECK(p.fb_w == 1278 && p.fb_h == 718 && p.unit == 1, "Pi odd size rounds to even");
    p = vid_plan(1280, 536, 1, 1, true);  CHECK(p.fb_w == 1280 && p.fb_h == 536 && p.unit == 1, "Pi wide film keeps its own height");
    p = vid_plan(720, 480, 1, 1, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "Pi 720x480 is not enlarged past 800x480");
    /* the RW20 (!is_pi): a picture wider than 400 or taller than 240 is drawn one-to-one on the 800x480 panel */
    p = vid_plan(800, 450, 1, 1, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 800x450 one-to-one on 800x480");
    p = vid_plan(800, 480, 1, 1, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 800x480 one-to-one on 800x480");
    p = vid_plan(400, 224, 1, 1, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "RW20 400x224 stays doubled");
    p = vid_plan(401, 200, 1, 1, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 401x200 one-to-one (wider than 400)");
    /* anamorphic: 720x576 with 64:45 pixels is 1024x576 on screen (16:9), not 720 wide in an 800x576 (about 4:3) surface */
    p = vid_plan(720, 576, 64, 45, true); CHECK(p.fb_w == 1024 && p.fb_h == 576 && p.unit == 1 && p.disp_w == 1024, "Pi 720x576 SAR 64:45 -> 1024x576 surface, got %dx%d", p.fb_w, p.fb_h);
    CHECK(p.fb_w * 9 == p.fb_h * 16, "the surface is 16:9");
    p = vid_plan(720, 480, 32, 27, true); CHECK(p.fb_w == 852 && p.fb_h == 480, "Pi 720x480 SAR 32:27 -> 852x480, got %dx%d", p.fb_w, p.fb_h);
    p = vid_plan(1920, 1080, 1, 1, true); CHECK(p.fb_w == 1920 && p.fb_h == 1080 && p.disp_w == 1920, "square pixels unchanged");
    p = vid_plan(1440, 1080, 4, 3, true); CHECK(p.fb_w == 1920 && p.fb_h == 1080, "1440x1080 SAR 4:3 -> 1920x1080");
    p = vid_plan(720, 576, 0, 0, true);   CHECK(p.fb_w == 800 && p.fb_h == 576 && p.disp_w == 720, "no SAR means square");
    CHECK(vid_display_w(720, 64, 45) == 1024, "display width 1024");
    CHECK(vid_display_w(720, 1, 0) == 720, "bad SAR is square");
    printf("vid_plan_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
