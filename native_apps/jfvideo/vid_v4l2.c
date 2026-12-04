/* vid_v4l2.c — see vid_v4l2.h. */
#define _GNU_SOURCE
#include "vid_v4l2.h"

#ifndef __linux__
int vid_v4l2_available(void) { return 0; }
VidV4l2 *vid_v4l2_open(void) { return NULL; }
void vid_v4l2_close(VidV4l2 *v) { (void)v; }
int vid_v4l2_queue(VidV4l2 *v, const uint8_t *d, size_t n, int64_t p) { (void)v; (void)d; (void)n; (void)p; return -1; }
int vid_v4l2_pump(VidV4l2 *v, int t) { (void)v; (void)t; return -1; }
int vid_v4l2_size(VidV4l2 *v, int *w, int *h) { (void)v; (void)w; (void)h; return 0; }
int vid_v4l2_resized(const VidV4l2 *v) { (void)v; return 0; }
int vid_v4l2_get(VidV4l2 *v, VidV4l2Frame *f) { (void)v; (void)f; return -1; }
void vid_v4l2_release(VidV4l2 *v, const VidV4l2Frame *f) { (void)v; (void)f; }
void vid_v4l2_eos(VidV4l2 *v) { (void)v; }
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/dma-buf.h>
#include <linux/videodev2.h>

/* the cross toolchain's headers lack linux/dma-heap.h */
struct heap_alloc { unsigned long long len; unsigned fd; unsigned fd_flags; unsigned long long heap_flags; };
#define HEAP_ALLOC _IOWR(0x48, 0x0, struct heap_alloc)

#define DEV_SCAN  64                 /* /dev/video0..63: the decoder is found by what it does, not by its node number */
#define HEAP_PATH "/dev/dma_heap/linux,cma"
#define OT V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE
#define CT V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE
#define NOUT   4
#define OUT_SZ (1u << 20)
#define MAXCAP 5
#define PIX_BGRX v4l2_fourcc('B', 'G', 'R', '4')

struct VidV4l2 {
    int fd, heap;
    void *om[NOUT]; size_t osz[NOUT]; int ofree[NOUT];
    int ncap, gen, cap_on, have_size, resized, eos_sent, last;
    int cfd[MAXCAP]; void *cm[MAXCAP]; size_t csz[MAXCAP];
    int w, h, stride, left, top;
};

static int xioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR);
    return r;
}

static int heap_alloc(int heap, size_t len, int *fd, void **map)
{
    struct heap_alloc a; memset(&a, 0, sizeof a);
    a.len = len; a.fd_flags = O_RDWR | O_CLOEXEC;
    if (xioctl(heap, HEAP_ALLOC, &a) < 0) return -1;
    void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, (int)a.fd, 0);
    if (m == MAP_FAILED) { close((int)a.fd); return -1; }
    *fd = (int)a.fd; *map = m;
    return 0;
}

static int has_fmt(int fd, int type, unsigned fcc)
{
    for (unsigned i = 0;; i++) {
        struct v4l2_fmtdesc d; memset(&d, 0, sizeof d); d.type = (unsigned)type; d.index = i;
        if (xioctl(fd, VIDIOC_ENUM_FMT, &d) < 0) return 0;
        if (d.pixelformat == fcc) return 1;
    }
}

static char dev_path[32];   /* the node probe() found; empty when none */

/* A stateful M2M decoder takes H.264 on OUTPUT and gives BGRX on CAPTURE. device_caps describes this node;
 * capabilities describes the whole driver, and one driver can expose a decoder, an encoder and an ISP. */
static int is_decoder(int fd)
{
    struct v4l2_capability cap; memset(&cap, 0, sizeof cap);
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap) < 0) return 0;
    unsigned caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    return (caps & V4L2_CAP_VIDEO_M2M_MPLANE) && has_fmt(fd, OT, V4L2_PIX_FMT_H264) && has_fmt(fd, CT, PIX_BGRX);
}

