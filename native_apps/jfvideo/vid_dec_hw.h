/*
 * vid_dec_hw.h — the decoder thread of the video player for the hardware tier: reads an MPEG-TS byte stream (H.264 video,
 * MP2 audio) from a file descriptor, demuxes it with vid_ts, decodes the video on the Raspberry Pi's V4L2 decoder
 * (vid_v4l2, BGR4 = the framebuffer's XRGB8888) and the audio with pl_mpeg's plm_audio, and fills an XRGB frame ring
 * (vid_fring_init_fmt(.., VID_FMT_XRGB)) and the PCM ring of vid_ring.h.
 *
 * Same shape and contract as vid_dec_lavc.h (open learns the picture size before the caller sizes the rings; run on its own
 * thread; stop within 250 ms; the fd is not closed here) and the same info / config / counter types.  The demuxer is
 * separate from both decoders, so audio never drives the reading of video: every elementary stream has its own bounded
 * queue and the fd is read while both are below their caps.
 */
#ifndef ARCA_VID_DEC_HW_H
#define ARCA_VID_DEC_HW_H

#include <stdatomic.h>
#include "vid_dec_types.h"

typedef struct VidDecHw VidDecHw;

/** Reads until the decoder reported the picture size.  0 ok; -1 no device, no H.264 video, EOF, error or stop. */
int  vid_dec_hw_open(VidDecHw **out, int fd, atomic_int *stop);
const VidDecInfo  *vid_dec_hw_info(const VidDecHw *d);
const VidDecStats *vid_dec_hw_stats(const VidDecHw *d);
/** The loop.  0 stream ended, 1 stopped, -1 error (bad config / ring mismatch / decoder failure / mid-stream resize). */
int  vid_dec_hw_run(VidDecHw *d, VidFrameRing *frames, VidPcmRing *pcm, const VidDecCfg *cfg);
void vid_dec_hw_close(VidDecHw *d);

#endif
