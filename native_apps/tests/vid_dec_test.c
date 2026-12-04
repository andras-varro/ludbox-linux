/*
 * vid_dec_test.c — host regression for jfvideo/vid_dec: the decoder thread must
 * deliver exactly what a plain pl_mpeg decode of the same file delivers, whatever
 * the byte-arrival pattern, and must stop promptly.
 *
 * Clip: argv[1] or $ARCA_SCRATCH/vid_test.mpg (made with ffmpeg, see the
 * SKIP message).  The reference is pl_mpeg itself (plm_create_with_filename), so
 * this proves the threaded path adds, drops, reorders and mis-stamps nothing; it
 * cannot prove pl_mpeg decodes correctly.
 *
 * Build (from native_apps):
 *   gcc -Wall -Wextra -O1 -fsanitize=address,undefined -I common -I jfvideo \
 *       tests/vid_dec_test.c jfvideo/vid_dec.c jfvideo/vid_ring.c -lpthread -lm -o vdt
 */
#define _GNU_SOURCE
#include <stdio.h>
#include "vid_dec.h"
#include "pl_mpeg.h"          /* declarations only: vid_dec.c holds the implementation */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_fail;

/* Scratch directory for clips and temp files: $ARCA_SCRATCH, else /tmp. */
static const char *scratch_dir(void)
{
    const char *d = getenv("ARCA_SCRATCH");
    return (d && *d) ? d : "/tmp";
}
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now_s(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void msleep(int ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, NULL); }

static uint64_t fnv(const uint8_t *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    while (n--) { h ^= *p++; h *= 1099511628211ull; }
    return h;
}

/* ---- reference decode ------------------------------------------------------- */

typedef struct {
    uint8_t *file; size_t flen;
    int      nframes; uint64_t *yh, *ch;
    float   *aud; size_t acount;           /* frames; 2 floats each */
    int      w, h, rate;
} Ref;

static int load_ref(Ref *r, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); r->flen = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    r->file = malloc(r->flen);
    if (fread(r->file, 1, r->flen, f) != r->flen) return -1;
    fclose(f);
    plm_t *p = plm_create_with_filename(path);
    if (!p) return -1;
    r->w = plm_get_width(p); r->h = plm_get_height(p); r->rate = plm_get_samplerate(p);
    int cap = 4096;
    r->yh = malloc(sizeof(uint64_t) * (size_t)cap); r->ch = malloc(sizeof(uint64_t) * (size_t)cap);
    plm_frame_t *fr;
    while ((fr = plm_decode_video(p))) {
        if (r->nframes == cap) { cap *= 2; r->yh = realloc(r->yh, sizeof(uint64_t) * (size_t)cap); r->ch = realloc(r->ch, sizeof(uint64_t) * (size_t)cap); }
        r->yh[r->nframes] = fnv(fr->y.data, (size_t)fr->y.width * fr->y.height);
        r->ch[r->nframes] = fnv(fr->cb.data, (size_t)fr->cb.width * fr->cb.height) ^ fnv(fr->cr.data, (size_t)fr->cr.width * fr->cr.height);
        r->nframes++;
    }
    size_t acap = 1 << 20;
    r->aud = malloc(sizeof(float) * 2 * acap);
    plm_samples_t *s;
    while ((s = plm_decode_audio(p))) {
        if (r->acount + s->count > acap) { acap *= 2; r->aud = realloc(r->aud, sizeof(float) * 2 * acap); }
        memcpy(r->aud + 2 * r->acount, s->interleaved, sizeof(float) * 2 * s->count);
        r->acount += s->count;
    }
    plm_destroy(p);
    return 0;
}

/* ---- pipe writer ------------------------------------------------------------ */

typedef struct {
    int fd; const uint8_t *data; size_t len;
    int stall;                      /* after len bytes wait for release before closing */
    atomic_int release;
    pthread_t th;
} Writer;

