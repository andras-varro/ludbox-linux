/*
 * vid_dec_lavc.c — see vid_dec_lavc.h.
 *
 * One thread, one loop, in this order on every pass:
 *   1. decoded pictures into free frame slots (sws_scale straight into the slot; the decoder is only fed when a slot is free)
 *   2. MP2 into PCM while the PCM ring holds less than the target (mono = (L+R)/2, cfg->pcm_cb or a clamp)
 *   3. the fd into the demuxer while BOTH packet queues are below their caps
 * Step 3 is independent of 1-2, so a skewed interleave only grows one queue (the old pl_mpeg MPEG-1 path stalled because
 * decoding audio was what drove its demuxer).  av_read_frame() is only called when the avio buffer holds bytes or the fd
 * is readable (or the last call yielded a packet, which may have left more in the demuxer), and the avio read callback
 * polls the fd in 100 ms slices that look at *stop, so a stall ends within that.
 *
 * No avformat_find_stream_info: with the mpegps demuxer the streams appear when their first packet does, and
 * find_stream_info would read until BOTH streams had parameters, i.e. across Jellyfin's ~10 s of audio skew, with no
 * stop check between its internal reads.  open() instead reads packets into the queues until the first video and first
 * audio packet were seen (bounded by bytes and time, as vid_dec_hw.c), then decodes the queued packets with throwaway
 * decoders to learn width, height, pixel format, frame rate and audio rate.  Those decoders are discarded and fresh ones
 * start from the queue head in run(), so no picture or audio frame is lost.
 *
 * Times: like vid_dec_hw.c, every pts is made relative to the first video packet that carries one (seconds);
 * audio uses the same base.  Audio frames take the pts of the packet they came from when it has one, and advance by
 * samples / rate otherwise.
 */
#define _GNU_SOURCE
#include "vid_dec_lavc.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libswscale/swscale.h>

#define IO_BUF     32768
#define POLL_MS    100
/* Jellyfin's PS carries audio ~10 s away from its video in byte order.  The video queue must hold that skew: 10 s at
 * 3 Mbit/s is 3.75 MB, so 6 MB leaves margin for a 4 Mbit stream or a 12 s skew. */
#define VQ_CAP     (6u << 20)
/* Audio bytes queued ahead: the same 10 s at 256 kbit/s MP2 is 320 KB; 1 MB is three times that. */
#define AQ_CAP     (1u << 20)
#define AUDIO_BLK  1152                   /* samples per MP2 frame */
#define PER_PASS   8                      /* packets demuxed per loop pass, so decoding is not starved by a long read burst */
#define AUDIO_WAIT_B  (8u << 20)          /* bytes read, at most, while open() waits for the first audio packet (it gives the rate) */
#define AUDIO_WAIT_US 5000000L            /* ... and the time it may wait */

typedef struct Pkt { struct Pkt *next; AVPacket *pk; } Pkt;
typedef struct { Pkt *head, *tail; size_t bytes; } Queue;

struct VidDecLavc {
    int               fd, at_end, vflushed, aflushed, last_got;
    unsigned          seen;                /* streams whose first packet was logged */
    AVCodecParserContext *vpar;            /* splits the demuxer's PES chunks into pictures (the mpegps demuxer is not probing, see open) */
    AVCodecContext   *vpctx;
    atomic_int       *stop;
    AVIOContext      *io;
    AVFormatContext  *ic;
    AVPacket         *rpk;
    int               vidx, aidx;
    AVRational        vtb, atb;
    Queue             vq, aq;
    int64_t           base;                /* first video pts in vtb units, INT64_MIN before */
    AVCodecContext   *vc, *ac;
    struct SwsContext *sws;
    int               sws_fmt;
    AVFrame          *vf, *af;
    uint8_t          *tmp;                 /* aligned XRGB scratch for a slot that is not 16-byte aligned */
    double            atime;
    VidDecInfo        info;
    VidDecStats       st;
};

static Logger *g_log;
void vid_dec_lavc_set_log(Logger *log) { g_log = log; }
#define LV_LOG(fmt, ...) do { if (g_log) LOG_INFO(g_log, "lavc: " fmt, ##__VA_ARGS__); } while (0)
#define LV_ERR(fmt, ...) do { if (g_log) LOG_ERROR(g_log, "lavc: " fmt, ##__VA_ARGS__); } while (0)

