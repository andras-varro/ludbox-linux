/*
 * vid_ts.c - MPEG-TS demuxer for the video player (API and contract: vid_ts.h).
 *
 * Sync: byte level.  When unsynced a candidate packet start is accepted only if
 * the byte 188 later is also 0x47; otherwise the window slides by one byte.  A
 * resync is counted only on the transition synced -> unsynced (the garbage in
 * front of a stream is not a resync).  A whole aligned packet in the caller's
 * buffer takes a fast path that copies nothing.
 *
 * Continuity: per PID for PAT, PMT, video and audio.  Adaptation-only packets
 * do not advance the counter; a repeat of the last value is a duplicate and the
 * packet is ignored; any other jump is a cc error and the PES of that stream
 * being assembled is dropped.  A resync does not mark a stream corrupt: a lost
 * packet shows up as a cc gap on its own PID, so the other stream keeps going.
 *
 * Limitation: PAT and PMT sections must fit in one TS packet (no section
 * reassembly, CRC not checked); the first program with a PMT, the first video
 * and the first audio stream in it are used, and the choice is made once.
 *
 * No division or modulo by a non-constant; the only allocation after
 * vid_ts_new is the doubling growth of a PES buffer, capped at VID_TS_PES_CAP.
 */
#include <stdlib.h>
#include <string.h>

#include "vid_ts.h"

#ifndef VID_TS_PES_CAP
#define VID_TS_PES_CAP ((size_t)1 << 20)
#endif

#define TS_PKT 188
#define ES_INIT_CAP 4096

typedef struct {
    int pid;            /* -1 until the PMT names it */
    int codec;
    int last_cc;        /* -1 = none yet */
    int active;         /* a PES is being assembled */
    int corrupt;        /* it lost a packet or overflowed */
    uint8_t *buf;
    size_t len, cap;
} Es;

struct VidTs {
    VidTsCb cb;
    void *user;
    VidTsStats stats;
    int synced;
    size_t fill;
    uint8_t pkt[TS_PKT + 1];
    int pmt_pid;
    int pat_cc, pmt_cc;
    Es es[2];           /* indexed by VidTsKind */
};

VidTs *vid_ts_new(VidTsCb cb, void *user)
{
    VidTs *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->cb = cb;
    t->user = user;
    t->pmt_pid = -1;
    t->pat_cc = t->pmt_cc = -1;
    t->es[0].pid = t->es[1].pid = -1;
    t->es[0].last_cc = t->es[1].last_cc = -1;
    return t;
}

void vid_ts_free(VidTs *t)
{
    if (!t) return;
    free(t->es[0].buf);
    free(t->es[1].buf);
    free(t);
}

static int64_t ts33(const uint8_t *b)
{
    return ((int64_t)((b[0] >> 1) & 7) << 30) | ((int64_t)b[1] << 22) |
           ((int64_t)(b[2] >> 1) << 15) | ((int64_t)b[3] << 7) | (b[4] >> 1);
}

/* Hand the assembled PES of one stream to the callback, or count it dropped. */
static void es_deliver(VidTs *t, int k)
{
    Es *s = &t->es[k];
    const uint8_t *b = s->buf;
    size_t len = s->len, hdr, end, pes_len;
    VidTsPes p;
    int sid;

    if (!s->active) return;
    s->active = 0;
    if (s->corrupt) { t->stats.pes_dropped++; return; }
    if (len < 9 || b[0] || b[1] || b[2] != 1) { t->stats.pes_dropped++; return; }
    sid = b[3];
    if (k == VID_TS_VIDEO ? !(sid >= 0xE0 && sid <= 0xEF)
                          : !((sid >= 0xC0 && sid <= 0xDF) || sid == 0xBD)) {
        t->stats.pes_dropped++;
        return;
    }
    pes_len = ((size_t)b[4] << 8) | b[5];
    if (pes_len && len < 6 + pes_len) { t->stats.pes_dropped++; return; }   /* truncated */
    end = pes_len ? 6 + pes_len : len;
    hdr = 9 + (size_t)b[8];
    if (hdr > end) { t->stats.pes_dropped++; return; }
    p.pts = p.dts = -1;
    if ((b[7] & 0x80) && b[8] >= 5) p.pts = ts33(b + 9);
    if ((b[7] & 0x40) && b[8] >= 10) p.dts = ts33(b + 14);
    if (end == hdr) return;     /* header only, nothing to deliver */
    p.kind = (VidTsKind)k;
    p.codec = s->codec;
    p.data = b + hdr;
    p.len = end - hdr;
    if (t->cb) t->cb(t->user, &p);
}

