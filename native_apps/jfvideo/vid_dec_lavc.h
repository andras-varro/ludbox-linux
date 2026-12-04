/*
 * vid_dec_lavc.h — the decoder thread of the video player for the RW20, on FFmpeg: reads an MPEG-PS byte stream (MPEG-1
 * video, MP2 audio) from a file descriptor, demuxes it with libavformat's mpegps demuxer over a custom AVIOContext on
 * the fd, decodes the video with libavcodec's mpeg1video, the audio with its fixed-point mp2 decoder, converts the
 * picture 1:1 to XRGB8888 with libswscale straight into the frame ring slot, and fills the XRGB frame ring
 * (vid_fring_init_fmt(.., VID_FMT_XRGB)) and the PCM ring of vid_ring.h.
 *
 * Same shape and contract as vid_dec_hw.h and vid_dec.h (open learns the picture size before the caller sizes the
 * rings; run on its own thread; stop within 250 ms; the fd is not closed here) and the same info / config / counter
 * types.  Every elementary stream has its own bounded packet queue and the fd is read while both are below their caps,
 * so audio never drives the reading of video.
 */
#ifndef ARCA_VID_DEC_LAVC_H
#define ARCA_VID_DEC_LAVC_H

#include <stdatomic.h>
#include "vid_dec.h"
#include "logger.h"

typedef struct VidDecLavc VidDecLavc;

/** Where open/run report their failure points (NULL: silent).  Set before vid_dec_lavc_open. */
void vid_dec_lavc_set_log(Logger *log);

/** Reads until the picture size and the audio rate are known.  0 ok; -1 EOF, error, stop or no MPEG video. */
int  vid_dec_lavc_open(VidDecLavc **out, int fd, atomic_int *stop);
const VidDecInfo  *vid_dec_lavc_info(const VidDecLavc *d);
const VidDecStats *vid_dec_lavc_stats(const VidDecLavc *d);
/** The loop.  0 stream ended, 1 stopped, -1 error (bad config / ring mismatch / decoder failure / mid-stream resize). */
int  vid_dec_lavc_run(VidDecLavc *d, VidFrameRing *frames, VidPcmRing *pcm, const VidDecCfg *cfg);
void vid_dec_lavc_close(VidDecLavc *d);

#endif