static void *writer_main(void *a)
{
    Writer *w = a;
    uint32_t rng = 12345u;
    size_t off = 0; int n = 0;
    while (off < w->len) {
        rng = rng * 1664525u + 1013904223u;
        size_t c = 1 + ((rng >> 8) & 8191u) % 8192u;
        if (c > w->len - off) c = w->len - off;
        ssize_t k = write(w->fd, w->data + off, c);
        if (k < 0) { if (errno == EINTR) continue; break; }   /* EPIPE: reader gone */
        off += (size_t)k;
        if ((++n & 31) == 0) usleep(300);
    }
    if (w->stall) while (!atomic_load(&w->release)) msleep(5);
    close(w->fd);
    return NULL;
}

/* ---- decoder thread --------------------------------------------------------- */

typedef struct {
    VidDec *d; VidFrameRing *fr; VidPcmRing *pr; VidDecCfg cfg;
    atomic_int done; int rc; pthread_t th;
} Dec;

static void *dec_main(void *a)
{
    Dec *x = a;
    x->rc = vid_dec_run(x->d, x->fr, x->pr, &x->cfg);
    atomic_store(&x->done, 1);
    return NULL;
}

#define FSLOTS 8
#define PFRAMES 65536u

static int dec_setup(Dec *x, int fd, atomic_int *stop, int nch)
{
    memset(x, 0, sizeof *x);
    if (vid_dec_open(&x->d, fd, stop)) return -1;
    const VidDecInfo *in = vid_dec_info(x->d);
    if (vid_fring_init(x->fr = calloc(1, sizeof *x->fr), FSLOTS, in->w, in->h)) return -1;
    if (vid_pring_init(x->pr = calloc(1, sizeof *x->pr), PFRAMES, nch, in->audio_rate)) return -1;
    x->cfg.out_channels = nch;
    return 0;
}
static void dec_teardown(Dec *x)
{
    vid_dec_close(x->d);
    if (x->fr) { vid_fring_free(x->fr); free(x->fr); }
    if (x->pr) { vid_pring_free(x->pr); free(x->pr); }
}

/* ---- consumer: drain both rings and check against the reference -------------- */

typedef struct { int frames; long pcm; double last_fpts, last_ppts; int bad_hash, bad_pts, bad_pcm, first_bad; } Got;

static int16_t refpcm(const Ref *r, size_t i, int nch, int ch)
{
    float v = nch == 1 ? (r->aud[2 * i] + r->aud[2 * i + 1]) * 0.5f : r->aud[2 * i + ch];
    v *= 32767.0f;
    return v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int16_t)v;
}

/* PCM frames the consumer may take this call (< 0: all); lag_case paces it like a sound device. */
static long g_pcm_allow = -1;

static void drain_once(Dec *x, const Ref *r, Got *g, int nch, int *progress)
{
    const VidFrame *f;
    while ((f = vid_fring_peek(x->fr))) {
        if (g->frames < r->nframes) {
            if (fnv(f->y, (size_t)f->ys * x->fr->hp) != r->yh[g->frames]) g->bad_hash++;
            if ((fnv(f->cb, (size_t)f->cs * (x->fr->hp / 2)) ^ fnv(f->cr, (size_t)f->cs * (x->fr->hp / 2))) != r->ch[g->frames]) g->bad_hash++;
        } else g->bad_hash++;                       /* more frames than the reference */
        if (g->bad_hash && !g->first_bad) g->first_bad = g->frames + 1;   /* 1-based index of the first bad frame */
        if (f->pts < g->last_fpts) g->bad_pts++;
        g->last_fpts = f->pts;
        g->frames++;
        vid_fring_release(x->fr);
        *progress = 1;
    }
    int16_t buf[2048 * 2];
    double pts;
    unsigned n;
    while ((g_pcm_allow < 0 || g_pcm_allow > 0) && (n = vid_pring_read(x->pr, buf, g_pcm_allow < 0 || g_pcm_allow > 2048 ? 2048 : (unsigned)g_pcm_allow, &pts)) > 0) {
        if (pts + 1e-9 < g->last_ppts) g->bad_pts++;
        g->last_ppts = pts;
        for (unsigned i = 0; i < n; i++)
            for (int c = 0; c < nch; c++) {
                size_t k = (size_t)g->pcm + i;
                if (k >= r->acount) { g->bad_pcm++; continue; }
                int d = buf[i * (unsigned)nch + (unsigned)c] - refpcm(r, k, nch, c);
                if (d < -2 || d > 2) g->bad_pcm++;
            }
        g->pcm += (long)n;
        if (g_pcm_allow > 0) g_pcm_allow -= (long)n;
        *progress = 1;
    }
}

