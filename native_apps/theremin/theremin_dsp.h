/*
 * theremin_dsp.h — the theremin's release envelope and reverb, with no device in it.
 *
 * Header-only on purpose: the theremin's build line is fixed, and a host test
 * (tests/theremin_dsp_test.c) can include it without linking anything.  The
 * theremin installs its own fill on the continuous stream (audio_out_set_fill)
 * and calls th_process() on each block of oscillator samples, so common/audio.c
 * and every other app are untouched.
 *
 * Cost model (Cortex-A8, no hardware divide): the envelope is two float ops a
 * sample; the reverb is integer-only (shifts and multiplies, no divide), runs
 * only while the wet mix is above 0 AND there is something to ring, and a mix
 * of 0 costs nothing and is bit-identical to bypass.
 *
 * Reverb: Freeverb-lite — 4 damped feedback combs in parallel into 2 allpasses,
 * mono.  Delay lengths are Freeverb's 44.1 kHz set (1116 1188 1277 1356 for the
 * combs, 556 441 for the allpasses), which are mutually near-coprime.  Damping
 * 0.30 and feedback 0.84 are fixed.  State is Q4 fixed point (16-bit sample x 16)
 * and every stored value under half a LSB is flushed to 0, so the tail reaches
 * exact silence (an arithmetic right shift alone leaves -1 stuck forever).
 */
#ifndef THEREMIN_DSP_H
#define THEREMIN_DSP_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#define TH_COMB_N   4
#define TH_AP_N     2
#define TH_COMB_FB  215          /* 0.84 in /256  */
#define TH_COMB_DMP 77           /* 0.30 in /256  */
#define TH_WET_MAX  153          /* 60 % in /256  */
#define TH_REL_FLOOR 1e-4f       /* -80 dB: below one LSB of a 6144 peak */

static const int th_comb_len[TH_COMB_N] = { 1116, 1188, 1277, 1356 };
static const int th_ap_len[TH_AP_N]     = { 556, 441 };

typedef struct {
    int32_t  buf[1356];
    int      len, pos;
    int32_t  lp;
} ThComb;

typedef struct {
    int32_t  buf[556];
    int      len, pos;
} ThAllpass;

typedef struct {
    float     env, att_step, rel_k;
    bool      gate;
    int       rate;
    int       wet;               /* 0..TH_WET_MAX, /256 */
    bool      rv_live;           /* the reverb holds a non-zero state */
    ThComb    comb[TH_COMB_N];
    ThAllpass ap[TH_AP_N];
} ThDsp;

static inline int32_t th_flush(int32_t v) { return (v < 8 && v > -8) ? 0 : v; }

static inline void th_rv_clear(ThDsp *d)
{
    for (int i = 0; i < TH_COMB_N; i++) {
        memset(d->comb[i].buf, 0, sizeof d->comb[i].buf);
        d->comb[i].pos = 0; d->comb[i].lp = 0; d->comb[i].len = th_comb_len[i];
    }
    for (int i = 0; i < TH_AP_N; i++) {
        memset(d->ap[i].buf, 0, sizeof d->ap[i].buf);
        d->ap[i].pos = 0; d->ap[i].len = th_ap_len[i];
    }
    d->rv_live = false;
}

/* Release time in ms for a 0..100 slider: 20 ms (the old fixed fade) at 0,
 * exponentially up to 3 s at 100. */
static inline float th_sustain_seconds(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return 0.02f * powf(150.0f, (float)pct * 0.01f);
}

/* The envelope falls from 1 to TH_REL_FLOOR over exactly that time, then snaps to 0. */
static inline void th_set_sustain(ThDsp *d, int pct)
{
    float n = th_sustain_seconds(pct) * (float)d->rate;
    d->rel_k = expf(logf(TH_REL_FLOOR) / n);
}

static inline void th_set_reverb(ThDsp *d, int pct)    /* 0..60 = wet % */
{
    if (pct < 0) pct = 0;
    if (pct > 60) pct = 60;
    d->wet = pct * 256 / 100;
    if (d->wet == 0 && d->rv_live) th_rv_clear(d);     /* mix 0 now: forget the tail */
}

static inline void th_init(ThDsp *d, int rate)
{
    memset(d, 0, sizeof *d);
    d->rate = rate > 0 ? rate : 44100;
    d->att_step = 1.0f / (0.005f * (float)d->rate);
    th_rv_clear(d);
    th_set_sustain(d, 0);
}

static inline void th_gate(ThDsp *d, bool on) { d->gate = on; }

/* The oscillator needs rendering (a finger is down or the envelope still falls). */
static inline bool th_voice(const ThDsp *d) { return d->gate || d->env > 0.0f; }

/* Anything left to make sound or to ring. */
static inline bool th_active(const ThDsp *d)
{
    return th_voice(d) || (d->wet > 0 && d->rv_live);
}

static inline int32_t th_rv_tick(ThDsp *d, int32_t dry)
{
    int32_t in = dry << 2, sum = 0;
    for (int i = 0; i < TH_COMB_N; i++) {
        ThComb *c = &d->comb[i];
        int32_t y = c->buf[c->pos];
        c->lp = th_flush((y * (256 - TH_COMB_DMP) + c->lp * TH_COMB_DMP) >> 8);
        c->buf[c->pos] = th_flush(in + ((c->lp * TH_COMB_FB) >> 8));
        if (++c->pos == c->len) c->pos = 0;
        sum += y;
    }
    for (int i = 0; i < TH_AP_N; i++) {
        ThAllpass *a = &d->ap[i];
        int32_t b = a->buf[a->pos];
        int32_t out = b - sum;
        a->buf[a->pos] = th_flush(sum + (b >> 1));
        if (++a->pos == a->len) a->pos = 0;
        sum = out;
    }
    return sum / 16;
}

static inline bool th_rv_silent(const ThDsp *d)
{
    for (int i = 0; i < TH_COMB_N; i++) {
        const ThComb *c = &d->comb[i];
        if (c->lp) return false;
        for (int k = 0; k < c->len; k++) if (c->buf[k]) return false;
    }
    for (int i = 0; i < TH_AP_N; i++) {
        const ThAllpass *a = &d->ap[i];
        for (int k = 0; k < a->len; k++) if (a->buf[k]) return false;
    }
    return true;
}

/*
 * In place: `mono` holds the oscillator at full amplitude (ignored, and may be
 * garbage, while !th_voice()); on return it holds envelope + reverb.
 */
static inline void th_process(ThDsp *d, int16_t *mono, long n)
{
    const bool rv = d->wet > 0;
    for (long i = 0; i < n; i++) {
        int32_t dry = 0;
        if (d->gate) {
            d->env += d->att_step;
            if (d->env > 1.0f) d->env = 1.0f;
        } else if (d->env > 0.0f) {
            d->env *= d->rel_k;
            if (d->env < TH_REL_FLOOR) d->env = 0.0f;
        }
        if (d->env > 0.0f) dry = (int32_t)((float)mono[i] * d->env);

        int32_t out = dry;
        if (rv && (dry || d->rv_live)) {
            if (dry) d->rv_live = true;
            int32_t r = th_rv_tick(d, dry);
            out = (dry * (256 - d->wet) + r * d->wet) >> 8;
            if (out > 32767) out = 32767;
            if (out < -32768) out = -32768;
        }
        mono[i] = (int16_t)out;
    }
    /* A finished tail is proven, not assumed: scan once the voice is gone. */
    if (rv && d->rv_live && !th_voice(d) && th_rv_silent(d)) d->rv_live = false;
}

#endif /* THEREMIN_DSP_H */
