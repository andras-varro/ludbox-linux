/*
 * vid_dec_hw.c — see vid_dec_hw.h.
 *
 * One thread, one loop, in this order on every pass:
 *   1. decoded pictures out of the V4L2 decoder into free frame slots (one memcpy of the visible rows each)
 *   2. queued H.264 access units into free decoder input buffers
 *   3. MP2 into PCM while the PCM ring holds less than the target (as vid_dec_lavc.c: mono = (L+R)/2, cfg->pcm_cb or a clamp)
 *   4. the fd into the demuxer while BOTH queues are below their caps
 * Step 4 is independent of 1-3, so a skewed interleave only grows one queue; the caps are large enough for any skew a
 * muxer produces (the MPEG-1 path stalled because decoding audio was what drove its demuxer).  Nothing waits for long:
 * with nothing to do the loop polls the fd for 5 ms or sleeps 3 ms.
 *
 * Times: like pl_mpeg, every pts is made relative to the first video PES (seconds).  Audio frames take the pts of the PES
 * they start in when the PES is frame-aligned, and advance by 1152 / rate otherwise.
 */
#define _GNU_SOURCE
#include "vid_dec_hw.h"
#include "vid_ts.h"
#include "vid_v4l2.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "pl_mpeg.h"                 /* declarations only; vid_mp2.c holds the implementation */
#include "vid_sps.h"
#pragma GCC diagnostic pop

#define READ_MAX   65536
#define POLL_MS    100
#define VQ_CAP     (16u << 20)       /* video bytes queued ahead: ~20 s at 6 Mbit/s */
#define AQ_CAP     (2u << 20)        /* audio bytes queued ahead: ~60 s of 256 kbit/s MP2 */
#define AUDIO_BLK  PLM_AUDIO_SAMPLES_PER_FRAME
#define OPEN_PES   8                 /* video PES to see in open() for the frame period */
#define AUDIO_WAIT_B  (8u << 20)     /* bytes read, at most, while open() waits for the first audio PES (it gives the rate) */
#define AUDIO_WAIT_US 5000000L       /* ... and the time it may wait */

typedef struct Pkt { struct Pkt *next; int64_t pts; size_t len; uint8_t data[]; } Pkt;
typedef struct { Pkt *head, *tail; size_t bytes; long n; } Queue;

struct VidDecHw {
    int          fd, at_end, flushed;
    atomic_int  *stop;
    VidTs       *ts;
    VidV4l2     *v4;
    Queue        vq, aq;
    int64_t      base;               /* first video pts (90 kHz), -1 before */
    int          sar_done, sar_tries;
    int64_t      vpts[OPEN_PES]; int nvpts;
    plm_buffer_t *abuf;
    plm_audio_t  *adec;
    double       atime, inv_rate;
    long         vdrop;
    VidDecInfo   info;
    VidDecStats  st;
    uint8_t      rd[READ_MAX];
};

static long now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long)t.tv_sec * 1000000L + t.tv_nsec / 1000; }
static void amax(_Atomic long *a, long v) { if (v > atomic_load_explicit(a, memory_order_relaxed)) atomic_store_explicit(a, v, memory_order_relaxed); }
static int  stopped(const VidDecHw *d) { return atomic_load_explicit(d->stop, memory_order_acquire); }
static void nap_ms(long ms) { struct timespec ts = { 0, ms * 1000000L }; nanosleep(&ts, NULL); }

static void q_push(Queue *q, const uint8_t *data, size_t len, int64_t pts)
{
    Pkt *p = malloc(sizeof *p + len);
    if (!p) return;
    p->next = NULL; p->pts = pts; p->len = len; memcpy(p->data, data, len);
    if (q->tail) q->tail->next = p; else q->head = p;
    q->tail = p; q->bytes += len; q->n++;
}

static void q_pop(Queue *q)
{
    Pkt *p = q->head;
    if (!p) return;
    q->head = p->next;
    if (!q->head) q->tail = NULL;
    q->bytes -= p->len; q->n--;
    free(p);
}

static void q_free(Queue *q) { while (q->head) q_pop(q); }

/* sample rate of the first MPEG audio frame header in buf, 0 when none */
static int mp2_rate(const uint8_t *b, size_t n)
{
    static const int sr[3] = { 44100, 48000, 32000 };
    for (size_t i = 0; i + 3 < n; i++) {
        if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) continue;
        int ver = (b[i + 1] >> 3) & 3, idx = (b[i + 2] >> 2) & 3;
        if (idx == 3 || ver == 1) continue;
        return ver == 3 ? sr[idx] : sr[idx] >> 1;
    }
    return 0;
}