static long now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long)t.tv_sec * 1000000L + t.tv_nsec / 1000; }
static void amax(_Atomic long *a, long v) { if (v > atomic_load_explicit(a, memory_order_relaxed)) atomic_store_explicit(a, v, memory_order_relaxed); }
static int  stopped(const VidDecLavc *d) { return atomic_load_explicit(d->stop, memory_order_acquire); }
static void nap_ms(long ms) { struct timespec ts = { 0, ms * 1000000L }; nanosleep(&ts, NULL); }

static void q_push(Queue *q, AVPacket *src)
{
    Pkt *p = malloc(sizeof *p);
    AVPacket *pk = p ? av_packet_alloc() : NULL;
    if (!pk) { free(p); av_packet_unref(src); return; }
    av_packet_move_ref(pk, src);
    p->next = NULL; p->pk = pk;
    if (q->tail) q->tail->next = p; else q->head = p;
    q->tail = p; q->bytes += (size_t)pk->size;
}

static void q_pop(Queue *q)
{
    Pkt *p = q->head;
    if (!p) return;
    q->head = p->next;
    if (!q->head) q->tail = NULL;
    q->bytes -= (size_t)p->pk->size;
    av_packet_free(&p->pk);
    free(p);
}

static void q_free(Queue *q) { while (q->head) q_pop(q); }

/* avio read callback: the fd in 100 ms slices that look at *stop */
static int io_read(void *opaque, uint8_t *buf, int size)
{
    VidDecLavc *d = opaque;
    long t0 = now_us();
    for (;;) {
        if (stopped(d)) return AVERROR_EXIT;
        struct pollfd pf = { .fd = d->fd, .events = POLLIN };
        int r = poll(&pf, 1, POLL_MS);
        if (r < 0 && errno != EINTR) return AVERROR(EIO);
        if (r > 0) {
            ssize_t n = read(d->fd, buf, (size_t)size);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (n == 0) return AVERROR_EOF;
            if (n < 0) return AVERROR(EIO);
            atomic_fetch_add_explicit(&d->st.bytes_in, (long)n, memory_order_relaxed);
            amax(&d->st.dbg_wait_max_us, now_us() - t0);
            return (int)n;
        }
    }
}

/* classify the stream of a freshly demuxed packet; the mpegps demuxer creates streams on their first packet */
/* The video stream is declared by open() (the mpegps demuxer leaves an unprobed video stream at codec "none" and its own
 * probe never finished on Jellyfin's stream: measured, 5.5 MB read, no video packet).  Its packets are then raw PES chunks,
 * so a parser cuts them into pictures here, each carrying the pts of the chunk its first byte came from. */
static void push_video(VidDecLavc *d, AVPacket *p)
{
    const uint8_t *data = p->data;
    int size = p->size;
    while (size > 0) {
        uint8_t *out = NULL; int osz = 0;
        int used = av_parser_parse2(d->vpar, d->vpctx, &out, &osz, data, size, p->pts, p->dts, 0);
        if (used < 0) break;
        data += used; size -= used;
        if (osz > 0) {
            AVPacket *np = av_packet_alloc();
            if (!np) break;
            if (av_new_packet(np, osz) < 0) { av_packet_free(&np); break; }
            memcpy(np->data, out, (size_t)osz);
            np->pts = d->vpar->pts; np->dts = d->vpar->dts; np->stream_index = p->stream_index;
            q_push(&d->vq, np);
            av_packet_free(&np);
        }
        if (used == 0 && osz == 0) break;
    }
    av_packet_unref(p);
}

