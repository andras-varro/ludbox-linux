/*
 * vid_v4l2.h — Raspberry Pi hardware H.264 decode: any stateful V4L2 M2M node that decodes H.264, found by scanning /dev/video* (Pi: bcm2835-codec), with BGR4
 * (the framebuffer's XRGB8888) CAPTURE buffers allocated from the CMA dma-heap.  Why the heap: the driver's own MMAP capture
 * buffers are uncached for the CPU (a 1480x1080 copy ran 9.9 fps), a heap dmabuf mapped cached and bracketed by
 * DMA_BUF_IOCTL_SYNC ran 65 fps (Pi 3, measured).  One thread calls everything.  Builds on any Linux; vid_v4l2_available()
 * is 0 where there is no such device.
 */
#ifndef ARCA_VID_V4L2_H
#define ARCA_VID_V4L2_H

#include <stddef.h>
#include <stdint.h>

typedef struct VidV4l2 VidV4l2;

typedef struct {
    const uint8_t *data;     /**< visible top-left pixel, valid until release() (cache-synced for CPU reads) */
    int    stride, w, h;     /**< bytes per row; visible size                                                */
    double pts;              /**< seconds, -1 when the input carried none                                    */
    int    index, gen;       /**< private: which buffer                                                      */
} VidV4l2Frame;

/** 1 when the hardware decoder is usable (device, H264 in, BGR4 out, CMA heap allocates); cached after the first call. */
int  vid_v4l2_available(void);

VidV4l2 *vid_v4l2_open(void);
void     vid_v4l2_close(VidV4l2 *v);

/** Queue one access unit (pts in 90 kHz, <0 none).  1 queued, 0 no free input buffer (pump, then retry), -1 error, -2 larger than a buffer (not queued). */
int  vid_v4l2_queue(VidV4l2 *v, const uint8_t *data, size_t len, int64_t pts90);
/** Wait up to timeout_ms for the device, then handle source-change events and reclaim input buffers.  0 ok, -1 error. */
int  vid_v4l2_pump(VidV4l2 *v, int timeout_ms);
/** 1 once the stream's size is known: *w, *h = visible size. */
int  vid_v4l2_size(VidV4l2 *v, int *w, int *h);
/** 1 if the size changed after the first setup (new frames do not fit rings sized for the first). */
int  vid_v4l2_resized(const VidV4l2 *v);
/** Next decoded frame: 1 got one (hand it back with release), 0 none yet, 2 end of stream (after eos()), -1 error. */
int  vid_v4l2_get(VidV4l2 *v, VidV4l2Frame *f);
void vid_v4l2_release(VidV4l2 *v, const VidV4l2Frame *f);
/** No more input: ask the decoder to drain; get() then ends with 2. */
void vid_v4l2_eos(VidV4l2 *v);

#endif