static void on_pes(void *u, const VidTsPes *p)
{
    VidDecHw *d = u;
    if (p->kind == VID_TS_VIDEO && p->codec == VID_TS_CODEC_H264) {
        if (d->base < 0 && p->pts >= 0) d->base = p->pts;
        if (d->nvpts < OPEN_PES && p->pts >= 0) d->vpts[d->nvpts++] = p->pts;
        if (!d->sar_done) {   /* the sample aspect ratio is in the SPS, which leads the first picture; the hardware decoder reports the stored size only */
            int sn, sd;
            if (vid_sps_sar(p->data, p->len, &sn, &sd)) { d->info.sar_n = sn; d->info.sar_d = sd; d->sar_done = 1; }
            else if (++d->sar_tries >= 8) d->sar_done = 1;
        }
        q_push(&d->vq, p->data, p->len, p->pts);
    } else if (p->kind == VID_TS_AUDIO && p->codec == VID_TS_CODEC_MP2) {
        if (!d->info.audio_rate) d->info.audio_rate = mp2_rate(p->data, p->len);
        q_push(&d->aq, p->data, p->len, p->pts);
    }
}

/* one read of the fd into the demuxer; wait at most wait_ms (sliced so stop is seen).  1 read, 0 nothing, -1 end */
static int read_some(VidDecHw *d, int wait_ms)
{
    if (d->at_end) return -1;
    for (;;) {
        struct pollfd pf = { .fd = d->fd, .events = POLLIN };
        int slice = wait_ms > POLL_MS ? POLL_MS : wait_ms;
        long t0 = now_us();
        int r = poll(&pf, 1, slice);
        if (r < 0 && errno != EINTR) break;
        if (r > 0) {
            ssize_t n = read(d->fd, d->rd, sizeof d->rd);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) return 0;
            if (n <= 0) break;
            atomic_fetch_add_explicit(&d->st.bytes_in, (long)n, memory_order_relaxed);
            amax(&d->st.dbg_wait_max_us, now_us() - t0);
            vid_ts_feed(d->ts, d->rd, (size_t)n);
            return 1;
        }
        wait_ms -= slice;
        if (wait_ms <= 0 || stopped(d)) return 0;
    }
    d->at_end = 1;
    if (!d->flushed) { vid_ts_flush(d->ts); d->flushed = 1; }
    return -1;
}

/* queued access units into free decoder input buffers.  0 ok, -1 decoder error */
static int feed_video(VidDecHw *d, int *worked)
{
    while (d->vq.head) {
        Pkt *p = d->vq.head;
        int r = vid_v4l2_queue(d->v4, p->data, p->len, p->pts);
        if (r == 0) break;
        if (r == -1) return -1;
        if (r == -2) d->vdrop++;
        q_pop(&d->vq);
        *worked = 1;
    }
    return 0;
}