static void on_packet(VidDecLavc *d, AVPacket *p)
{
    const AVStream *st = d->ic->streams[p->stream_index];
    const AVCodecParameters *cp = st->codecpar;
    if (p->stream_index < 32 && !(d->seen & (1u << p->stream_index))) {
        d->seen |= 1u << p->stream_index;
        LV_LOG("stream %d first packet: type %d codec %s (%d), %d B, pts %lld", p->stream_index, (int)cp->codec_type,
               avcodec_get_name(cp->codec_id), (int)cp->codec_id, p->size, (long long)p->pts);
    }    if (d->vidx < 0 && cp->codec_type == AVMEDIA_TYPE_VIDEO
        && (cp->codec_id == AV_CODEC_ID_MPEG1VIDEO || cp->codec_id == AV_CODEC_ID_MPEG2VIDEO)) {
        d->vidx = p->stream_index; d->vtb = st->time_base;
    }
    if (d->aidx < 0 && cp->codec_type == AVMEDIA_TYPE_AUDIO
        && (cp->codec_id == AV_CODEC_ID_MP2 || cp->codec_id == AV_CODEC_ID_MP3)) {
        d->aidx = p->stream_index; d->atb = st->time_base;
    }
    if (p->stream_index == d->vidx) {
        if (d->base == INT64_MIN && p->pts != AV_NOPTS_VALUE) d->base = p->pts;
        push_video(d, p);
    } else if (p->stream_index == d->aidx) q_push(&d->aq, p);
    else av_packet_unref(p);
}

/* One demux step; waits at most wait_ms for the fd (sliced so stop is seen).  1 a packet, 0 nothing, -1 end */
static int read_some(VidDecLavc *d, int wait_ms)
{
    if (d->at_end) return -1;
    if (!d->last_got && d->io->buf_end - d->io->buf_ptr <= 0) {
        for (;;) {
            struct pollfd pf = { .fd = d->fd, .events = POLLIN };
            int slice = wait_ms > POLL_MS ? POLL_MS : wait_ms;
            int r = poll(&pf, 1, slice);
            if (r > 0 || (r < 0 && errno != EINTR)) break;
            wait_ms -= slice;
            if (wait_ms <= 0 || stopped(d)) return 0;
        }
    }
    int r = av_read_frame(d->ic, d->rpk);
    if (r >= 0) { d->last_got = 1; on_packet(d, d->rpk); return 1; }
    d->last_got = 0;
    if (stopped(d)) return 0;
    d->at_end = 1;                           /* EOF, or a read error: the same to the player */
    return -1;
}

static AVCodecContext *open_codec(const char *name, AVRational tb)
{
    const AVCodec *c = avcodec_find_decoder_by_name(name);
    AVCodecContext *x = c ? avcodec_alloc_context3(c) : NULL;
    if (!x) return NULL;
    x->thread_count = 1;
    x->pkt_timebase = tb;
    if (avcodec_open2(x, c, NULL) < 0) avcodec_free_context(&x);
    return x;
}

/* the packet after `last` in q (the head when last is NULL) */
static const Pkt *after(const Queue *q, const Pkt *last) { return last ? last->next : q->head; }

void vid_dec_lavc_close(VidDecLavc *d)
{
    if (!d) return;
    if (d->sws) sws_freeContext(d->sws);
    av_frame_free(&d->vf); av_frame_free(&d->af);
    av_free(d->tmp);
    avcodec_free_context(&d->vc); avcodec_free_context(&d->ac);
    q_free(&d->vq); q_free(&d->aq);
    av_packet_free(&d->rpk);
    if (d->vpar) av_parser_close(d->vpar);
    avcodec_free_context(&d->vpctx);
    if (d->ic) avformat_close_input(&d->ic);
    if (d->io) { av_freep(&d->io->buffer); avio_context_free(&d->io); }
    free(d);
}