/* Run the decoder over `len` bytes of the clip from a pipe or a file; compare.
 * Returns the decoder's exit code through *rc_out. */
static void run_case(const char *name, const Ref *r, int nch, size_t len, int use_file, int expect_full, int *rc_out)
{
    printf("case: %s (nch %d, %zu bytes, %s)\n", name, nch, len, use_file ? "file" : "pipe");
    int fd, pfd[2] = { -1, -1 };
    Writer w; memset(&w, 0, sizeof w);
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s/vid_dec_tmp.bin", scratch_dir());
    if (use_file) {
        FILE *f = fopen(tmp, "wb");
        if (!f) { CHECK(0, "cannot create %s", tmp); return; }
        fwrite(r->file, 1, len, f); fclose(f);
        fd = open(tmp, O_RDONLY);
    } else {
        if (pipe(pfd)) { CHECK(0, "pipe"); return; }
        w.fd = pfd[1]; w.data = r->file; w.len = len;
        pthread_create(&w.th, NULL, writer_main, &w);
        fd = pfd[0];
    }
    atomic_int stop = 0;
    Dec x;
    if (dec_setup(&x, fd, &stop, nch)) { CHECK(0, "open failed"); return; }
    const VidDecInfo *in = vid_dec_info(x.d);
    CHECK(in->w == r->w && in->h == r->h && in->audio_rate == r->rate, "info %dx%d %d Hz", in->w, in->h, in->audio_rate);
    pthread_create(&x.th, NULL, dec_main, &x);
    Got g; memset(&g, 0, sizeof g);
    double t0 = now_s();
    int idle_after_done = 0, burst = 0;
    while (now_s() - t0 < 40) {
        int prog = 0;
        drain_once(&x, r, &g, nch, &prog);
        if (atomic_load(&x.done)) { if (++idle_after_done > 1) break; }
        else if (!prog) msleep(1);
        if ((g.frames & 7) == 3) msleep(2);          /* sometimes slow: the rings fill and the decoder waits */
        if (g.frames >= 40 && !burst) { burst = 1; msleep(300); }   /* a long stall: the frame ring fills completely */
    }
    CHECK(atomic_load(&x.done), "decoder did not finish in 40 s");
    pthread_join(x.th, NULL);
    if (!use_file) { close(fd); pthread_join(w.th, NULL); } else close(fd);
    *rc_out = x.rc;
    printf("  rc %d, frames %d/%d, pcm %ld/%zu, bytes_in %ld, bad hash %d pts %d pcm %d\n", x.rc, g.frames, r->nframes, g.pcm, r->acount,
           atomic_load(&vid_dec_stats(x.d)->bytes_in), g.bad_hash, g.bad_pts, g.bad_pcm);
    CHECK(x.rc == 0, "rc %d", x.rc);
    /* A truncated stream legitimately ends in a partly decoded last frame; every earlier one must match. */
    int hash_ok = g.bad_hash == 0 || (!expect_full && g.first_bad == g.frames);
    CHECK(hash_ok && g.bad_pts == 0 && g.bad_pcm == 0, "content mismatch");
    if (expect_full) {
        CHECK(g.frames == r->nframes, "frame count");
        CHECK((size_t)g.pcm == r->acount, "pcm count");
        CHECK((size_t)atomic_load(&vid_dec_stats(x.d)->bytes_in) == len, "bytes_in");
    } else {
        CHECK(g.frames > 0 && g.frames <= r->nframes, "truncated: frames %d", g.frames);
        CHECK(g.pcm > 0 && (size_t)g.pcm <= r->acount, "truncated: pcm");
    }
    dec_teardown(&x);
}

/* Stop latency.  mode 0: writer stalls with the pipe open, the consumer drains.
 * mode 1: full clip, no consumer, rings fill. */
