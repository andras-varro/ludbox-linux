/* vid_sps_test.c — vid_sps_sar(): the sample aspect ratio of an H.264 SPS. */
#include <stdio.h>
#include <string.h>
#include "vid_sps.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    int n, d;
    /* Main profile (77), 45x36 MBs (720x576), frame_mbs_only 0, VUI with idc 255 64:45 */
    uint8_t buf[64]; size_t bp = 0;
    memset(buf, 0, sizeof buf);
    buf[0] = 0; buf[1] = 0; buf[2] = 0; buf[3] = 1; buf[4] = 0x67;
    size_t base = 5 * 8; bp = base;
#define PUT1(v) do { if (v) buf[bp >> 3] |= (uint8_t)(0x80 >> (bp & 7)); bp++; } while (0)
#define PUTN(v, k) do { for (int _i = (k) - 1; _i >= 0; _i--) PUT1(((unsigned)(v) >> _i) & 1); } while (0)
#define PUTUE(v) do { unsigned _v = (v) + 1, _l = 0; while ((_v >> _l) > 1) _l++; PUTN(0, _l); PUTN(_v, _l + 1); } while (0)
    PUTN(77, 8); PUTN(0x40, 8); PUTN(30, 8);   /* profile, constraints, level */
    PUTUE(0);                                  /* sps id */
    PUTUE(0);                                  /* log2_max_frame_num - 4 */
    PUTUE(0); PUTUE(0);                        /* poc type 0, log2_max_poc_lsb - 4 */
    PUTUE(4); PUT1(0);                         /* num_ref_frames, gaps */
    PUTUE(44); PUTUE(17);                      /* width in MBs - 1 (45), height in map units - 1 (18 -> 36 MBs interlaced) */
    PUT1(0); PUT1(1); PUT1(1);                 /* frame_mbs_only 0, mbaff 1, direct8x8 1 */
    PUT1(0);                                   /* no crop */
    PUT1(1); PUT1(1); PUTN(255, 8); PUTN(64, 16); PUTN(45, 16);   /* VUI, aspect info, extended SAR */
    size_t len = (bp + 7) / 8;
    CHECK(vid_sps_sar(buf, len, &n, &d) == 1 && n == 64 && d == 45, "extended SAR 64:45, got %d:%d", n, d);

    /* the same with idc 4 (16:11) */
    memset(buf + 5, 0, sizeof buf - 5);
    bp = base;
    PUTN(77, 8); PUTN(0x40, 8); PUTN(30, 8); PUTUE(0); PUTUE(0); PUTUE(0); PUTUE(0); PUTUE(4); PUT1(0); PUTUE(44); PUTUE(17);
    PUT1(0); PUT1(1); PUT1(1); PUT1(0); PUT1(1); PUT1(1); PUTN(4, 8);
    len = (bp + 7) / 8 + 1;
    CHECK(vid_sps_sar(buf, len, &n, &d) == 1 && n == 16 && d == 11, "idc 4 is 16:11, got %d:%d", n, d);

    /* no VUI: states nothing */
    memset(buf + 5, 0, sizeof buf - 5);
    bp = base;
    PUTN(77, 8); PUTN(0x40, 8); PUTN(30, 8); PUTUE(0); PUTUE(0); PUTUE(0); PUTUE(0); PUTUE(4); PUT1(0); PUTUE(44); PUTUE(17);
    PUT1(0); PUT1(1); PUT1(1); PUT1(0); PUT1(0);
    len = (bp + 7) / 8 + 1;
    CHECK(vid_sps_sar(buf, len, &n, &d) == 0 && n == 1 && d == 1, "no VUI -> square");

    /* a cut-short buffer and a buffer with no SPS */
    CHECK(vid_sps_sar(buf, 8, &n, &d) == 0 && n == 1 && d == 1, "truncated -> square");
    static const uint8_t nosps[] = { 0, 0, 1, 0x65, 1, 2, 3, 4, 5, 6 };
    CHECK(vid_sps_sar(nosps, sizeof nosps, &n, &d) == 0, "no SPS");

    /* High profile (100) with the extra chroma/bit-depth fields */
    memset(buf + 5, 0, sizeof buf - 5);
    bp = base;
    PUTN(100, 8); PUTN(0, 8); PUTN(40, 8); PUTUE(0); PUTUE(1); PUTUE(0); PUTUE(0); PUT1(0); PUT1(0);   /* chroma 4:2:0, depths 8, no matrices */
    PUTUE(0); PUTUE(0); PUTUE(0); PUTUE(4); PUT1(0); PUTUE(119); PUTUE(67);
    PUT1(1); PUT1(1); PUT1(0); PUT1(1); PUT1(1); PUTN(255, 8); PUTN(1, 16); PUTN(1, 16);
    len = (bp + 7) / 8 + 1;
    CHECK(vid_sps_sar(buf, len, &n, &d) == 1 && n == 1 && d == 1, "High profile 1:1, got %d:%d", n, d);

    printf("vid_sps_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
