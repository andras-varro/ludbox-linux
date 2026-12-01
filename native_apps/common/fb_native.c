#include "fb_native.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

int edid_preferred_size(const uint8_t *edid, size_t len, int *w, int *h) {
    static const uint8_t magic[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    if (edid == NULL || len < 128) return -1;
    if (memcmp(edid, magic, sizeof magic) != 0) return -1;
    unsigned sum = 0;
    for (int i = 0; i < 128; i++) sum += edid[i];
    if ((sum & 0xFF) != 0) return -1;

    const uint8_t *d = edid + 54;
    if ((d[0] | d[1] << 8) == 0) return -1;     // pixel clock 0: not a timing
    int ew = d[2] | (d[4] & 0xF0) << 4;
    int eh = d[5] | (d[7] & 0xF0) << 4;
    if (ew <= 0 || eh <= 0) return -1;
    *w = ew;
    *h = eh;
    return 0;
}

void fb_native_decide(BoardId board, int boot_w, int boot_h,
                      int edid_w, int edid_h, int *out_w, int *out_h) {
    *out_w = boot_w;
    *out_h = boot_h;
    if (board != BOARD_RPI4) return;
    if (edid_w <= 0 || edid_h <= 0) return;

    int k = 1;
    while (edid_w / k > FB_NATIVE_MAX_W || edid_h / k > FB_NATIVE_MAX_H) k++;
    int w = edid_w / k, h = edid_h / k;
    if (w < boot_w || h < boot_h) return;
    *out_w = w;
    *out_h = h;
}

// _IOWR(100, 0, char *): the vcio property-channel ioctl (vc_mem / rpi-firmware).
#define FB_VCIO_IOCTL _IOWR(100, 0, char *)
#define FB_VCIO_GET_EDID_BLOCK 0x00030020u

int fb_native_probe(int *w, int *h) {
    if (board_profile() != BOARD_RPI4) return -1;   // nothing opened off a Pi

    // [size, request code, tag, value bytes, request bytes, values..., end tag];
    // the value area is block number, status, then 128 EDID bytes = 34 words.
    uint32_t b[5 + 34 + 1];
    memset(b, 0, sizeof b);
    int i = 0;
    b[i++] = 0;
    b[i++] = 0;
    b[i++] = FB_VCIO_GET_EDID_BLOCK;
    b[i++] = 34 * 4;
    b[i++] = 1 * 4;
    b[i++] = 0;                                      // block 0
    i += 33;
    b[i++] = 0;
    b[0] = (uint32_t)i * 4;

    int fd = open("/dev/vcio", O_RDWR);
    if (fd < 0) return -1;
    int rc = ioctl(fd, FB_VCIO_IOCTL, b);
    close(fd);
    if (rc < 0) return -1;                           // a refused tag shows as a bad EDID below

    int ew, eh;
    // Response values start at word 5: block number, status, then the bytes.
    if (edid_preferred_size((const uint8_t *)&b[7], 128, &ew, &eh) != 0) return -1;
    fb_native_decide(BOARD_RPI4, FB_BOOT_W, FB_BOOT_H, ew, eh, w, h);
    return 0;
}


void fb_size_clamp(int *w, int *h) {
    int cw = *w, ch = *h;
    if (cw < FB_BOOT_W) cw = FB_BOOT_W;
    if (cw > FB_NATIVE_MAX_W) cw = FB_NATIVE_MAX_W;
    if (ch < FB_BOOT_H) ch = FB_BOOT_H;
    if (ch > FB_NATIVE_MAX_H) ch = FB_NATIVE_MAX_H;
    *w = cw & ~1;
    *h = ch & ~1;
}