int vid_dec_lavc_open(VidDecLavc **out, int fd, atomic_int *stop)
{
    *out = NULL;
    av_log_set_level(AV_LOG_ERROR);
    VidDecLavc *d = calloc(1, sizeof *d);
    if (!d) { LV_ERR("open: calloc failed"); return -1; }
    LV_LOG("open: fd %d, mpeg demuxer, no probe", fd);
    d->fd = fd; d->stop = stop; d->base = INT64_MIN; d->vidx = d->aidx = -1;
    uint8_t *iobuf = av_malloc(IO_BUF);
    d->rpk = av_packet_alloc();
    d->vf = av_frame_alloc(); d->af = av_frame_alloc();
    d->io = iobuf ? avio_alloc_context(iobuf, IO_BUF, 0, d, io_read, NULL, NULL) : NULL;
    if (!d->io || !d->rpk || !d->vf || !d->af) { LV_ERR("open: allocation failed (io %p rpk %p vf %p af %p)", (void *)d->io, (void *)d->rpk, (void *)d->vf, (void *)d->af); if (!d->io) av_free(iobuf); vid_dec_lavc_close(d); return -1; }
    d->ic = avformat_alloc_context();
    const AVInputFormat *fmt = av_find_input_format("mpeg");    /* no probing: the caller's stream is MPEG-PS */
    if (!d->ic || !fmt) { LV_ERR("open: no format context (%p) or no \"mpeg\" demuxer (%p)", (void *)d->ic, (const void *)fmt); vid_dec_lavc_close(d); return -1; }
    d->ic->pb = d->io;
    d->ic->flags |= AVFMT_FLAG_CUSTOM_IO;
    AVStream *vs = avformat_new_stream(d->ic, NULL);   /* mpegps matches a stream by id == start code, so it keeps this one */
    d->vpar = av_parser_init(AV_CODEC_ID_MPEG1VIDEO);
    const AVCodec *pc = avcodec_find_decoder(AV_CODEC_ID_MPEG1VIDEO);
    d->vpctx = pc ? avcodec_alloc_context3(pc) : NULL;
    if (!vs || !d->vpar || !d->vpctx) { LV_ERR("open: video stream/parser setup failed (%p %p %p)", (void *)vs, (void *)d->vpar, (void *)d->vpctx); vid_dec_lavc_close(d); return -1; }
    vs->id = 0x1e0; vs->time_base = (AVRational){ 1, 90000 };
    vs->codecpar->codec_type = AVMEDIA_TYPE_VIDEO; vs->codecpar->codec_id = AV_CODEC_ID_MPEG1VIDEO;
    int orc = avformat_open_input(&d->ic, NULL, fmt, NULL);
    if (orc < 0) {                                     /* a failed open frees ic */
        char eb[64]; av_strerror(orc, eb, sizeof eb);
        LV_ERR("open: avformat_open_input failed: %d (%s), %ld bytes read", orc, eb, atomic_load(&d->st.bytes_in));
        d->ic = NULL; vid_dec_lavc_close(d); return -1;
    }
    LV_LOG("open: demuxer open, reading packets for stream parameters");

    /* throwaway decoders over the queued packets: video for size / pixel format / frame rate, audio for the rate */
    AVCodecContext *pv = NULL, *pa = NULL;
    const Pkt *vcur = NULL, *acur = NULL;
    int vdone = 0, adone = 0, pix = AV_PIX_FMT_NONE;
    long t_open = now_us(), t_diag = t_open;
    int nvp = 0, vsend_err = 0, vrecv = 0;
    for (;;) {
        if (stopped(d)) { LV_LOG("open: stopped by caller after %ld bytes", atomic_load(&d->st.bytes_in)); goto fail; }
        while (!vdone && d->vidx >= 0 && after(&d->vq, vcur)) {
            vcur = after(&d->vq, vcur);
            if (!pv && !(pv = open_codec("mpeg1video", d->vtb))) { LV_ERR("open: cannot open mpeg1video decoder"); goto fail; }
            int srv = avcodec_send_packet(pv, vcur->pk); nvp++;
            if (srv < 0) { vsend_err = srv; continue; }
            vrecv = avcodec_receive_frame(pv, d->vf);
            if (vrecv == 0) {
                d->info.w = d->vf->width; d->info.h = d->vf->height; pix = d->vf->format;
                d->info.fps = pv->framerate.num > 0 && pv->framerate.den > 0 ? av_q2d(pv->framerate) : 0.0;
                d->info.sar_n = pv->sample_aspect_ratio.num > 0 ? pv->sample_aspect_ratio.num : 0; d->info.sar_d = pv->sample_aspect_ratio.num > 0 ? pv->sample_aspect_ratio.den : 0;
                av_frame_unref(d->vf); vdone = 1;
            }
        }
        while (!adone && d->aidx >= 0 && after(&d->aq, acur)) {
            acur = after(&d->aq, acur);
            if (!pa && !(pa = open_codec("mp2", d->atb))) { LV_ERR("open: cannot open mp2 decoder"); goto fail; }
            if (avcodec_send_packet(pa, acur->pk) < 0) continue;
            if (avcodec_receive_frame(pa, d->af) == 0) {
                d->info.audio_rate = d->af->sample_rate; d->info.has_audio = d->af->sample_rate > 0;
                av_frame_unref(d->af); adone = 1;
            }
        }
        int await_audio = !adone && !d->at_end
                          && atomic_load_explicit(&d->st.bytes_in, memory_order_relaxed) < (long)AUDIO_WAIT_B
                          && now_us() - t_open < AUDIO_WAIT_US && d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP;
        if (now_us() - t_diag >= 2000000L) {
            t_diag = now_us();
            LV_LOG("open: waiting %ld ms: %ld bytes read, vidx %d aidx %d, video pkts decoded %d (send err %d, recv %d), vq %zu B aq %zu B, at_end %d",
                   (t_diag - t_open) / 1000, atomic_load(&d->st.bytes_in), d->vidx, d->aidx, nvp, vsend_err, vrecv, d->vq.bytes, d->aq.bytes, d->at_end);
        }
        if (d->vq.bytes >= VQ_CAP || d->aq.bytes >= AQ_CAP) { LV_ERR("open: a queue is full with no picture decoded (vq %zu B aq %zu B)", d->vq.bytes, d->aq.bytes); break; }
        if (vdone && !await_audio) break;
        if (d->at_end) break;
        if (d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP) read_some(d, 5);
        else nap_ms(3);
    }
    if (pv) avcodec_free_context(&pv);
    if (pa) avcodec_free_context(&pa);
    if (!vdone) { LV_ERR("open: no video picture decoded (vidx %d aidx %d, vq %zu B aq %zu B, %ld bytes read, at_end %d, %ld ms)", d->vidx, d->aidx, d->vq.bytes, d->aq.bytes, atomic_load(&d->st.bytes_in), d->at_end, (now_us() - t_open) / 1000); vid_dec_lavc_close(d); return -1; }
    if (!adone) { d->info.has_audio = 0; d->info.audio_rate = 0; }
    d->vc = open_codec("mpeg1video", d->vtb);
    if (d->info.has_audio) {
        d->ac = open_codec("mp2", d->atb);
        if (!d->ac) { d->info.has_audio = 0; d->info.audio_rate = 0; }
    }
    d->sws_fmt = pix;
    d->sws = sws_getContext(d->info.w, d->info.h, (enum AVPixelFormat)pix, d->info.w, d->info.h, AV_PIX_FMT_BGR0,
                            SWS_POINT, NULL, NULL, NULL);
    if (!d->vc || !d->sws) { LV_ERR("open: video decoder %p or swscale %p failed (%dx%d fmt %d)", (void *)d->vc, (void *)d->sws, d->info.w, d->info.h, pix); vid_dec_lavc_close(d); return -1; }
    LV_LOG("open: ok %dx%d fmt %d fps %.2f audio %d Hz (%ld bytes, %ld ms)", d->info.w, d->info.h, pix, d->info.fps, d->info.audio_rate, atomic_load(&d->st.bytes_in), (now_us() - t_open) / 1000);
    *out = d;
    return 0;
fail:
    if (pv) avcodec_free_context(&pv);
    if (pa) avcodec_free_context(&pa);
    vid_dec_lavc_close(d);
    return -1;
}

