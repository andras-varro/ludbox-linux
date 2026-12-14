/* jv_decoder_test.c - the decoder choice and the stream request are functions of what the probe found and the screen, never of the board. */
#include <stdio.h>
#include "jv_url.h"

static int fails, checks;
#define CHECK(c, m) do { checks++; if (!(c)) { fails++; printf("FAIL: %s\n", m); } } while (0)

int main(void)
{
    /* an M2M decoder that is present is used, on whichever board carries it (a Pi 4, a Pi 3, a future one) */
    CHECK(jv_decoder_choose(1) == JV_DEC_HW, "a present M2M decoder is chosen");
    CHECK(jv_decoder_choose(0) == JV_DEC_LAVC, "no M2M decoder: libavcodec");

    /* hardware: the screen, clamped to 1920x1080 at 8 Mbit */
    JvStreamLimits a = jv_stream_request(JV_DEC_HW, 1920, 1080);
    CHECK(a.max_w == 1920 && a.max_h == 1080 && a.vbitrate == 8000000, "hw 1920x1080 screen");
    a = jv_stream_request(JV_DEC_HW, 3840, 2160);
    CHECK(a.max_w == 1920 && a.max_h == 1080, "hw clamps a 4K screen");
    a = jv_stream_request(JV_DEC_HW, 800, 480);
    CHECK(a.max_w == 800 && a.max_h == 480, "hw follows an 800x480 screen");

    /* libavcodec: the screen, clamped to 800x480 at 2.5 Mbit; the same on any board */
    a = jv_stream_request(JV_DEC_LAVC, 800, 480);
    CHECK(a.max_w == 800 && a.max_h == 480 && a.vbitrate == 2500000, "lavc 800x480 screen");
    a = jv_stream_request(JV_DEC_LAVC, 1920, 1080);
    CHECK(a.max_w == 800 && a.max_h == 480 && a.vbitrate == 2500000, "lavc clamps a 1080p screen to its ceiling");
    a = jv_stream_request(JV_DEC_LAVC, 400, 240);
    CHECK(a.max_w == 400 && a.max_h == 240 && a.vbitrate < 2500000 && a.vbitrate >= 800000, "lavc follows a small screen with fewer bits");
    a = jv_stream_request(JV_DEC_LAVC, 800, 456);   /* the RW20 surface: 2.5M scaled by 456/480, not a 32-bit overflow */
    CHECK(a.max_w == 800 && a.max_h == 456 && a.vbitrate == 2375000, "lavc 800x456 surface keeps nearly the full rate");
    a = jv_stream_request(JV_DEC_LAVC, 1000, 400);
    CHECK(a.max_w == 800 && a.max_h == 400, "lavc clamps per axis");

    /* every request the function makes is one the URL builder accepts */
    char b[512];
    static const int sz[][2] = { {800,480},{1920,1080},{400,240},{1000,400},{3840,2160},{32,16} };
    for (unsigned i = 0; i < sizeof sz / sizeof sz[0]; i++) {
        JvStreamLimits l = jv_stream_request(JV_DEC_LAVC, sz[i][0], sz[i][1]);
        CHECK(jv_path_stream(b, sizeof b, "0123456789abcdef0123456789abcdef", "0123456789abcdef0123456789abcdef", 2, 48000, l.max_w, l.max_h, l.vbitrate, -1, 0, "0123456789abcdef0123456789abcdef", "d") > 0, "lavc request accepted by jv_path_stream");
        l = jv_stream_request(JV_DEC_HW, sz[i][0], sz[i][1]);
        CHECK(jv_path_stream_hw(b, sizeof b, "0123456789abcdef0123456789abcdef", "0123456789abcdef0123456789abcdef", 48000, l.max_w, l.max_h, l.vbitrate, -1, 0, "0123456789abcdef0123456789abcdef", "d") > 0, "hw request accepted by jv_path_stream_hw");
    }
    /* the software retry: hardware in use, the open failed, none made yet: once; never otherwise */
    CHECK(jv_sw_retry_wanted(1, JV_ENDED_HW_OPEN, 0) == 1, "hardware open failed, no retry yet: retry in software");
    CHECK(jv_sw_retry_wanted(1, JV_ENDED_HW_OPEN, 1) == 0, "a second failure: no further retry");
    CHECK(jv_sw_retry_wanted(1, 0, 0) == 0, "a failure after the first picture (plain decoder failure): no software retry");
    CHECK(jv_sw_retry_wanted(1, 1, 0) == 0, "end of stream: no retry");
    CHECK(jv_sw_retry_wanted(0, JV_ENDED_HW_OPEN, 0) == 0, "software from the start: no retry");
    printf("jv_decoder_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
