/* fb_attach.c: see fb_attach.h. */
#include "fb_attach.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

int fb_attach_open(FbAttach *a, const char *dev)
{
    struct fb_fix_screeninfo fix;
    memset(a, 0, sizeof *a);
    a->fb.fd = -1; a->map = MAP_FAILED;
    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("fb_attach: open"); return -1; }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &a->var) < 0) {
        perror("fb_attach: ioctl"); close(fd); return -1;
    }
    unsigned bpp = a->var.bits_per_pixel / 8;
    if ((bpp != 2 && bpp != 4) || a->var.xres == 0 || a->var.yres == 0 || fix.line_length == 0) {
        fprintf(stderr, "fb_attach: unsupported mode %ux%u %ubpp\n", a->var.xres, a->var.yres, a->var.bits_per_pixel);
        close(fd); return -1;
    }
    a->map_len = fix.smem_len ? fix.smem_len : (size_t)fix.line_length * a->var.yres_virtual;
    a->map = mmap(NULL, a->map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (a->map == MAP_FAILED) { perror("fb_attach: mmap"); close(fd); return -1; }
    a->page_off = (size_t)a->var.yoffset * fix.line_length + (size_t)a->var.xoffset * bpp;
    if (a->page_off + (size_t)fix.line_length * a->var.yres > a->map_len) a->page_off = 0;
    /* present() writes xres*bpp bytes per row at a line_length stride, yres rows: refuse a mode that would run past the map */
    if (fix.line_length < (size_t)a->var.xres * bpp || (size_t)fix.line_length * a->var.yres > a->map_len) {
        fprintf(stderr, "fb_attach: stride %u does not fit the mapping\n", fix.line_length);
        munmap(a->map, a->map_len); a->map = MAP_FAILED; close(fd); return -1;
    }
    size_t back = (size_t)a->var.xres * a->var.yres * bpp;
    uint32_t *bb = calloc(1, back);
    if (!bb) { munmap(a->map, a->map_len); a->map = MAP_FAILED; close(fd); return -1; }
    a->snap_len = (size_t)fix.line_length * (a->var.yres_virtual ? a->var.yres_virtual : a->var.yres);
    if (a->snap_len > a->map_len) a->snap_len = a->map_len;
    Framebuffer *f = &a->fb;
    f->fd = fd;
    f->buffer = (uint32_t *)(void *)(a->map + a->page_off);
    f->back_buffer = bb; f->back_buffer_size = back;
    f->width = f->phys_width = a->var.xres;
    f->height = f->phys_height = a->var.yres;
    f->line_length = fix.line_length;
    f->bytes_per_pixel = bpp;
    f->screen_size = a->map_len;
    f->double_buffering = true;
    return 0;
}

int fb_attach_snapshot(FbAttach *a)
{
    if (a->map == MAP_FAILED) return -1;
    if (!a->snap) a->snap = malloc(a->snap_len);
    if (!a->snap) return -1;
    memcpy(a->snap, a->map, a->snap_len);
    return 0;
}

int fb_attach_restore(FbAttach *a)
{
    if (a->map == MAP_FAILED || !a->snap) return -1;
    memcpy(a->map, a->snap, a->snap_len);
    return 0;
}

void fb_attach_unblank(FbAttach *a)
{
    if (a->fb.fd >= 0) ioctl(a->fb.fd, FBIOBLANK, FB_BLANK_UNBLANK);
}

void fb_attach_present(FbAttach *a)
{
    if (a->map == MAP_FAILED) return;
    size_t row = (size_t)a->fb.width * a->fb.bytes_per_pixel;
    const uint8_t *src = (const uint8_t *)a->fb.back_buffer;
    uint8_t *dst = a->map + a->page_off;
    for (uint32_t y = 0; y < a->fb.height; y++) {
        memcpy(dst, src, row);
        src += row; dst += a->fb.line_length;
    }
}

void fb_attach_close(FbAttach *a)
{
    if (a->map != MAP_FAILED) munmap(a->map, a->map_len);
    a->map = MAP_FAILED;
    free(a->snap); a->snap = NULL;
    free(a->fb.back_buffer); a->fb.back_buffer = NULL;
    if (a->fb.fd >= 0) close(a->fb.fd);
    a->fb.fd = -1;
}