const VidDecInfo  *vid_dec_lavc_info(const VidDecLavc *d)  { return &d->info; }
const VidDecStats *vid_dec_lavc_stats(const VidDecLavc *d) { return &d->st; }

static double ts_sec(const VidDecLavc *d, int64_t ts, AVRational tb)
{
    return (double)(ts - (d->base == INT64_MIN ? 0 : d->base)) * av_q2d(tb);
}

static int16_t clamp16(float x)
{
    float v = x * 32767.0f;
    return v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int16_t)v;
}

/* n samples from sample `off` of f as floats in -1..1 into l / r (mono sources: r = l; more than two channels: the first two).  0 ok, -1 unknown format */
static int split_lr(const AVFrame *f, int off, int n, float *l, float *r)
{
    int sc = f->ch_layout.nb_channels > 0 ? f->ch_layout.nb_channels : 1;
    int two = sc > 1;
    switch (f->format) {
    case AV_SAMPLE_FMT_S16: {
        const int16_t *s = (const int16_t *)f->extended_data[0] + (size_t)off * (size_t)sc;
        for (int i = 0; i < n; i++) { l[i] = s[i * sc] * (1.0f / 32768.0f); r[i] = two ? s[i * sc + 1] * (1.0f / 32768.0f) : l[i]; }
        return 0; }
    case AV_SAMPLE_FMT_S16P: {
        const int16_t *a = (const int16_t *)f->extended_data[0] + off, *b = two ? (const int16_t *)f->extended_data[1] + off : a;
        for (int i = 0; i < n; i++) { l[i] = a[i] * (1.0f / 32768.0f); r[i] = b[i] * (1.0f / 32768.0f); }
        return 0; }
    case AV_SAMPLE_FMT_FLT: {
        const float *s = (const float *)f->extended_data[0] + (size_t)off * (size_t)sc;
        for (int i = 0; i < n; i++) { l[i] = s[i * sc]; r[i] = two ? s[i * sc + 1] : l[i]; }
        return 0; }
    case AV_SAMPLE_FMT_FLTP: {
        const float *a = (const float *)f->extended_data[0] + off, *b = two ? (const float *)f->extended_data[1] + off : a;
        for (int i = 0; i < n; i++) { l[i] = a[i]; r[i] = b[i]; }
        return 0; }
    default: return -1;
    }
}