int vid_dec_hw_open(VidDecHw **out, int fd, atomic_int *stop)
{
    *out = NULL;
    VidDecHw *d = calloc(1, sizeof *d);
    if (!d) return -1;
    d->fd = fd; d->stop = stop; d->base = -1;
    d->ts = vid_ts_new(on_pes, d);
    d->v4 = vid_v4l2_open();
    if (!d->ts || !d->v4) { vid_dec_hw_close(d); return -1; }

    /* until the decoder knows the size, and enough video PES were seen for the frame period (or the stream ended) */
    int w = 0, h = 0;
    long t_open = now_us();
    for (;;) {
        if (stopped(d)) { vid_dec_hw_close(d); return -1; }
        int worked = 0;
        if (feed_video(d, &worked) < 0 || vid_v4l2_pump(d->v4, 0) < 0) { vid_dec_hw_close(d); return -1; }
        int sized = vid_v4l2_size(d->v4, &w, &h);
        /* the PMT names an MP2 stream but its first PES (Jellyfin muxes audio ~0.8 s behind video) has not arrived: no rate yet, so keep reading, bounded */
        int await_audio = vid_ts_codec(d->ts, VID_TS_AUDIO) == VID_TS_CODEC_MP2 && !d->info.audio_rate && !d->at_end
                          && atomic_load_explicit(&d->st.bytes_in, memory_order_relaxed) < (long)AUDIO_WAIT_B && now_us() - t_open < AUDIO_WAIT_US && d->vq.bytes < VQ_CAP;
        if (sized && (d->nvpts >= OPEN_PES || d->at_end) && !await_audio) break;
        if (d->at_end && !d->vq.head) {
            if (!sized) { vid_v4l2_eos(d->v4); vid_v4l2_pump(d->v4, 200); if (vid_v4l2_size(d->v4, &w, &h)) break; }
            vid_dec_hw_close(d); return -1;
        }
        if (d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP) { if (read_some(d, worked ? 0 : 5) == 0 && !worked) vid_v4l2_pump(d->v4, 0); }
        else if (!worked) nap_ms(3);
    }

    /* frame period: the smallest positive gap between the first PES pts (B-frames arrive out of order) */
    int64_t best = 0;
    for (int i = 0; i < d->nvpts; i++)
        for (int j = 0; j < d->nvpts; j++) {
            int64_t g = d->vpts[i] - d->vpts[j];
            if (g > 0 && (best == 0 || g < best)) best = g;
        }
    d->info.w = w; d->info.h = h;
    d->info.fps = best > 0 ? 90000.0 / (double)best : 0.0;
    d->info.has_audio = vid_ts_codec(d->ts, VID_TS_AUDIO) == VID_TS_CODEC_MP2 && d->info.audio_rate > 0;
    if (!d->info.has_audio) d->info.audio_rate = 0;
    else {
        d->abuf = plm_buffer_create_with_capacity(64 * 1024);
        d->adec = d->abuf ? plm_audio_create_with_buffer(d->abuf, 1) : NULL;
        if (!d->adec) {
            if (d->abuf) plm_buffer_destroy(d->abuf);
            d->abuf = NULL; d->info.has_audio = 0; d->info.audio_rate = 0;
        }
        d->inv_rate = d->info.has_audio ? (double)AUDIO_BLK / (double)d->info.audio_rate : 0.0;
    }
    *out = d;
    return 0;
}

const VidDecInfo  *vid_dec_hw_info(const VidDecHw *d)  { return &d->info; }
const VidDecStats *vid_dec_hw_stats(const VidDecHw *d) { return &d->st; }

void vid_dec_hw_close(VidDecHw *d)
{
    if (!d) return;
    if (d->v4) vid_v4l2_close(d->v4);
    if (d->ts) vid_ts_free(d->ts);
    if (d->adec) plm_audio_destroy(d->adec);   /* owns abuf */
    q_free(&d->vq); q_free(&d->aq);
    free(d);
}

static int16_t clamp16(float x)
{
    float v = x * 32767.0f;
    return v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int16_t)v;
}

/* one decoded MP2 frame, feeding queued PES into plm's buffer as needed.  1 decoded, 0 needs more input */
static plm_samples_t *audio_frame(VidDecHw *d, double *t)
{
    for (;;) {
        plm_samples_t *s = plm_audio_decode(d->adec);
        if (s) { *t = d->atime; d->atime += d->inv_rate; return s; }
        Pkt *p = d->aq.head;
        if (!p) return NULL;
        if (p->pts >= 0 && d->base >= 0 && plm_buffer_get_remaining(d->abuf) < 4)
            d->atime = (double)(p->pts - d->base) * (1.0 / 90000.0);
        plm_buffer_write(d->abuf, p->data, p->len);
        q_pop(&d->aq);
    }
}

