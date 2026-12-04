/*
 * vid_ts.h — MPEG-TS demuxer for the video player: one video and one audio
 * elementary stream out of a transport stream, reassembled into PES packets.
 *
 * Pure C, no dependencies beyond libc.  The per-packet path allocates nothing
 * except growing a PES buffer (realloc, capped at VID_TS_PES_CAP per stream;
 * a PES larger than the cap is dropped and counted).  No integer division or
 * modulo by a non-constant anywhere: the target CPU has no hardware divide.
 *
 * The callback's data pointer is valid only for the duration of the call.
 */
#ifndef VID_TS_H
#define VID_TS_H

#include <stddef.h>
#include <stdint.h>

typedef enum { VID_TS_VIDEO = 0, VID_TS_AUDIO = 1 } VidTsKind;

enum {
    VID_TS_CODEC_UNKNOWN = 0,
    VID_TS_CODEC_H264,
    VID_TS_CODEC_MPEG2V,
    VID_TS_CODEC_MP2,   /* stream_type 0x03 or 0x04 */
    VID_TS_CODEC_AAC,   /* 0x0F */
    VID_TS_CODEC_AC3    /* 0x81 */
};

typedef struct {
    VidTsKind kind;
    int codec;              /* VID_TS_CODEC_* */
    const uint8_t *data;    /* elementary payload, PES header stripped */
    size_t len;
    int64_t pts, dts;       /* 90 kHz, -1 when absent */
} VidTsPes;

typedef void (*VidTsCb)(void *user, const VidTsPes *pes);

typedef struct VidTs VidTs;   /* opaque */

VidTs *vid_ts_new(VidTsCb cb, void *user);
void   vid_ts_free(VidTs *t);

/* Feed any number of bytes (arbitrary split, including mid-packet).  Calls cb
 * for each complete PES of the FIRST video and FIRST audio elementary stream
 * listed in the PMT.  Returns 0, or -1 if sync was lost and could not be
 * regained in this chunk (it keeps trying on the next feed). */
int    vid_ts_feed(VidTs *t, const uint8_t *buf, size_t len);

/* End of stream: deliver any PES still being assembled. */
void   vid_ts_flush(VidTs *t);

/* After the PMT was seen: codec of each kind (VID_TS_CODEC_*), 0 before. */
int    vid_ts_codec(const VidTs *t, VidTsKind k);

typedef struct {
    long packets, resyncs, cc_errors, pes_dropped;
} VidTsStats;

const VidTsStats *vid_ts_stats(const VidTs *t);

/* Pure helper: 1 if buf looks like transport stream: 0x47 at offsets 0, 188
 * and 376 (as far as len allows; at least 2 hits needed), else 0. */
int    vid_ts_probe(const uint8_t *buf, size_t len);

#endif