/* convert one decoded picture into the slot.  0 ok, -1 size change or conversion failure */
static int to_slot(VidDecLavc *d, const AVFrame *f, VidFrame *slot, const VidFrameRing *ring)
{
    if (f->width != ring->w || f->height != ring->h) return -1;
    if (f->format != d->sws_fmt) {
        d->sws = sws_getCachedContext(d->sws, f->width, f->height, (enum AVPixelFormat)f->format, f->width, f->height,
                                      AV_PIX_FMT_BGR0, SWS_POINT, NULL, NULL, NULL);
        d->sws_fmt = f->format;
        if (!d->sws) return -1;
    }
    /* swscale's NEON YUV->BGRA stores with vst4.8 [:128], which faults (SIGBUS) on a destination or stride that is not
     * 16-byte aligned; a ring slot comes from malloc (8-byte aligned on 32-bit ARM), so such a slot goes through an
     * aligned scratch picture and a row copy. */
    uint8_t *out = slot->y;
    int ostride = slot->ys;
    int copy = (((uintptr_t)slot->y | (uintptr_t)slot->ys) & 15) != 0;
    if (copy) {
        ostride = (f->width * 4 + 31) & ~31;
        if (!d->tmp && !(d->tmp = av_malloc((size_t)ostride * (size_t)f->height + 32))) return -1;
        out = d->tmp;
    }
    uint8_t *dst[4] = { out, NULL, NULL, NULL };
    int dstride[4] = { ostride, 0, 0, 0 };
    /* not compared with the height: the NEON YUV->BGRA wrapper in FFmpeg 6.1 returns 0, not the lines converted; only a negative is an error */
    if (sws_scale(d->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, dstride) < 0) return -1;
    if (copy)
        for (int y = 0; y < f->height; y++)
            memcpy(slot->y + (size_t)y * (size_t)slot->ys, out + (size_t)y * (size_t)ostride, (size_t)f->width * 4);
    return 0;
}