int vid_dec_hw_run(VidDecHw *d, VidFrameRing *frames, VidPcmRing *pcm, const VidDecCfg *cfg)
{
    int nch = cfg->out_channels;
    int audio = d->info.has_audio && pcm;
    if ((nch != 1 && nch != 2) || (audio && pcm->nch != nch) || !frames || frames->fmt != VID_FMT_XRGB
        || frames->w != d->info.w || frames->h != d->info.h) {
        atomic_store(&d->st.state, VID_DEC_ERROR);
        return -1;
    }
    double target = (cfg->pcm_target_s > 0 ? cfg->pcm_target_s : 1.0) * d->info.audio_rate;
    double period = d->info.fps > 1.0 ? 1.0 / d->info.fps : 0.04, last_pts = -1.0, last_apts = 0;
    float   fbuf[AUDIO_BLK * 2];
    int16_t sbuf[AUDIO_BLK * 2];
    int aend = !audio, vend = 0, rc = 0;
    long last_vt = now_us(), gap_abl = 0, gap_rd0 = 0;
    size_t row = (size_t)d->info.w * 4;

    atomic_store(&d->st.state, VID_DEC_RUNNING);
    for (;;) {
        if (stopped(d)) { rc = 1; break; }
        if (aend && vend) break;
        int worked = 0;
        if (vid_v4l2_pump(d->v4, 0) < 0) { rc = -1; break; }
        if (vid_v4l2_resized(d->v4)) {
            int w, h;
            if (!vid_v4l2_size(d->v4, &w, &h) || w != frames->w || h != frames->h) { rc = -1; break; }
        }

        /* 1. pictures out */
        while (!vend) {
            VidFrame *slot = vid_fring_prod_slot(frames);
            if (!slot) break;
            VidV4l2Frame f;
            int r = vid_v4l2_get(d->v4, &f);
            if (r == 0) break;
            if (r == 2) { vend = 1; break; }
            if (r < 0) { rc = -1; goto out; }
            int rows = f.h < frames->h ? f.h : frames->h;
            size_t n = (size_t)(f.w < frames->w ? f.w : frames->w) * 4;
            for (int y = 0; y < rows; y++) memcpy(slot->y + (size_t)y * row, f.data + (size_t)y * (size_t)f.stride, n);
            vid_v4l2_release(d->v4, &f);
            double t = f.pts >= 0 ? f.pts - (double)d->base * (1.0 / 90000.0) : (last_pts >= 0 ? last_pts + period : 0.0);
            slot->pts = t; last_pts = t;
            vid_fring_prod_commit(frames);
            atomic_fetch_add_explicit(&d->st.frames, 1, memory_order_relaxed);
            long tn = now_us(), gap = tn - last_vt;
            if (gap > atomic_load_explicit(&d->st.dbg_vgap_max_us, memory_order_relaxed)) {
                long rd = atomic_load_explicit(&d->st.bytes_in, memory_order_relaxed);
                atomic_store(&d->st.dbg_vgap_max_us, gap);
                atomic_store(&d->st.dbg_gap_skew_ms, (long)((last_apts - t) * 1000.0));
                atomic_store(&d->st.dbg_gap_pcm_ms, audio ? (long)(vid_pring_fill(pcm) * 1000.0 / d->info.audio_rate) : 0);
                atomic_store(&d->st.dbg_gap_abl, gap_abl);
                atomic_store(&d->st.dbg_gap_rd_kb, (rd - gap_rd0) / 1024);
            }
            last_vt = tn; gap_abl = 0; gap_rd0 = atomic_load_explicit(&d->st.bytes_in, memory_order_relaxed);
            amax(&d->st.dbg_vbuf_max_kb, (long)(d->vq.bytes >> 10));   /* here: the video queue ahead of the decoder */
            worked = 1;
        }

        /* 2. access units in; at the end of the input, drain the decoder */
        if (feed_video(d, &worked) < 0) { rc = -1; break; }
        if (d->at_end && !d->vq.head) vid_v4l2_eos(d->v4);

        /* 3. audio */
        while (!aend && (double)vid_pring_fill(pcm) < target && vid_pring_space(pcm) >= AUDIO_BLK) {
            double t;
            plm_samples_t *s = audio_frame(d, &t);
            if (!s) { if (d->at_end) aend = 1; break; }
            int n = (int)s->count;
            if (n > AUDIO_BLK) n = AUDIO_BLK;
            if (nch == 1) for (int i = 0; i < n; i++) fbuf[i] = (s->interleaved[2 * i] + s->interleaved[2 * i + 1]) * 0.5f;
            else memcpy(fbuf, s->interleaved, (size_t)n * 2 * sizeof(float));
            if (cfg->pcm_cb) cfg->pcm_cb(cfg->user, fbuf, n, sbuf);
            else for (int i = 0; i < n * nch; i++) sbuf[i] = clamp16(fbuf[i]);
            if (vid_pring_write(pcm, sbuf, (unsigned)n, t))
                atomic_fetch_add_explicit(&d->st.pcm_frames, n, memory_order_relaxed);
            last_apts = t; gap_abl++;
            worked = 1;
        }

        /* 4. input */
        if (!d->at_end && d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP) {
            if (read_some(d, worked ? 0 : 5) > 0) worked = 1;
        } else if (!worked) nap_ms(3);
    }
out:
    if (rc < 0) atomic_store(&d->st.state, VID_DEC_ERROR);
    else atomic_store(&d->st.state, rc == 1 ? VID_DEC_STOPPED : VID_DEC_EOF);
    return rc;
}
