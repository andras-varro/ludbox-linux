/*
 * vid_dec_types.h — the types the decoder back ends of the video player share
 * (vid_dec_hw, vid_dec_lavc): what a decoder reports about the stream (VidDecInfo),
 * how it is configured (VidDecCfg), and its counters (VidDecStats).  A decoder
 * thread reads a byte stream from a file descriptor and fills the two rings of
 * vid_ring.h (frame slots, s16 PCM with a pts per block); the caller is the
 * rings' consumer.  Nothing in a decoder calls audio_*, fb_* or the logger: the
 * counters are atomics and the caller logs them.
 */
#ifndef ARCA_VID_DEC_TYPES_H
#define ARCA_VID_DEC_TYPES_H

#include <stdatomic.h>
#include <stdint.h>
#include "vid_ring.h"

typedef struct {
    int    w, h;             /**< picture size                                  */
    double fps;
    int    audio_rate;       /**< Hz; 0 without audio                           */
    int    has_audio;
    int    sar_n, sar_d;     /**< sample aspect ratio of the picture; 0 when the stream states none (square) */
} VidDecInfo;

typedef struct {
    int    out_channels;     /**< 1 (mono = (L+R)/2) or 2; must match the PCM ring */
    /** Optional float -> s16 stage (level/limiter): `in` is `frames` frames of
     *  out_channels interleaved floats in -1..1.  NULL: plain clamp(x * 32767). */
    void (*pcm_cb)(void *user, const float *in, int frames, int16_t *out);
    void  *user;
    double pcm_target_s;     /**< keep this much PCM queued (0: 1.0 s)          */
} VidDecCfg;

/** Counters, written by the decoder thread, readable from any thread. */
typedef struct {
    _Atomic long frames;     /**< video frames committed                        */
    _Atomic long pcm_frames; /**< PCM frames written                            */
    _Atomic long bytes_in;   /**< bytes read from the fd                        */
    _Atomic int  state;      /**< VID_DEC_* below                               */
    /* Diagnostics for the 10 s stats line; the reader takes them with atomic_exchange(.., 0). */
    _Atomic long dbg_wait_max_us;  /**< longest single block in the fd read      */
    _Atomic long dbg_vgap_max_us;  /**< longest wall gap between video commits   */
    _Atomic long dbg_gap_skew_ms;  /**< at that gap: last audio pts - video pts   */
    _Atomic long dbg_gap_pcm_ms;   /**< at that gap: PCM ring fill               */
    _Atomic long dbg_gap_abl;      /**< at that gap: audio blocks decoded in it  */
    _Atomic long dbg_gap_rd_kb;    /**< at that gap: KB read in it               */
    _Atomic long dbg_vbuf_max_kb;  /**< largest video queue ahead of the decoder */
    _Atomic long dbg_rd_gap_max_kb; /**< most KB read from the fd between two video commits (deterministic) */
} VidDecStats;

enum { VID_DEC_OPEN, VID_DEC_RUNNING, VID_DEC_EOF, VID_DEC_STOPPED, VID_DEC_ERROR };

#endif