static void es_append(Es *s, const uint8_t *d, size_t n)
{
    size_t need, nc;
    uint8_t *nb;

    if (s->corrupt || !n) return;
    need = s->len + n;
    if (need > VID_TS_PES_CAP) { s->corrupt = 1; return; }
    if (need > s->cap) {
        nc = s->cap ? s->cap : ES_INIT_CAP;
        while (nc < need) nc <<= 1;
        if (nc > VID_TS_PES_CAP) nc = VID_TS_PES_CAP;
        nb = realloc(s->buf, nc);
        if (!nb) { s->corrupt = 1; return; }
        s->buf = nb;
        s->cap = nc;
    }
    memcpy(s->buf + s->len, d, n);
    s->len = need;
}

static void es_packet(VidTs *t, int k, int pusi, const uint8_t *pl, size_t n)
{
    Es *s = &t->es[k];

    if (pusi) {
        es_deliver(t, k);
        s->active = 1;
        s->corrupt = 0;
        s->len = 0;
    } else if (!s->active) {
        return;
    }
    es_append(s, pl, n);
    /* Complete by PES_packet_length: deliver now rather than at the next PUSI. */
    if (s->active && !s->corrupt && s->len >= 6) {
        size_t pl6 = ((size_t)s->buf[4] << 8) | s->buf[5];
        if (pl6 && s->len >= 6 + pl6) es_deliver(t, k);
    }
}

static void set_es(VidTs *t, int k, int pid, int codec)
{
    if (t->es[k].pid < 0) { t->es[k].pid = pid; t->es[k].codec = codec; }
}

static void parse_pat(VidTs *t, const uint8_t *pl, size_t n)
{
    const uint8_t *s, *e;
    size_t sl;

    if (n < 1 || (size_t)pl[0] + 1 >= n) return;
    s = pl + 1 + pl[0];
    n -= 1 + pl[0];
    if (n < 8 || s[0] != 0x00) return;
    sl = ((size_t)(s[1] & 0x0F) << 8) | s[2];
    if (sl < 9 || 3 + sl > n) return;       /* single-packet sections only */
    e = s + 3 + sl - 4;                     /* before the CRC */
    for (s += 8; s + 4 <= e; s += 4) {
        int prog = (s[0] << 8) | s[1];
        if (prog != 0) {
            if (t->pmt_pid < 0) t->pmt_pid = ((s[2] & 0x1F) << 8) | s[3];
            return;
        }
    }
}

static void parse_pmt(VidTs *t, const uint8_t *pl, size_t n)
{
    const uint8_t *s, *e;
    size_t sl, pil;

    if (n < 1 || (size_t)pl[0] + 1 >= n) return;
    s = pl + 1 + pl[0];
    n -= 1 + pl[0];
    if (n < 12 || s[0] != 0x02) return;
    sl = ((size_t)(s[1] & 0x0F) << 8) | s[2];
    if (sl < 13 || 3 + sl > n) return;
    e = s + 3 + sl - 4;
    pil = ((size_t)(s[10] & 0x0F) << 8) | s[11];
    s += 12 + pil;
    while (s + 5 <= e) {
        int type = s[0], pid = ((s[1] & 0x1F) << 8) | s[2];
        size_t il = ((size_t)(s[3] & 0x0F) << 8) | s[4];
        switch (type) {
        case 0x1B: set_es(t, VID_TS_VIDEO, pid, VID_TS_CODEC_H264); break;
        case 0x02: set_es(t, VID_TS_VIDEO, pid, VID_TS_CODEC_MPEG2V); break;
        case 0x03:
        case 0x04: set_es(t, VID_TS_AUDIO, pid, VID_TS_CODEC_MP2); break;
        case 0x0F: set_es(t, VID_TS_AUDIO, pid, VID_TS_CODEC_AAC); break;
        case 0x81: set_es(t, VID_TS_AUDIO, pid, VID_TS_CODEC_AC3); break;
        default: break;
        }
        s += 5 + il;
    }
}