static void stop_case(const char *name, const Ref *r, int mode)
{
    printf("case: %s\n", name);
    int pfd[2];
    if (pipe(pfd)) { CHECK(0, "pipe"); return; }
    Writer w; memset(&w, 0, sizeof w);
    w.fd = pfd[1]; w.data = r->file; w.len = mode == 0 ? r->flen / 2 : r->flen; w.stall = mode == 0;
    pthread_create(&w.th, NULL, writer_main, &w);
    atomic_int stop = 0;
    Dec x;
    if (dec_setup(&x, pfd[0], &stop, 2)) { CHECK(0, "open failed"); return; }
    pthread_create(&x.th, NULL, dec_main, &x);
    Got g; memset(&g, 0, sizeof g);
    double t0 = now_s();
    while (now_s() - t0 < 0.8) {
        int prog = 0;
        if (mode == 0) drain_once(&x, r, &g, 2, &prog);
        msleep(2);
    }
    if (mode == 1) {
        CHECK(vid_fring_count(x.fr) == FSLOTS, "frame ring not full (%u)", vid_fring_count(x.fr));
        CHECK(!atomic_load(&x.done), "decoder ended before stop");
    }
    double ts = now_s();
    atomic_store_explicit(&stop, 1, memory_order_release);
    while (!atomic_load(&x.done) && now_s() - ts < 3.0) usleep(500);
    double dt = now_s() - ts;
    int done = atomic_load(&x.done);
    printf("  stop latency %.1f ms, rc %d\n", dt * 1000, x.rc);
    CHECK(done && dt < 0.250, "did not stop within 250 ms (done %d, %.0f ms)", done, dt * 1000);
    if (done) CHECK(x.rc == 1, "rc %d, wanted 1", x.rc);
    atomic_store(&w.release, 1);                 /* let everything unwind even on failure */
    close(pfd[0]);
    pthread_join(x.th, NULL);
    pthread_join(w.th, NULL);
    dec_teardown(&x);
}

/* DELIBERATELY BROKEN remux, kept as the "corrupt stream" generator for corrupt_case: a whole
 * pack counts as audio if C0 appears in its first 48 bytes, so on the nine packs of the lag
 * fixture that carry both C0 and E0 PES, video bytes are displaced and the decoder sees
 * wild motion vectors.  Do NOT use it to build a good stream (remux_audio_bursts does). */
static size_t remux_corrupt(const uint8_t *in, size_t n, uint8_t *out, size_t burst)
{
    uint8_t *aq = malloc(n);
    size_t on = 0, an = 0, vsince = 0, i = 0;
    while (i < n) {
        size_t j = i + 4;
        while (j + 4 <= n && !(in[j] == 0 && in[j + 1] == 0 && in[j + 2] == 1 && in[j + 3] == 0xBA)) j++;
        if (j + 4 > n) j = n;
        int audio = 0;
        for (size_t k = i; k + 4 <= j && k < i + 48; k++)
            if (in[k] == 0 && in[k + 1] == 0 && in[k + 2] == 1 && in[k + 3] == 0xC0) audio = 1;
        if (audio) { memcpy(aq + an, in + i, j - i); an += j - i; }
        else {
            memcpy(out + on, in + i, j - i); on += j - i; vsince += j - i;
            if (vsince >= burst && an) { memcpy(out + on, aq, an); on += an; an = 0; vsince = 0; }
        }
        i = j;
    }
    memcpy(out + on, aq, an); on += an;
    free(aq);
    return on;
}

/* Pack header length at in[i] (00 00 01 BA): MPEG-1 12 bytes, MPEG-2 14 + stuffing. */
static size_t ps_pack_hdr(const uint8_t *in, size_t i, size_t j)
{
    if (i + 14 <= j && (in[i + 4] & 0xC0) == 0x40) return 14 + (in[i + 13] & 7);
    return 12;
}

/* End of the length-prefixed packet (system header, PES, padding) starting at in[q], or 0
 * when there is no 00 00 01 xx start code with a 16-bit length there. */