static int probe(void)
{
    int hp = open(HEAP_PATH, O_RDWR | O_CLOEXEC), ok = 0;
    if (hp < 0) return 0;
    int bfd; void *m;
    if (heap_alloc(hp, 1 << 16, &bfd, &m) == 0) { munmap(m, 1 << 16); close(bfd); ok = 1; }
    close(hp);
    if (!ok) return 0;
    for (int i = 0; i < DEV_SCAN; i++) {
        char path[32];
        snprintf(path, sizeof path, "/dev/video%d", i);
        int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        int dec = is_decoder(fd);
        close(fd);
        if (dec) { memcpy(dev_path, path, sizeof dev_path); return 1; }
    }
    return 0;
}

int vid_v4l2_available(void)
{
    static int cached = -1;
    if (cached < 0) cached = probe();
    return cached;
}

static void cap_free(VidV4l2 *v)
{
    int t = CT;
    if (v->cap_on) { xioctl(v->fd, VIDIOC_STREAMOFF, &t); v->cap_on = 0; }
    for (int i = 0; i < MAXCAP; i++) {
        if (v->cm[i]) munmap(v->cm[i], v->csz[i]);
        if (v->cfd[i] >= 0) close(v->cfd[i]);
        v->cm[i] = NULL; v->cfd[i] = -1;
    }
    if (v->ncap) {
        struct v4l2_requestbuffers rb; memset(&rb, 0, sizeof rb);
        rb.type = CT; rb.memory = V4L2_MEMORY_DMABUF;
        xioctl(v->fd, VIDIOC_REQBUFS, &rb);
    }
    v->ncap = 0;
}

static int qcap(VidV4l2 *v, int i)
{
    struct v4l2_plane p; struct v4l2_buffer b;
    memset(&p, 0, sizeof p); memset(&b, 0, sizeof b);
    b.type = CT; b.memory = V4L2_MEMORY_DMABUF; b.index = (unsigned)i; b.m.planes = &p; b.length = 1;
    p.m.fd = v->cfd[i]; p.length = (unsigned)v->csz[i];
    return xioctl(v->fd, VIDIOC_QBUF, &b);
}