/* 0 = in sequence, 1 = duplicate, 2 = gap */
static int cc_check(int *last, int cc)
{
    int r = 0;
    if (*last >= 0) {
        if (cc == *last) r = 1;
        else if (cc != ((*last + 1) & 15)) r = 2;
    }
    *last = cc;
    return r;
}

static void ts_packet(VidTs *t, const uint8_t *b)
{
    int pid, afc, cc, pusi, k, r;
    size_t off;

    t->stats.packets++;
    if (b[1] & 0x80) return;                        /* transport error */
    pid = ((b[1] & 0x1F) << 8) | b[2];
    if (pid == 0x1FFF) return;
    afc = (b[3] >> 4) & 3;
    if (afc == 0 || afc == 2) return;               /* no payload, cc does not advance */
    cc = b[3] & 15;
    pusi = (b[1] & 0x40) != 0;
    off = 4;
    if (afc == 3) {
        if (b[4] > 183) return;
        off = 5 + (size_t)b[4];
    }

    if (pid == 0) {
        r = cc_check(&t->pat_cc, cc);
        if (r == 1) return;
        if (r == 2) t->stats.cc_errors++;
        if (pusi && off < TS_PKT) parse_pat(t, b + off, TS_PKT - off);
        return;
    }
    if (pid == t->pmt_pid) {
        r = cc_check(&t->pmt_cc, cc);
        if (r == 1) return;
        if (r == 2) t->stats.cc_errors++;
        if (pusi && off < TS_PKT) parse_pmt(t, b + off, TS_PKT - off);
        return;
    }
    for (k = 0; k < 2; k++) {
        if (pid != t->es[k].pid) continue;
        r = cc_check(&t->es[k].last_cc, cc);
        if (r == 1) return;
        if (r == 2) {
            t->stats.cc_errors++;
            t->es[k].corrupt = 1;       /* cleared by the next PUSI */
        }
        es_packet(t, k, pusi, b + off, off < TS_PKT ? TS_PKT - off : 0);
        return;
    }
}

int vid_ts_feed(VidTs *t, const uint8_t *buf, size_t len)
{
    while (len) {
        if (t->synced && t->fill == 0 && len >= TS_PKT && buf[0] == 0x47) {
            ts_packet(t, buf);
            buf += TS_PKT;
            len -= TS_PKT;
            continue;
        }
        t->pkt[t->fill++] = *buf++;
        len--;
        if (t->synced) {
            if (t->fill == 1 && t->pkt[0] != 0x47) {
                t->synced = 0;
                t->stats.resyncs++;
            } else if (t->fill == TS_PKT) {
                ts_packet(t, t->pkt);
                t->fill = 0;
            }
        } else if (t->fill == TS_PKT + 1) {
            if (t->pkt[0] == 0x47 && t->pkt[TS_PKT] == 0x47) {
                t->synced = 1;
                ts_packet(t, t->pkt);
                t->pkt[0] = 0x47;
                t->fill = 1;
            } else {
                memmove(t->pkt, t->pkt + 1, TS_PKT);
                t->fill = TS_PKT;
            }
        }
    }
    return (!t->synced && t->fill >= TS_PKT) ? -1 : 0;
}

void vid_ts_flush(VidTs *t)
{
    es_deliver(t, VID_TS_VIDEO);
    es_deliver(t, VID_TS_AUDIO);
}

int vid_ts_codec(const VidTs *t, VidTsKind k)
{
    return (k == VID_TS_VIDEO || k == VID_TS_AUDIO) ? t->es[k].codec : VID_TS_CODEC_UNKNOWN;
}

const VidTsStats *vid_ts_stats(const VidTs *t)
{
    return &t->stats;
}

int vid_ts_probe(const uint8_t *buf, size_t len)
{
    int hits = 0, i;
    for (i = 0; i < 3; i++) {
        size_t o = (size_t)i * TS_PKT;
        if (o >= len) break;
        if (buf[o] != 0x47) return 0;
        hits++;
    }
    return hits >= 2;
}