static size_t ps_pkt_end(const uint8_t *in, size_t q, size_t j)
{
    if (q + 6 > j || in[q] || in[q + 1] || in[q + 2] != 1 || in[q + 3] < 0xB9) return 0;
    size_t e = q + 6 + ((size_t)in[q + 4] << 8 | in[q + 5]);
    return e > j ? j : e;
}

/* Re-order an MPEG-PS so that audio arrives in bursts, each after `burst` bytes of video:
 * the byte layout Jellyfin's transcode shows (audio ~10 s of video late, in clusters).
 * Packs are cut at every 00 00 01 BA.  A pack with C0 PES and no E0 PES moves whole; a pack
 * with both keeps its header and its non-audio packets in place and only the C0 PES move
 * (bare, appended to the audio queue).  Video elementary-stream bytes therefore stay
 * identical and in order; lag_case asserts it.  Length unchanged.  Returns the new length. */
static size_t remux_audio_bursts(const uint8_t *in, size_t n, uint8_t *out, size_t burst)
{
    uint8_t *aq = malloc(n);
    size_t on = 0, an = 0, vsince = 0, i = 0;
    while (i < n) {
        size_t j = i + 4;
        while (j + 4 <= n && !(in[j] == 0 && in[j + 1] == 0 && in[j + 2] == 1 && in[j + 3] == 0xBA)) j++;
        if (j + 4 > n) j = n;
        size_t hl = ps_pack_hdr(in, i, j), q, e;
        int has_c0 = 0, has_e0 = 0;
        for (q = i + hl; (e = ps_pkt_end(in, q, j)) != 0; q = e) {
            if (in[q + 3] == 0xC0) has_c0 = 1;
            else if (in[q + 3] >= 0xE0 && in[q + 3] <= 0xEF) has_e0 = 1;
        }
        if (has_c0 && !has_e0) { memcpy(aq + an, in + i, j - i); an += j - i; }
        else {
            size_t o0 = on;
            if (hl > j - i) hl = j - i;
            memcpy(out + on, in + i, hl); on += hl;
            for (q = i + hl; q < j; q = e) {
                e = ps_pkt_end(in, q, j);
                if (!e) e = j;                      /* trailing bytes that are no packet: keep in place */
                if (e > q + 3 && in[q + 3] == 0xC0 && ps_pkt_end(in, q, j)) { memcpy(aq + an, in + q, e - q); an += e - q; }
                else { memcpy(out + on, in + q, e - q); on += e - q; }
            }
            vsince += on - o0;
            if (vsince >= burst && an) { memcpy(out + on, aq, an); on += an; an = 0; vsince = 0; }
        }
        i = j;
    }
    memcpy(out + on, aq, an); on += an;
    free(aq);
    return on;
}

/* Video elementary stream (the payloads of PES stream ids 0xE0-0xEF, MPEG-1 or MPEG-2 PES headers) of a PS, walked
 * by packet length.  Returns its length, copied to `es` (n bytes room) when non-NULL. */
static size_t ps_video_es(const uint8_t *in, size_t n, uint8_t *es)
{
    size_t total = 0, q = 0;
    while (q + 4 <= n) {
        if (in[q] || in[q + 1] || in[q + 2] != 1) { q++; continue; }
        if (in[q + 3] == 0xBA) { q += ps_pack_hdr(in, q, n); continue; }
        size_t e = ps_pkt_end(in, q, n);
        if (!e) { q++; continue; }
        if (in[q + 3] >= 0xE0 && in[q + 3] <= 0xEF) {
            size_t p = q + 6;
            if (p < e && (in[p] & 0xC0) == 0x80) p += 3 + (p + 2 < e ? in[p + 2] : 0);
            else {
                while (p < e && in[p] == 0xFF) p++;
                if (p < e && (in[p] & 0xC0) == 0x40) p += 2;
                if (p < e && (in[p] & 0xF0) == 0x20) p += 5;
                else if (p < e && (in[p] & 0xF0) == 0x30) p += 10;
                else if (p < e) p++;                /* 0x0F: no timestamp */
            }
            if (p < e) { if (es) memcpy(es + total, in + p, e - p); total += e - p; }
        }
        q = e;
    }
    return total;
}

