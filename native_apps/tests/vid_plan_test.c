/* vid_plan_test.c — vid_plan(): the surface and the pixel unit per board and picture size. */
#include <stdio.h>
#include "vid_plan.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    VidPlan p;
    p = vid_plan(400, 240, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "RW20 400x240 doubled");
    p = vid_plan(1280, 720, false); CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 never changes the surface, whatever the size");
    p = vid_plan(400, 240, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "Pi small picture stays doubled");
    p = vid_plan(320, 180, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "Pi smaller picture stays doubled");
    p = vid_plan(1280, 720, true);  CHECK(p.fb_w == 1280 && p.fb_h == 720 && p.unit == 1, "Pi 1280x720 one-to-one on its own size");
    p = vid_plan(640, 360, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "Pi 640x360 one-to-one on 800x480");
    p = vid_plan(1279, 719, true);  CHECK(p.fb_w == 1278 && p.fb_h == 718 && p.unit == 1, "Pi odd size rounds to even");
    p = vid_plan(1280, 536, true);  CHECK(p.fb_w == 1280 && p.fb_h == 536 && p.unit == 1, "Pi wide film keeps its own height");
    p = vid_plan(720, 480, true);   CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "Pi 720x480 is not enlarged past 800x480");
    /* the RW20 (!is_pi): a picture wider than 400 or taller than 240 is drawn one-to-one on the 800x480 panel */
    p = vid_plan(800, 450, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 800x450 one-to-one on 800x480");
    p = vid_plan(800, 480, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 800x480 one-to-one on 800x480");
    p = vid_plan(400, 224, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 2, "RW20 400x224 stays doubled");
    p = vid_plan(401, 200, false);  CHECK(p.fb_w == 800 && p.fb_h == 480 && p.unit == 1, "RW20 401x200 one-to-one (wider than 400)");
    printf("vid_plan_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