/* first setup and every later source change: read the size, ask for BGR4, allocate and queue the buffers */
static int cap_setup(VidV4l2 *v)
{
    if (v->have_size) { v->resized = 1; v->last = 0; }
    cap_free(v); v->gen++;
    struct v4l2_format fm; memset(&fm, 0, sizeof fm); fm.type = CT;
    if (xioctl(v->fd, VIDIOC_G_FMT, &fm) < 0) return -1;
    fm.fmt.pix_mp.pixelformat = PIX_BGRX;
    if (xioctl(v->fd, VIDIOC_S_FMT, &fm) < 0 || fm.fmt.pix_mp.pixelformat != PIX_BGRX) return -1;
    v->stride = (int)fm.fmt.pix_mp.plane_fmt[0].bytesperline;
    size_t isz = fm.fmt.pix_mp.plane_fmt[0].sizeimage;
    v->w = (int)fm.fmt.pix_mp.width; v->h = (int)fm.fmt.pix_mp.height; v->left = v->top = 0;
    struct v4l2_selection sel; memset(&sel, 0, sizeof sel);
    sel.type = V4L2_BUF_TYPE_VIDEO_CAPTURE; sel.target = V4L2_SEL_TGT_COMPOSE;
    if (xioctl(v->fd, VIDIOC_G_SELECTION, &sel) == 0 && sel.r.width > 0 && sel.r.height > 0) {
        v->w = (int)sel.r.width; v->h = (int)sel.r.height; v->left = sel.r.left; v->top = sel.r.top;
    }
    struct v4l2_control ctl; memset(&ctl, 0, sizeof ctl); ctl.id = V4L2_CID_MIN_BUFFERS_FOR_CAPTURE;
    int minb = xioctl(v->fd, VIDIOC_G_CTRL, &ctl) == 0 ? ctl.value : 1;
    int want = minb + 3 > MAXCAP ? MAXCAP : minb + 3;      /* CMA is 64 MiB: 1920x1088 BGR4 is 8.4 MB a buffer */
    if (want < minb + 1) return -1;
    struct v4l2_requestbuffers rb; memset(&rb, 0, sizeof rb);
    rb.type = CT; rb.memory = V4L2_MEMORY_DMABUF; rb.count = (unsigned)want;
    if (xioctl(v->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 1 || rb.count > MAXCAP) return -1;
    v->ncap = (int)rb.count;
    for (int i = 0; i < v->ncap; i++) {
        v->csz[i] = isz;
        if (heap_alloc(v->heap, isz, &v->cfd[i], &v->cm[i]) < 0 || qcap(v, i) < 0) { cap_free(v); return -1; }
    }
    int t = CT;
    if (xioctl(v->fd, VIDIOC_STREAMON, &t) < 0) { cap_free(v); return -1; }
    v->cap_on = 1; v->have_size = 1;
    return 0;
}

void vid_v4l2_close(VidV4l2 *v)
{
    if (!v) return;
    if (v->fd >= 0) {
        cap_free(v);
        int t = OT; xioctl(v->fd, VIDIOC_STREAMOFF, &t);
    }
    for (int i = 0; i < NOUT; i++) if (v->om[i]) munmap(v->om[i], v->osz[i]);
    if (v->fd >= 0) close(v->fd);
    if (v->heap >= 0) close(v->heap);
    free(v);
}

VidV4l2 *vid_v4l2_open(void)
{
    if (!vid_v4l2_available()) return NULL;
    VidV4l2 *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->fd = open(dev_path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    v->heap = open(HEAP_PATH, O_RDWR | O_CLOEXEC);
    for (int i = 0; i < MAXCAP; i++) v->cfd[i] = -1;
    if (v->fd < 0 || v->heap < 0) { vid_v4l2_close(v); return NULL; }
    struct v4l2_format fm; memset(&fm, 0, sizeof fm);
    fm.type = OT; fm.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_H264; fm.fmt.pix_mp.width = 1920; fm.fmt.pix_mp.height = 1080;
    fm.fmt.pix_mp.num_planes = 1; fm.fmt.pix_mp.plane_fmt[0].sizeimage = OUT_SZ;
    struct v4l2_requestbuffers rb; memset(&rb, 0, sizeof rb);
    rb.type = OT; rb.memory = V4L2_MEMORY_MMAP; rb.count = NOUT;
    if (xioctl(v->fd, VIDIOC_S_FMT, &fm) < 0 || xioctl(v->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 1 || rb.count > NOUT) {
        vid_v4l2_close(v); return NULL;
    }
    for (int i = 0; i < (int)rb.count; i++) {
        struct v4l2_plane p; struct v4l2_buffer b;
        memset(&p, 0, sizeof p); memset(&b, 0, sizeof b);
        b.type = OT; b.memory = V4L2_MEMORY_MMAP; b.index = (unsigned)i; b.m.planes = &p; b.length = 1;
        if (xioctl(v->fd, VIDIOC_QUERYBUF, &b) < 0) { vid_v4l2_close(v); return NULL; }
        void *m = mmap(NULL, p.length, PROT_READ | PROT_WRITE, MAP_SHARED, v->fd, p.m.mem_offset);
        if (m == MAP_FAILED) { vid_v4l2_close(v); return NULL; }
        v->om[i] = m; v->osz[i] = p.length; v->ofree[i] = 1;
    }
    struct v4l2_event_subscription es; memset(&es, 0, sizeof es); es.type = V4L2_EVENT_SOURCE_CHANGE;
    int t = OT;
    if (xioctl(v->fd, VIDIOC_SUBSCRIBE_EVENT, &es) < 0 || xioctl(v->fd, VIDIOC_STREAMON, &t) < 0) { vid_v4l2_close(v); return NULL; }
    return v;
}

int vid_v4l2_queue(VidV4l2 *v, const uint8_t *data, size_t len, int64_t pts90)
{
    if (len == 0) return 1;
    for (int i = 0; i < NOUT; i++) {
        if (!v->om[i] || !v->ofree[i]) continue;
        if (len > v->osz[i]) return -2;
        memcpy(v->om[i], data, len);
        struct v4l2_plane p; struct v4l2_buffer b;
        memset(&p, 0, sizeof p); memset(&b, 0, sizeof b);
        p.bytesused = (unsigned)len;
        b.type = OT; b.memory = V4L2_MEMORY_MMAP; b.index = (unsigned)i; b.m.planes = &p; b.length = 1;
        /* 33-bit 90 kHz pts as seconds + microseconds: division by constants only */
        if (pts90 >= 0) { b.timestamp.tv_sec = (long)(pts90 / 1000000); b.timestamp.tv_usec = (long)(pts90 % 1000000); }
        else b.timestamp.tv_sec = -1;
        if (xioctl(v->fd, VIDIOC_QBUF, &b) < 0) return -1;
        v->ofree[i] = 0;
        return 1;
    }
    return 0;
}

int vid_v4l2_pump(VidV4l2 *v, int timeout_ms)
{
    struct pollfd pf = { .fd = v->fd, .events = POLLIN | POLLOUT | POLLPRI };
    if (timeout_ms >= 0 && poll(&pf, 1, timeout_ms) < 0 && errno != EINTR) return -1;
    struct v4l2_event ev;
    while (xioctl(v->fd, VIDIOC_DQEVENT, &ev) == 0)
        if (ev.type == V4L2_EVENT_SOURCE_CHANGE && cap_setup(v) < 0) return -1;
    for (;;) {
        struct v4l2_plane p; struct v4l2_buffer b;
        memset(&p, 0, sizeof p); memset(&b, 0, sizeof b);
        b.type = OT; b.memory = V4L2_MEMORY_MMAP; b.m.planes = &p; b.length = 1;
        if (xioctl(v->fd, VIDIOC_DQBUF, &b) < 0) break;
        if (b.index < NOUT) v->ofree[b.index] = 1;
    }
    return 0;
}

int vid_v4l2_size(VidV4l2 *v, int *w, int *h)
{
    if (!v->have_size) return 0;
    *w = v->w; *h = v->h;
    return 1;
}

int vid_v4l2_resized(const VidV4l2 *v) { return v->resized; }

int vid_v4l2_get(VidV4l2 *v, VidV4l2Frame *f)
{
    if (v->last) return 2;
    if (!v->cap_on) return 0;
    for (;;) {
        struct v4l2_plane p; struct v4l2_buffer b;
        memset(&p, 0, sizeof p); memset(&b, 0, sizeof b);
        b.type = CT; b.memory = V4L2_MEMORY_DMABUF; b.m.planes = &p; b.length = 1;
        if (xioctl(v->fd, VIDIOC_DQBUF, &b) < 0) return errno == EAGAIN ? 0 : -1;
        if (b.index >= (unsigned)v->ncap) return -1;
        int last = (b.flags & V4L2_BUF_FLAG_LAST) != 0;
        if (p.bytesused == 0 || (b.flags & V4L2_BUF_FLAG_ERROR)) {
            if (last) { v->last = 1; return 2; }
            if (qcap(v, (int)b.index) < 0) return -1;
            continue;
        }
        struct dma_buf_sync s = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
        xioctl(v->cfd[b.index], DMA_BUF_IOCTL_SYNC, &s);
        f->data = (const uint8_t *)v->cm[b.index] + (size_t)v->top * (size_t)v->stride + (size_t)v->left * 4;
        f->stride = v->stride; f->w = v->w; f->h = v->h;
        f->pts = b.timestamp.tv_sec < 0 ? -1.0 : ((double)b.timestamp.tv_sec * 1000000.0 + (double)b.timestamp.tv_usec) * (1.0 / 90000.0);
        f->index = (int)b.index; f->gen = v->gen;
        if (last) v->last = 1;
        return 1;
    }
}

void vid_v4l2_release(VidV4l2 *v, const VidV4l2Frame *f)
{
    if (f->gen != v->gen || f->index >= v->ncap) return;      /* a source change freed it */
    struct dma_buf_sync s = { DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ };
    xioctl(v->cfd[f->index], DMA_BUF_IOCTL_SYNC, &s);
    if (!v->last) qcap(v, f->index);
}

void vid_v4l2_eos(VidV4l2 *v)
{
    if (v->eos_sent) return;
    struct v4l2_decoder_cmd dc; memset(&dc, 0, sizeof dc);
    dc.cmd = V4L2_DEC_CMD_STOP;
    xioctl(v->fd, VIDIOC_DECODER_CMD, &dc);
    v->eos_sent = 1;
}
#endif