/* The remuxed stream must carry exactly the original's video elementary stream. */
/* 1 when both streams carry the same video elementary stream; prints the sizes and hashes. */
static int video_es_equal(const uint8_t *orig, size_t on, const uint8_t *mx, size_t mn)
{
    uint8_t *a = malloc(on), *b = malloc(mn);
    size_t al = ps_video_es(orig, on, a), bl = ps_video_es(mx, mn, b);
    CHECK(al > 1000, "video ES of the original is empty (%zu)", al);
    int eq = al == bl && memcmp(a, b, al) == 0;
    printf("  video ES %zu vs %zu bytes, fnv %016llx vs %016llx\n",
           al, bl, (unsigned long long)fnv(a, al), (unsigned long long)fnv(b, bl));
    free(a); free(b);
    return eq;
}

static void check_video_es_equal(const uint8_t *orig, size_t on, const uint8_t *mx, size_t mn)
{
    CHECK(video_es_equal(orig, on, mx, mn), "remux changed the video ES");
}

/* A corrupt stream (the old broken remux of the lag fixture: displaced video bytes, wild
 * motion vectors) must decode to its end with no sanitizer report: the half-pel reads of
 * plm_video_process_macroblock stay inside the plane (ARCA bound in pl_mpeg.h). */
static void corrupt_case(const char *path)
{
    printf("case: corrupt video stream decodes without an out-of-bounds read (%s)\n", path);
    Ref r; memset(&r, 0, sizeof r);
    if (load_ref(&r, path)) { printf("  SKIP: cannot load %s\n", path); return; }
    uint8_t *mx = malloc(r.flen);
    size_t mxn = remux_corrupt(r.file, r.flen, mx, 48 * 1024);
    /* Negative control for the ES-equality check the lag case relies on: this remux is known to displace video. */
    CHECK(!video_es_equal(r.file, r.flen, mx, mxn), "the ES-equality check cannot see the corrupt remux");
    plm_t *p = plm_create_with_memory(mx, mxn, 0);
    CHECK(p != NULL, "plm_create");
    int frames = 0;
    if (p) {
        plm_set_audio_enabled(p, 0);
        while (plm_decode_video(p) && frames < 100000) frames++;
        printf("  decoded %d frames of the corrupt stream\n", frames);
        CHECK(frames > 100, "decode stopped early (%d frames)", frames);
        plm_destroy(p);
    }
    free(mx); free(r.file); free(r.yh); free(r.ch); free(r.aud);
}

/* Audio arrives in bursts, each after ~48 KB of video (Jellyfin MPEG-PS: audio ~10 s of video
 * late).  One unbounded audio chase would demux a whole burst without decoding a video frame;
 * the bytes read between two consecutive video commits (dbg_rd_gap_max_kb: deterministic,
 * unlike wall time) must stay near the chase cap.  The cap is 16 KB here so a small fixture
 * shows it; the default is VID_DEC_CHASE_BYTES.  Fixture: ffmpeg testsrc 192x112 mpeg1 120k +
 * mp2 mono, audio -itsoffset 6, 10 s, remuxed in memory by remux_audio_bursts. */
