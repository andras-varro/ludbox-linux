/*
 * vid_ts_test.c — the MPEG-TS demuxer of the hardware video path (jfvideo/vid_ts.c).
 *
 * Fixture tests/fixtures/vid_ts_h264_mp2.ts (36472 bytes = 194 packets), made in WSL with ffmpeg 4.2.7:
 *   ffmpeg -f lavfi -i testsrc=size=160x120:rate=25 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 2
 *          -pix_fmt yuv420p -c:v libx264 -profile:v baseline -g 25 -c:a mp2 -ac 2 -b:a 64k -f mpegts vid_ts_h264_mp2.ts
 * ffprobe -show_packets says: video h264 pid 0x100, 50 packets, pts 126902 .. 303302 (step 3600);
 * audio mp2 pid 0x101, 84 packets of 192 bytes, pts 126000 .. 305280 (step 2160).  ffmpeg writes one
 * frame per video PES, but packs 15 MP2 frames per audio PES (the last holds 9): 6 audio PES, PTS
 * 126000 .. 288000 (step 15 x 2160), each a whole number of 192-byte frames (measured from the bytes).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vid_ts.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (c) printf("PASS: "); else { fails++; printf("FAIL: "); } printf(__VA_ARGS__); printf("\n"); } while (0)

typedef struct { int nv, na, bad_sc, bad_audio; int64_t v0, v1, a0, a1; unsigned long sum; } Tally;

static void cb(void *user, const VidTsPes *p)
{
    Tally *t = user;
    size_t i;
    for (i = 0; i < p->len; i++) t->sum = t->sum * 31 + p->data[i];
    if (p->kind == VID_TS_VIDEO) {
        if (!t->nv++) t->v0 = p->pts;
        t->v1 = p->pts;
        if (!(p->len > 4 && p->data[0] == 0 && p->data[1] == 0 && (p->data[2] == 1 || (p->data[2] == 0 && p->data[3] == 1)))) t->bad_sc++;
    } else {
        if (!t->na++) t->a0 = p->pts;
        t->a1 = p->pts;
        if (p->len == 0 || (p->len % 192) != 0 || p->data[0] != 0xFF || (p->data[1] & 0xF0) != 0xF0) t->bad_audio++;
    }
}

static Tally run(const uint8_t *b, size_t n, size_t chunk, VidTsStats *st, int *vc, int *ac)
{
    Tally t;
    size_t o;
    VidTs *ts;
    memset(&t, 0, sizeof t);
    ts = vid_ts_new(cb, &t);
    if (!ts) return t;
    for (o = 0; o < n; o += chunk) vid_ts_feed(ts, b + o, n - o < chunk ? n - o : chunk);
    vid_ts_flush(ts);
    if (st) *st = *vid_ts_stats(ts);
    if (vc) *vc = vid_ts_codec(ts, VID_TS_VIDEO);
    if (ac) *ac = vid_ts_codec(ts, VID_TS_AUDIO);
    vid_ts_free(ts);
    return t;
}

/* Index of a mid-file packet on `pid` with PUSI clear and a payload. */
static size_t find_cont(const uint8_t *b, size_t n, int pid)
{
    size_t o;
    for (o = (n / 188 / 2) * 188; o + 188 <= n; o += 188)
        if (b[o] == 0x47 && (((b[o + 1] & 0x1F) << 8) | b[o + 2]) == pid && !(b[o + 1] & 0x40) && (b[o + 3] & 0x10)) return o;
    return 0;
}

int main(void)
{
    static uint8_t buf[65536], mod[65536 + 8], zero[600];
    size_t n, o;
    VidTsStats st;
    int vc = 0, ac = 0;
    Tally w, t;
    FILE *f = fopen("tests/fixtures/vid_ts_h264_mp2.ts", "rb");
    if (!f) { printf("FAIL: fixture missing\n"); return 1; }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);

    CHECK(vid_ts_probe(buf, n) == 1, "probe accepts the fixture");
    CHECK(vid_ts_probe(zero, sizeof zero) == 0, "probe rejects 600 zero bytes");

    memset(&st, 0, sizeof st);
    w = run(buf, n, n, &st, &vc, &ac);
    CHECK(vc == VID_TS_CODEC_H264 && ac == VID_TS_CODEC_MP2, "codecs H264 + MP2 (got %d, %d)", vc, ac);
    CHECK(w.nv == 50, "50 video PES (got %d)", w.nv);
    CHECK(w.na == 6, "6 audio PES (got %d)", w.na);
    CHECK(w.v0 == 126902 && w.v1 == 303302, "video pts 126902..303302 (got %lld..%lld)", (long long)w.v0, (long long)w.v1);
    CHECK(w.a0 == 126000 && w.a1 == 288000, "audio pts 126000..288000 (got %lld..%lld)", (long long)w.a0, (long long)w.a1);
    CHECK(w.nv > 0 && w.bad_sc == 0, "every video PES starts with a start code (%d bad)", w.bad_sc);
    CHECK(w.na > 0 && w.bad_audio == 0, "every audio PES is whole 192-byte MP2 frames (%d bad)", w.bad_audio);
    CHECK(st.packets == 194 && st.resyncs == 0 && st.cc_errors == 0, "194 packets, no resync, no cc error (%ld %ld %ld)", st.packets, st.resyncs, st.cc_errors);

    {
        static const size_t ch[] = { 1, 7, 188, 1000 };
        unsigned i;
        for (i = 0; i < 4; i++) {
            t = run(buf, n, ch[i], NULL, NULL, NULL);
            CHECK(w.nv > 0 && t.nv == w.nv && t.na == w.na && t.sum == w.sum, "%u-byte feeds give the same PES bytes", (unsigned)ch[i]);
        }
    }

    /* 3 garbage bytes in front, and the sync byte of one video continuation packet broken. */
    o = find_cont(buf, n, 0x100);
    CHECK(o > 0, "fixture has a mid-file video continuation packet");
    memcpy(mod, "\x12\x47\x00", 3);
    memcpy(mod + 3, buf, n);
    mod[3 + o] = 0x00;
    memset(&st, 0, sizeof st);
    t = run(mod, n + 3, 4096, &st, NULL, NULL);
    CHECK(st.resyncs >= 1, "garbage and a broken sync byte resync (%ld)", st.resyncs);
    CHECK(t.nv == 49 && t.na == 6, "the damaged video PES is dropped, the rest delivered (%d video, %d audio)", t.nv, t.na);

    /* One video continuation packet removed: a cc gap, one PES fewer. */
    memcpy(mod, buf, o);
    memcpy(mod + o, buf + o + 188, n - o - 188);
    memset(&st, 0, sizeof st);
    t = run(mod, n - 188, n, &st, NULL, NULL);
    CHECK(st.cc_errors >= 1, "a lost packet is a cc error (%ld)", st.cc_errors);
    CHECK(t.nv == 49 && t.na == 6, "the PES missing a packet is not delivered (%d video, %d audio)", t.nv, t.na);

    /* A duplicated packet (same cc, allowed once by the standard) changes nothing. */
    memcpy(mod, buf, o + 188);
    memcpy(mod + o + 188, buf + o, n - o);
    memset(&st, 0, sizeof st);
    t = run(mod, n + 188, n + 188, &st, NULL, NULL);
    CHECK(st.cc_errors == 0 && t.nv == w.nv && t.sum == w.sum, "a duplicate packet is ignored (%ld cc errors)", st.cc_errors);

    printf("%s: %d of %d checks failed\n", fails ? "FAIL" : "PASS", fails, checks);
    return fails != 0;
}
