/*
 * vid_sps.h — the pixel aspect ratio of an H.264 stream, read from the first sequence parameter set in a buffer (pure).
 * A standard-definition broadcast picture is stored 720x576 and shown 16:9: its pixels are not square (64:45), and only
 * this ratio says so.  The hardware decoder reports the stored size alone.
 */
#ifndef ARCA_VID_SPS_H
#define ARCA_VID_SPS_H

#include <stddef.h>
#include <stdint.h>

/** Finds the first SPS NAL (Annex B, start code 00 00 01) in d[0..n) and returns its sample aspect ratio in *sn:*sd.
 *  Returns 1 when the SPS names one (1:1 included), 0 when there is no SPS, it is cut short, or it states none (*sn = *sd = 1). */
int vid_sps_sar(const uint8_t *d, size_t n, int *sn, int *sd);

#endif
