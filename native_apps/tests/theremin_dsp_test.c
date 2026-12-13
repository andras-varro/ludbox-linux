/*
 * theremin_dsp_test — the theremin's release envelope and reverb (theremin/theremin_dsp.h).
 *
 * Build (WSL, from native_apps/):
 *   gcc -Wall -Wextra -Itheremin tests/theremin_dsp_test.c -lm -o /tmp/theremin_dsp_test && /tmp/theremin_dsp_test
 */
#include <stdio.h>
#include <stdlib.h>
#include "theremin_dsp.h"

#define R 44100
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void tone(int16_t *b, long n, long *ph)
{
    for (long i = 0; i < n; i++, (*ph)++) b[i] = (int16_t)(6144.0 * sin(2 * M_PI * 440.0 * (double)*ph / R));
}

static long last_nonzero(const int16_t *b, long n)
{
    long l = -1;
    for (long i = 0; i < n; i++) if (b[i]) l = i;
    return l;
}

int main(void)
{
    static int16_t buf[R * 12];
    long ph = 0;

    /* 1. release reaches exactly 0 by the sustain time, for three settings */
    int pcts[3] = { 0, 50, 100 };
    for (int k = 0; k < 3; k++) {
        ThDsp d; th_init(&d, R); th_set_sustain(&d, pcts[k]);
        th_gate(&d, true);  ph = 0; tone(buf, R / 2, &ph); th_process(&d, buf, R / 2);
        th_gate(&d, false);
        long n = (long)(th_sustain_seconds(pcts[k]) * R) + 64;
        ph = 0; tone(buf, n, &ph); th_process(&d, buf, n);
        long ln = last_nonzero(buf, n);
        CHECK(ln < (long)(th_sustain_seconds(pcts[k]) * R) + 2, "sustain %d: last non-zero sample %ld of %ld", pcts[k], ln, n);
        CHECK(!th_voice(&d), "sustain %d: voice still live", pcts[k]);
        CHECK(buf[n - 1] == 0, "sustain %d: not 0 at the end", pcts[k]);
        CHECK(ln > (long)(th_sustain_seconds(pcts[k]) * R * 0.5), "sustain %d: ended far too early (%ld)", pcts[k], ln);
    }

    /* 2. reverb: audible tail past the release, then exact silence, and th_active() goes false */
    {
        ThDsp d; th_init(&d, R); th_set_reverb(&d, 60);
        th_gate(&d, true);  ph = 0; tone(buf, R, &ph); th_process(&d, buf, R);
        th_gate(&d, false);
        long n = R * 10; ph = 0; tone(buf, n, &ph); th_process(&d, buf, n);
        long ln = last_nonzero(buf, n);
        CHECK(ln > R / 2, "reverb tail too short: last non-zero at %ld (release alone is 20 ms)", ln);
        CHECK(ln < R * 9, "reverb never reached silence: last non-zero at %ld of %ld", ln, n);
        CHECK(!th_active(&d), "still active after silence");
        CHECK(th_rv_silent(&d), "state not all zero");
        printf("reverb tail ends at %.2f s\n", (double)ln / R);
    }

    /* 3. reverb at 0 is bit-identical to bypass, including after it was on and turned off */
    {
        ThDsp a, b; th_init(&a, R); th_init(&b, R);
        th_set_sustain(&a, 30); th_set_sustain(&b, 30);
        th_set_reverb(&b, 40);
        th_gate(&a, true); th_gate(&b, true);
        static int16_t x[4096], y[4096];
        ph = 0; tone(x, 4096, &ph); memcpy(y, x, sizeof x);
        th_process(&a, x, 4096); th_process(&b, y, 4096);
        CHECK(memcmp(x, y, sizeof x) != 0, "reverb at 40 changed nothing");
        th_set_reverb(&b, 0);
        th_gate(&a, false); th_gate(&b, false);
        for (int blk = 0; blk < 20; blk++) {
            ph = 0; tone(x, 4096, &ph); memcpy(y, x, sizeof x);
            th_process(&a, x, 4096); th_process(&b, y, 4096);
            CHECK(memcmp(x, y, sizeof x) == 0, "block %d differs from bypass after reverb 0", blk);
        }
        CHECK(!th_active(&b), "active after reverb off and release");
    }

    /* 4. retouch during the release: no step bigger than a plain attack allows */
    {
        ThDsp d; th_init(&d, R); th_set_sustain(&d, 80);
        th_gate(&d, true); ph = 0; tone(buf, R / 4, &ph); th_process(&d, buf, R / 4);
        th_gate(&d, false); ph = 0; tone(buf, R / 4, &ph); th_process(&d, buf, R / 4);
        float e0 = d.env;
        CHECK(e0 > 0.05f && e0 < 1.0f, "release envelope %f", e0);
        th_gate(&d, true);
        static int16_t x[R / 10]; for (int i = 0; i < R / 10; i++) x[i] = 6144;
        th_process(&d, x, R / 10);
        int maxstep = 0;
        for (int i = 1; i < R / 10; i++) { int s = abs(x[i] - x[i - 1]); if (s > maxstep) maxstep = s; }
        CHECK(maxstep < 6144 / 100, "retouch step %d", maxstep);
        CHECK(x[R / 10 - 1] == 6144, "envelope did not reach 1");
    }

    /* 5. peak of the wet path stays in range at full scale */
    {
        ThDsp d; th_init(&d, R); th_set_reverb(&d, 60); th_gate(&d, true);
        ph = 0; tone(buf, R * 3, &ph); for (long i = 0; i < R * 3; i++) buf[i] = (int16_t)(buf[i] * 5);
        th_process(&d, buf, R * 3);
        int pk = 0; for (long i = 0; i < R * 3; i++) if (abs(buf[i]) > pk) pk = abs(buf[i]);
        printf("peak at wet 60 %% with a 30720 input: %d\n", pk);
        CHECK(pk < 32767, "clipped");
    }

    printf(fails ? "theremin_dsp_test: %d FAILED\n" : "theremin_dsp_test: all passed\n", fails);
    return fails != 0;
}
