/* fb_attach.c: see fb_attach.h. */
#include "fb_attach.h"
#include "kms_probe.h"
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <linux/kd.h>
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

/* The DRM fbdev emulation's mode as the plane shows it after a take: the CRTC mode of the plane that scans out a
 * buffer with /dev/fb0's pitch and depth.  0 and *w, *h set, or -1. */
static int shown_mode(const FbAttach *a, uint32_t *w, uint32_t *h)
{
    char card[64], conn[256];
    if (kms_probe("", NULL, card, sizeof card, conn, sizeof conn) != 0) return -1;
    int fd = open(card, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    struct drm_set_client_cap planes = { DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
    ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &planes);
    uint32_t ids[128];
    struct drm_mode_get_plane_res pr;
    memset(&pr, 0, sizeof pr);
    pr.plane_id_ptr = (uint64_t)(uintptr_t)ids;
    pr.count_planes = 128;
    int ret = -1;
    if (ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) == 0) {
        for (uint32_t i = 0; i < pr.count_planes && i < 128 && ret < 0; i++) {
            struct drm_mode_get_plane gp;
            memset(&gp, 0, sizeof gp);
            gp.plane_id = ids[i];
            if (ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &gp) != 0 || !gp.fb_id || !gp.crtc_id) continue;
            struct drm_mode_fb_cmd fb;
            memset(&fb, 0, sizeof fb);
            fb.fb_id = gp.fb_id;
            if (ioctl(fd, DRM_IOCTL_MODE_GETFB, &fb) != 0) continue;
            if (fb.handle) { struct drm_gem_close gc = { fb.handle, 0 }; ioctl(fd, DRM_IOCTL_GEM_CLOSE, &gc); }
            if (fb.pitch != a->fb.line_length || fb.bpp != a->var.bits_per_pixel) continue;
            struct drm_mode_crtc c;
            memset(&c, 0, sizeof c);
            c.crtc_id = gp.crtc_id;
            if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &c) == 0 && c.mode_valid && c.mode.hdisplay && c.mode.vdisplay) {
                *w = c.mode.hdisplay; *h = c.mode.vdisplay; ret = 0;
            }
        }
    }
    close(fd);
    return ret;
}

int fb_attach_take_scanout(FbAttach *a)
{
    struct fb_fix_screeninfo fix;
    if (a->fb.fd < 0 || ioctl(a->fb.fd, FBIOGET_FSCREENINFO, &fix) < 0) return -1;
    char id[sizeof fix.id + 1];
    memcpy(id, fix.id, sizeof fix.id); id[sizeof fix.id] = '\0';
    if (!kms_fbdev_emulated(id)) return 0;
    /* The DRM fbdev helper puts its own buffer back on the plane over a present DRM master only when its set_par
     * sees FB_ACTIVATE_KD_TEXT, and the fbdev ioctl strips that flag from every user call (measured: an
     * FBIOPUT_VSCREENINFO carrying it commits nothing).  The one way in from user space is fbcon leaving graphics
     * mode: a KD_GRAPHICS -> KD_TEXT switch on the console, the path a display server takes on its way out.  Back to
     * KD_GRAPHICS at once so fbcon stops drawing; the console text it paints meanwhile is drawn over next. */
    int tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (tty < 0) { perror("fb_attach: /dev/tty0"); return -1; }
    int mode = KD_TEXT;
    ioctl(tty, KDGETMODE, &mode);
    if (mode == KD_TEXT) ioctl(tty, KDSETMODE, KD_GRAPHICS);   /* KD_TEXT over KD_TEXT does nothing */
    int r = ioctl(tty, KDSETMODE, KD_TEXT);
    if (r < 0) perror("fb_attach: KD_TEXT");
    ioctl(tty, KDSETMODE, KD_GRAPHICS);
    close(tty);
    if (r < 0) return -1;
    /* The plane now shows the emulation's whole mode, which can be larger than the xres x yres an earlier app left in
     * /dev/fb0's var: draw on all of it, as far as the mapping and the stride allow. */
    uint32_t w, h;
    if (shown_mode(a, &w, &h) == 0 && (w != a->fb.width || h != a->fb.height)) {
        size_t bpp = a->fb.bytes_per_pixel;
        size_t off = (size_t)a->var.yoffset * a->fb.line_length + (size_t)a->var.xoffset * bpp;
        uint32_t *bb = NULL;
        if ((size_t)w * bpp <= a->fb.line_length && off + (size_t)a->fb.line_length * h <= a->map_len
            && (bb = calloc(1, (size_t)w * h * bpp)) != NULL) {
            free(a->fb.back_buffer);
            a->fb.back_buffer = bb; a->fb.back_buffer_size = (size_t)w * h * bpp;
            a->page_off = off;
            a->fb.buffer = (uint32_t *)(void *)(a->map + off);
            a->fb.width = a->fb.phys_width = w;
            a->fb.height = a->fb.phys_height = h;
        }
    }
    return 1;
}

int fb_attach_scanout(char *out, size_t n)
{
    char card[64], conn[256];
    out[0] = '\0';
    if (kms_probe("", NULL, card, sizeof card, conn, sizeof conn) != 0) return -1;
    int fd = open(card, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    struct drm_set_client_cap planes = { DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
    ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &planes);
    uint32_t ids[128];
    struct drm_mode_get_plane_res pr;
    memset(&pr, 0, sizeof pr);
    pr.plane_id_ptr = (uint64_t)(uintptr_t)ids;
    pr.count_planes = 128;
    size_t used = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) == 0) {
        for (uint32_t i = 0; i < pr.count_planes && i < 128 && used + 32 < n; i++) {
            struct drm_mode_get_plane gp;
            memset(&gp, 0, sizeof gp);
            gp.plane_id = ids[i];
            if (ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &gp) == 0 && gp.fb_id)
                used += (size_t)snprintf(out + used, n - used, "%splane %u fb %u", used ? ", " : "", gp.plane_id, gp.fb_id);
        }
    }
    close(fd);
    if (!used) snprintf(out, n, "no plane shows a buffer");
    return 0;
}
