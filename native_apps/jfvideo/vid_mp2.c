/*
 * vid_mp2.c — the one translation unit that holds pl_mpeg's implementation.  Only its MP2 audio decoder
 * (plm_audio_*, plm_buffer_*) is called, by vid_dec_hw.c; pl_mpeg's video and demux code is compiled but unused.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PL_MPEG_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include "pl_mpeg.h"
#pragma GCC diagnostic pop