static void lag_case(const char *path)
{
    printf("case: audio lags video (%s)\n", path);
    Ref r; memset(&r, 0, sizeof r);
    if (load_ref(&r, path)) { printf("  SKIP: cannot load %s\n", path); return; }
    int pfd[2];
    if (pipe(pfd)) { CHECK(0, "pipe"); return; }
    Writer w; memset(&w, 0, sizeof w);
    uint8_t *mx = malloc(r.flen);
    size_t mxn = remux_audio_bursts(r.file, r.flen, mx, 48 * 1024);
    CHECK(mxn == r.flen, "remux length %zu vs %zu", mxn, r.flen);
    check_video_es_equal(r.file, r.flen, mx, mxn);
    w.fd = pfd[1]; w.data = mx; w.len = mxn;
    pthread_create(&w.th, NULL, writer_main, &w);
    atomic_int stop = 0;
    Dec x;
    if (dec_setup(&x, pfd[0], &stop, 2)) { CHECK(0, "open failed"); return; }
    x.cfg.audio_chase_bytes = 16 * 1024;
    pthread_create(&x.th, NULL, dec_main, &x);
    Got g; memset(&g, 0, sizeof g);
    double t0 = now_s();
    int idle_after_done = 0;
    while (now_s() - t0 < 20) {
        int prog = 0;
        { long a = (long)((now_s() - t0) * 8.0 * r.rate) - g.pcm; g_pcm_allow = a > 0 ? a : 0; }   /* 8x real time */
        if (atomic_load(&x.done)) g_pcm_allow = -1;
        drain_once(&x, &r, &g, 2, &prog);
        if (atomic_load(&x.done)) { if (++idle_after_done > 1) break; }
        else if (!prog) msleep(1);
    }
    g_pcm_allow = -1;
    CHECK(atomic_load(&x.done), "decoder did not finish");
    pthread_join(x.th, NULL);
    close(pfd[0]); pthread_join(w.th, NULL);
    long gap_kb = atomic_load(&vid_dec_stats(x.d)->dbg_rd_gap_max_kb);
    printf("  frames %d/%d, pcm %ld/%zu, max KB read between video frames %ld, wall gap max %ld us\n",
           g.frames, r.nframes, g.pcm, r.acount, gap_kb, atomic_load(&vid_dec_stats(x.d)->dbg_vgap_max_us));
    CHECK(g.frames == r.nframes && g.bad_hash == 0, "video content (frames %d/%d, bad %d)", g.frames, r.nframes, g.bad_hash);
    CHECK((size_t)g.pcm == r.acount && g.bad_pcm == 0, "pcm content");
    CHECK(gap_kb <= 32, "video starved: %ld KB read between two video frames (cap 16 KB; the audio-first decoder reads 48)", gap_kb);
    dec_teardown(&x);
    free(mx);     free(r.file); free(r.yh); free(r.ch); free(r.aud);
}

int main(int argc, char **argv)
{
    char clip[512];
    snprintf(clip, sizeof clip, "%s/vid_test.mpg", scratch_dir());
    const char *path = argc > 1 ? argv[1] : clip;
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    {   /* needs no generated clip: the fixture is in the tree (run from native_apps/) */
        const char *lag = getenv("ARCA_LAG_CLIP");
        lag_case(lag && *lag ? lag : "tests/fixtures/vid_ps_audio_lag.mpg");
        corrupt_case(lag && *lag ? lag : "tests/fixtures/vid_ps_audio_lag.mpg");
    }
    if (access(path, R_OK)) {
        printf("SKIP: clip not found (generate with ffmpeg -y -f lavfi -i testsrc=size=400x216:rate=24000/1001 "
               "-f lavfi -i sine=f=440:r=44100 -t 10 -c:v mpeg1video -c:a mp2 -ac 1 -f mpeg %s)\n", path);
        if (g_fail) printf("FAILED: %d check(s)\n", g_fail);
        return g_fail ? 1 : 0;
    }
    static Ref ref;
    if (load_ref(&ref, path)) { printf("cannot load %s\n", path); return 1; }
    printf("reference: %dx%d, %d frames, %zu pcm frames at %d Hz\n", ref.w, ref.h, ref.nframes, ref.acount, ref.rate);
    CHECK(ref.nframes > 100 && ref.acount > 100000, "reference too small");

    int rc;
    run_case("pipe, mono out", &ref, 1, ref.flen, 0, 1, &rc);
    run_case("pipe, stereo out", &ref, 2, ref.flen, 0, 1, &rc);
    run_case("regular file", &ref, 2, ref.flen, 1, 1, &rc);
    run_case("truncated to 60 KB (pipe)", &ref, 1, 60000 < ref.flen ? 60000 : ref.flen, 0, 0, &rc);
    run_case("truncated to 60 KB (file)", &ref, 2, 60000 < ref.flen ? 60000 : ref.flen, 1, 0, &rc);
    stop_case("stop while the writer stalls mid-stream", &ref, 0);
    stop_case("stop with full rings and no consumer", &ref, 1);

    printf(g_fail ? "FAILED: %d check(s)\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
