/*
 * vid_dec_hw_test.c — host regression for jfvideo/vid_dec_hw open(): a TS whose
 * audio PES all arrive after the first video PES (Jellyfin muxes audio ~0.8 s
 * behind video) must still open WITH audio.  open() used to decide has_audio
 * from the first video PES on, before any audio PES had given the sample rate,
 * so such a session was silent end to end.
 *
 * The V4L2 decoder is stubbed (it reports a size after the first access unit
 * and consumes input); the TS is tests/fixtures/vid_ts_h264_mp2.ts reordered
 * here: PSI packets, then every video packet, then every audio packet.
 * Not covered: the real decoder, real timing (the wait is bounded by bytes and
 * time, and the fixture is far inside both).
 *
 * Build (from native_apps): see tests/run-all.sh.
 */
#define _GNU_SOURCE
#include "vid_dec_hw.h"
#include "vid_v4l2.h"

#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_queued;
struct VidV4l2 { int x; };
static VidV4l2 g_v;
VidV4l2 *vid_v4l2_open(void) { g_queued = 0; return &g_v; }
void vid_v4l2_close(VidV4l2 *v) { (void)v; }
int vid_v4l2_queue(VidV4l2 *v, const uint8_t *d, size_t n, int64_t p) { (void)v; (void)d; (void)n; (void)p; g_queued++; return 1; }
int vid_v4l2_pump(VidV4l2 *v, int t) { (void)v; (void)t; return 0; }
int vid_v4l2_size(VidV4l2 *v, int *w, int *h) { (void)v; if (!g_queued) return 0; *w = 160; *h = 120; return 1; }
int vid_v4l2_resized(const VidV4l2 *v) { (void)v; return 0; }
int vid_v4l2_get(VidV4l2 *v, VidV4l2Frame *f) { (void)v; (void)f; return 0; }
void vid_v4l2_release(VidV4l2 *v, const VidV4l2Frame *f) { (void)v; (void)f; }
void vid_v4l2_eos(VidV4l2 *v) { (void)v; }

/* the stream arrives in small chunks, so open() cannot see the audio in the read that completes the video */
static int g_pipe[2]; static uint8_t g_out[200000]; static size_t g_o;
static void *writer(void *a) { (void)a; for (size_t p = 0; p < g_o; p += 940) { size_t c = g_o - p < 940 ? g_o - p : 940; if (write(g_pipe[1], g_out + p, c) < 0) break; struct timespec ts = { 0, 2000000 }; nanosleep(&ts, NULL); } close(g_pipe[1]); return NULL; }

int main(void)
{
    FILE *f = fopen("tests/fixtures/vid_ts_h264_mp2.ts", "rb");
    if (!f) { printf("FAIL: fixture missing\n"); return 1; }
    static uint8_t buf[200000];
    uint8_t *out = g_out;
    size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
    size_t o = 0;
    for (int pass = 0; pass < 3; pass++)          /* 0 PSI, 1 video, 2 audio */
        for (size_t i = 0; i + 188 <= n; i += 188) {
            int pid = ((buf[i + 1] & 0x1F) << 8) | buf[i + 2];
            int cls = pid == 0x100 ? 1 : pid == 0x101 ? 2 : 0;
            if (cls == pass) { memcpy(out + o, buf + i, 188); o += 188; }
        }
    g_o = o;
    if (pipe(g_pipe)) { printf("FAIL: pipe\n"); return 1; }
    pthread_t th; pthread_create(&th, NULL, writer, NULL);

    atomic_int stop = 0;
    VidDecHw *d = NULL;
    int rc = vid_dec_hw_open(&d, g_pipe[0], &stop);
    int fails = 0;
    if (rc != 0 || !d) { printf("FAIL: open returned %d\n", rc); return 1; }
    const VidDecInfo *i = vid_dec_hw_info(d);
    if (!i->has_audio || i->audio_rate != 48000) { printf("FAIL: has_audio=%d rate=%d (audio PES came after the video ones)\n", i->has_audio, i->audio_rate); fails++; }
    if (i->w != 160 || i->h != 120) { printf("FAIL: size %dx%d\n", i->w, i->h); fails++; }
    vid_dec_hw_close(d);
    pthread_join(th, NULL); close(g_pipe[0]);
    if (!fails) printf("PASS: open waits for the first audio PES (has_audio, 48000 Hz)\n");
    return fails ? 1 : 0;
}
