/* vid_sps.c — see vid_sps.h. */
#include "vid_sps.h"

#define SPS_MAX 96   /* the bytes of an SPS read: the VUI of any ordinary stream lies well inside */

typedef struct { uint8_t b[SPS_MAX]; size_t n, pos; int err; } Bits;

static unsigned rbit(Bits *s)
{
    if (s->pos >= s->n * 8) { s->err = 1; return 0; }
    unsigned v = (s->b[s->pos >> 3] >> (7 - (s->pos & 7))) & 1;
    s->pos++;
    return v;
}
static unsigned rbits(Bits *s, int k) { unsigned v = 0; while (k-- > 0) v = (v << 1) | rbit(s); return v; }
static unsigned ue(Bits *s)
{
    int z = 0;
    while (!rbit(s) && !s->err && z < 31) z++;
    return z ? ((1u << z) - 1u) + rbits(s, z) : 0;
}
static void se(Bits *s) { ue(s); }

static void skip_scaling_list(Bits *s, int size)
{
    int last = 8, next = 8;
    for (int j = 0; j < size && !s->err; j++) {
        if (next != 0) {
            unsigned u = ue(s);                          /* se(v): the sign is folded into the low bit, the magnitude is (u + 1) / 2 */
            int delta = (u & 1) ? (int)((u + 1) >> 1) : -(int)(u >> 1);
            next = (last + delta + 256) % 256;
        }
        last = next == 0 ? last : next;
    }
}

int vid_sps_sar(const uint8_t *d, size_t n, int *sn, int *sd)
{
    static const int tn[17] = { 1, 1, 12, 10, 16, 40, 24, 20, 32, 80, 18, 15, 64, 160, 4, 3, 2 };
    static const int td[17] = { 1, 1, 11, 11, 11, 33, 11, 11, 11, 33, 11, 11, 33, 99, 3, 2, 1 };
    *sn = *sd = 1;
    size_t i = 0;
    for (; i + 4 < n; i++)
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1 && (d[i + 3] & 0x1F) == 7) break;
    if (i + 4 >= n) return 0;
    Bits s = { {0}, 0, 0, 0 };
    for (size_t k = i + 4, zeros = 0; k < n && s.n < SPS_MAX; k++) {   /* unescape: 00 00 03 -> 00 00 */
        if (zeros >= 2 && d[k] == 3) { zeros = 0; continue; }
        if (zeros >= 2 && d[k] <= 1) break;               /* the next start code */
        zeros = d[k] == 0 ? zeros + 1 : 0;
        s.b[s.n++] = d[k];
    }
    unsigned profile = rbits(&s, 8);
    rbits(&s, 16);
    ue(&s);
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 || profile == 86
        || profile == 118 || profile == 128 || profile == 138 || profile == 139 || profile == 134 || profile == 135) {
        unsigned cf = ue(&s);
        if (cf == 3) rbit(&s);
        ue(&s); ue(&s); rbit(&s);
        if (rbit(&s)) {
            for (int k = 0; k < (cf == 3 ? 12 : 8) && !s.err; k++)
                if (rbit(&s)) skip_scaling_list(&s, k < 6 ? 16 : 64);
        }
    }
    ue(&s);
    unsigned poc = ue(&s);
    if (poc == 0) ue(&s);
    else if (poc == 1) {
        rbit(&s); se(&s); se(&s);
        unsigned cnt = ue(&s);
        for (unsigned k = 0; k < cnt && k < 256 && !s.err; k++) se(&s);
    }
    ue(&s); rbit(&s); ue(&s); ue(&s);
    if (!rbit(&s)) { rbit(&s); }                          /* frame_mbs_only = 0: mb_adaptive_frame_field_flag */
    rbit(&s);                                             /* direct_8x8_inference */
    if (rbit(&s)) { ue(&s); ue(&s); ue(&s); ue(&s); }     /* frame cropping */
    if (!rbit(&s)) return 0;                              /* no VUI */
    if (!rbit(&s)) return 0;                              /* no aspect_ratio_info */
    unsigned idc = rbits(&s, 8), a, b;
    if (idc == 255) { a = rbits(&s, 16); b = rbits(&s, 16); }
    else if (idc >= 1 && idc <= 16) { a = (unsigned)tn[idc]; b = (unsigned)td[idc]; }
    else return 0;
    if (s.err || a == 0 || b == 0) return 0;
    *sn = (int)a; *sd = (int)b;
    return 1;
}