int vid_dec_lavc_run(VidDecLavc *d, VidFrameRing *frames, VidPcmRing *pcm, const VidDecCfg *cfg)
{
    int nch = cfg->out_channels;
    int audio = d->info.has_audio && pcm && d->ac;
    if ((nch != 1 && nch != 2) || (audio && pcm->nch != nch) || !frames || frames->fmt != VID_FMT_XRGB
        || frames->w != d->info.w || frames->h != d->info.h) {
        LV_ERR("run: bad config (nch %d, audio %d, pcm nch %d, ring %dx%d fmt %d vs picture %dx%d)", nch, audio, pcm ? pcm->nch : -1,
               frames ? frames->w : -1, frames ? frames->h : -1, frames ? (int)frames->fmt : -1, d->info.w, d->info.h);
        atomic_store(&d->st.state, VID_DEC_ERROR);
        return -1;
    }
    double target = (cfg->pcm_target_s > 0 ? cfg->pcm_target_s : 1.0) * d->info.audio_rate;
    double period = d->info.fps > 1.0 ? 1.0 / d->info.fps : 0.04, last_pts = -1.0, last_apts = 0;
    float   lb[AUDIO_BLK], rb[AUDIO_BLK], fbuf[AUDIO_BLK * 2];
    int16_t sbuf[AUDIO_BLK * 2];
    int aend = !audio, vend = 0, rc = 0;
    long last_vt = now_us(), gap_abl = 0, gap_rd0 = 0;

    atomic_store(&d->st.state, VID_DEC_RUNNING);
    for (;;) {
        if (stopped(d)) { rc = 1; break; }
        if (aend && vend) break;
        int worked = 0;

        /* 1. pictures out; the decoder is fed only while a slot is free */
        while (!vend) {
            VidFrame *slot = vid_fring_prod_slot(frames);
            if (!slot) break;
            int r = avcodec_receive_frame(d->vc, d->vf);
            if (r == AVERROR(EAGAIN)) {
                if (d->vq.head) {
                    avcodec_send_packet(d->vc, d->vq.head->pk);   /* a corrupt packet is dropped; the decoder carries on */
                    q_pop(&d->vq); worked = 1;
                } else if (d->at_end && !d->vflushed) { avcodec_send_packet(d->vc, NULL); d->vflushed = 1; }
                else break;
                continue;
            }
            if (r == AVERROR_EOF) { vend = 1; break; }
            if (r < 0) { LV_ERR("run: avcodec_receive_frame error %d", r); rc = -1; goto out; }
            if (to_slot(d, d->vf, slot, frames) < 0) { LV_ERR("run: to_slot failed (frame %dx%d fmt %d, ring %dx%d)", d->vf->width, d->vf->height, d->vf->format, frames->w, frames->h); rc = -1; goto out; }
            int64_t ts = d->vf->pts != AV_NOPTS_VALUE ? d->vf->pts : d->vf->best_effort_timestamp;
            double t = ts != AV_NOPTS_VALUE && d->base != INT64_MIN ? ts_sec(d, ts, d->vtb) : (last_pts >= 0 ? last_pts + period : 0.0);
            av_frame_unref(d->vf);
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

        /* 2. audio */
        while (!aend && (double)vid_pring_fill(pcm) < target && vid_pring_space(pcm) >= AUDIO_BLK) {
            int r = avcodec_receive_frame(d->ac, d->af);
            if (r == AVERROR(EAGAIN)) {
                if (d->aq.head) { avcodec_send_packet(d->ac, d->aq.head->pk); q_pop(&d->aq); worked = 1; }
                else if (d->at_end && !d->aflushed) { avcodec_send_packet(d->ac, NULL); d->aflushed = 1; }
                else break;
                continue;
            }
            if (r < 0) { aend = 1; break; }              /* EOF, or a failure: the picture plays on without sound */
            double t = d->af->pts != AV_NOPTS_VALUE && d->base != INT64_MIN ? ts_sec(d, d->af->pts, d->atb) : d->atime;
            int total = d->af->nb_samples;
            for (int off = 0; off < total; off += AUDIO_BLK) {
                int n = total - off < AUDIO_BLK ? total - off : AUDIO_BLK;
                if (split_lr(d->af, off, n, lb, rb) < 0) break;
                if (nch == 1) for (int i = 0; i < n; i++) fbuf[i] = (lb[i] + rb[i]) * 0.5f;
                else for (int i = 0; i < n; i++) { fbuf[2 * i] = lb[i]; fbuf[2 * i + 1] = rb[i]; }
                if (cfg->pcm_cb) cfg->pcm_cb(cfg->user, fbuf, n, sbuf);
                else for (int i = 0; i < n * nch; i++) sbuf[i] = clamp16(fbuf[i]);
                if (vid_pring_write(pcm, sbuf, (unsigned)n, t))
                    atomic_fetch_add_explicit(&d->st.pcm_frames, n, memory_order_relaxed);
                t += (double)n / (double)d->info.audio_rate;
            }
            d->atime = t; last_apts = t; gap_abl++;
            av_frame_unref(d->af);
            worked = 1;
        }

        /* 3. input */
        if (!d->at_end && d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP) {
            for (int i = 0; i < PER_PASS && d->vq.bytes < VQ_CAP && d->aq.bytes < AQ_CAP; i++) {
                int r = read_some(d, worked || i ? 0 : 5);
                if (r <= 0) break;
                worked = 1;
            }
        } else if (!worked) nap_ms(3);
    }
out:
    if (rc < 0) atomic_store(&d->st.state, VID_DEC_ERROR);
    else atomic_store(&d->st.state, rc == 1 ? VID_DEC_STOPPED : VID_DEC_EOF);
    return rc;
}
