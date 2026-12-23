#define _FILE_OFFSET_BITS 64

#include "mirror_drm.h"

#include <drm/drm.h>
#include <drm/drm_mode.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define CARD_MAX 16
#define CRTC_MAX 16
#define PLANE_MAX 64
#define PROP_MAX 64
#define FB_PLANES 4
#define PLANE_TYPE_PRIMARY 1

static int drm_ioctl(int fd, unsigned long req, void *arg)
{
    int r;

    do {
        r = ioctl(fd, req, arg);
    } while (r < 0 && errno == EINTR);
    return r;
}

static int open_card(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd >= 0) {
        /* The first opener of a card is made its master, and an app that opens it later could not
           modeset.  Fails harmlessly when another process already holds the master. */
        (void)ioctl(fd, DRM_IOCTL_DROP_MASTER, 0);
    }
    return fd;
}

static int card_has_connector(int fd)
{
    struct drm_mode_card_res res;

    memset(&res, 0, sizeof res);
    return drm_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) == 0 && res.count_connectors > 0;
}

int mirror_drm_find(char *path, size_t cap)
{
    for (int i = 0; i < CARD_MAX; i++) {
        char p[32];
        int fd;
        int has;

        snprintf(p, sizeof p, "/dev/dri/card%d", i);
        fd = open_card(p);
        if (fd < 0) {
            continue;
        }
        has = card_has_connector(fd);
        close(fd);
        if (has) {
            snprintf(path, cap, "%s", p);
            return 0;
        }
    }
    return -1;
}

int mirror_drm_open(MirrorDrm *d, const char *path)
{
    struct drm_set_client_cap cap;
    int fd = open_card(path);

    if (fd < 0) {
        return -1;
    }
    memset(&cap, 0, sizeof cap);
    cap.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
    cap.value = 1;
    if (drm_ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) < 0) {
        int e = errno;

        close(fd);
        errno = e;
        return -1;
    }
    memset(d, 0, sizeof *d);
    d->fd = fd;
    return 0;
}

static void release_map(MirrorDrm *d)
{
    if (d->map != NULL) {
        munmap(d->map, d->map_len);
    }
    d->map = NULL;
    d->map_len = 0;
    d->map_off = 0;
}

void mirror_drm_close(MirrorDrm *d)
{
    if (d->fd < 0) {
        return;
    }
    release_map(d);
    close(d->fd);
    memset(d, 0, sizeof *d);
    d->fd = -1;
}

static int prop_is_type(int fd, uint32_t prop_id)
{
    struct drm_mode_get_property p;

    memset(&p, 0, sizeof p);
    p.prop_id = prop_id;
    return drm_ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) == 0
           && strncmp(p.name, "type", sizeof p.name) == 0;
}

/* 1 for a primary plane, 0 for any other, -1 on error. */
static int plane_is_primary(MirrorDrm *d, uint32_t plane_id)
{
    struct drm_mode_obj_get_properties gp;
    uint32_t props[PROP_MAX];
    uint64_t vals[PROP_MAX];

    memset(&gp, 0, sizeof gp);
    gp.props_ptr = (uintptr_t)props;
    gp.prop_values_ptr = (uintptr_t)vals;
    gp.count_props = PROP_MAX;
    gp.obj_id = plane_id;
    gp.obj_type = DRM_MODE_OBJECT_PLANE;
    if (drm_ioctl(d->fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &gp) < 0) {
        return -1;
    }
    if (gp.count_props > PROP_MAX) {
        errno = E2BIG;
        return -1;
    }
    for (uint32_t i = 0; i < gp.count_props; i++) {
        if (d->type_prop == 0 && prop_is_type(d->fd, props[i])) {
            d->type_prop = props[i];
        }
        if (props[i] == d->type_prop) {
            return vals[i] == PLANE_TYPE_PRIMARY;
        }
    }
    return 0;
}

/* Finds the primary plane of an active CRTC that has a framebuffer.  Returns 0 and fills gp,
 * 1 when there is none, -1 on error. */
static int find_plane(MirrorDrm *d, struct drm_mode_get_plane *gp)
{
    struct drm_mode_card_res res;
    struct drm_mode_get_plane_res pres;
    uint32_t crtcs[CRTC_MAX];
    uint32_t active[CRTC_MAX];
    uint32_t planes[PLANE_MAX];
    uint32_t n_active = 0;

    memset(&res, 0, sizeof res);
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.count_crtcs = CRTC_MAX;
    if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        return -1;
    }
    if (res.count_crtcs > CRTC_MAX) {
        errno = E2BIG;
        return -1;
    }
    for (uint32_t i = 0; i < res.count_crtcs; i++) {
        struct drm_mode_crtc c;

        memset(&c, 0, sizeof c);
        c.crtc_id = crtcs[i];
        if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETCRTC, &c) < 0) {
            return -1;
        }
        if (c.mode_valid) {
            active[n_active++] = crtcs[i];
        }
    }
    if (n_active == 0) {
        return 1;
    }

    memset(&pres, 0, sizeof pres);
    pres.plane_id_ptr = (uintptr_t)planes;
    pres.count_planes = PLANE_MAX;
    if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pres) < 0) {
        return -1;
    }
    if (pres.count_planes > PLANE_MAX) {
        errno = E2BIG;
        return -1;
    }
    for (uint32_t i = 0; i < pres.count_planes; i++) {
        int on_active = 0;
        int primary;

        memset(gp, 0, sizeof *gp);
        gp->plane_id = planes[i];
        if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETPLANE, gp) < 0) {
            return -1;
        }
        if (gp->crtc_id == 0 || gp->fb_id == 0) {
            continue;
        }
        for (uint32_t k = 0; k < n_active; k++) {
            on_active |= active[k] == gp->crtc_id;
        }
        if (!on_active) {
            continue;
        }
        primary = plane_is_primary(d, planes[i]);
        if (primary < 0) {
            return -1;
        }
        if (primary) {
            return 0;
        }
    }
    return 1;
}

/* The cached plane when it still shows a framebuffer, else a fresh search.  Returns 0 and fills
 * gp, 1 when nothing is scanned out, -1 on error. */
static int current_plane(MirrorDrm *d, struct drm_mode_get_plane *gp)
{
    int r;

    if (d->plane_id != 0) {
        memset(gp, 0, sizeof *gp);
        gp->plane_id = d->plane_id;
        if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETPLANE, gp) < 0) {
            return -1;
        }
        if (gp->crtc_id != 0 && gp->fb_id != 0) {
            return 0;
        }
        d->plane_id = 0;
    }
    r = find_plane(d, gp);
    if (r == 0) {
        d->plane_id = gp->plane_id;
    }
    return r;
}

static void close_handles(int fd, const struct drm_mode_fb_cmd2 *fb)
{
    for (int i = 0; i < FB_PLANES; i++) {
        struct drm_gem_close gc;
        int seen = 0;

        for (int j = 0; j < i; j++) {
            seen |= fb->handles[j] == fb->handles[i];
        }
        if (fb->handles[i] == 0 || seen) {
            continue;
        }
        memset(&gc, 0, sizeof gc);
        gc.handle = fb->handles[i];
        drm_ioctl(fd, DRM_IOCTL_GEM_CLOSE, &gc);
    }
}

static MirrorDrmState fail_errno(MirrorDrm *d, MirrorDrmFrame *f, const char *what)
{
    int e = errno;

    d->plane_id = 0;
    snprintf(f->note, sizeof f->note, "%s failed: %s", what, strerror(e));
    return e == ENODEV ? MIRROR_DRM_LOST : MIRROR_DRM_FAIL;
}

static MirrorDrmState idle(MirrorDrm *d, MirrorDrmFrame *f, const char *why)
{
    release_map(d);
    d->plane_id = 0;
    snprintf(f->note, sizeof f->note, "%s", why);
    return MIRROR_DRM_IDLE;
}

static MirrorDrmState black(MirrorDrm *d, MirrorDrmFrame *f, const struct drm_mode_fb_cmd2 *fb)
{
    close_handles(d->fd, fb);
    release_map(d);
    f->w = fb->width;
    f->h = fb->height;
    return MIRROR_DRM_BLACK;
}

MirrorDrmState mirror_drm_frame(MirrorDrm *d, MirrorDrmFrame *f)
{
    struct drm_mode_get_plane gp;
    struct drm_mode_fb_cmd2 fb;
    struct drm_mode_map_dumb md;
    MirrorFmt fmt;
    size_t span;
    void *map;
    int r;

    memset(f, 0, sizeof *f);
    r = current_plane(d, &gp);
    if (r < 0) {
        return fail_errno(d, f, "plane lookup");
    }
    if (r > 0) {
        return idle(d, f, "no framebuffer is scanned out");
    }

    memset(&fb, 0, sizeof fb);
    fb.fb_id = gp.fb_id;
    if (drm_ioctl(d->fd, DRM_IOCTL_MODE_GETFB2, &fb) < 0) {
        if (errno == ENOENT) {
            return idle(d, f, "the scanout framebuffer was removed");
        }
        return fail_errno(d, f, "reading the framebuffer description");
    }
    if (fb.handles[0] == 0) {
        close_handles(d->fd, &fb);
        d->plane_id = 0;
        snprintf(f->note, sizeof f->note, "the kernel gave no buffer handle for framebuffer %u (root needed)",
                 fb.fb_id);
        return MIRROR_DRM_FAIL;
    }
    if (fb.width == 0 || fb.height == 0) {
        close_handles(d->fd, &fb);
        d->plane_id = 0;
        snprintf(f->note, sizeof f->note, "framebuffer %u is empty", fb.fb_id);
        return MIRROR_DRM_FAIL;
    }

    if (mirror_drm_fmt(fb.pixel_format, (fb.flags & DRM_MODE_FB_MODIFIERS) != 0, fb.modifier[0], &fmt) < 0) {
        char cc[5];

        for (int i = 0; i < 4; i++) {
            char c = (char)(fb.pixel_format >> (8 * i));

            cc[i] = c >= ' ' && c <= '~' ? c : '?';
        }
        cc[4] = '\0';
        snprintf(f->note, sizeof f->note, "framebuffer %u is %s, modifier %#llx: not readable, showing black",
                 fb.fb_id, cc, (unsigned long long)fb.modifier[0]);
        return black(d, f, &fb);
    }
    span = mirror_drm_span(fb.offsets[0], fb.pitches[0], fb.width, fb.height, fmt.bpp);
    if (span == 0) {
        snprintf(f->note, sizeof f->note, "framebuffer %u has an unusable layout (%ux%u, pitch %u, offset %u), showing black",
                 fb.fb_id, fb.width, fb.height, fb.pitches[0], fb.offsets[0]);
        return black(d, f, &fb);
    }

    memset(&md, 0, sizeof md);
    md.handle = fb.handles[0];
    if (drm_ioctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) {
        snprintf(f->note, sizeof f->note, "framebuffer %u cannot be mapped: %s, showing black", fb.fb_id,
                 strerror(errno));
        return black(d, f, &fb);
    }
    /* Each GETFB2 hands out a new handle; the mapping offset is what names the buffer behind it. */
    if (d->map == NULL || md.offset != d->map_off || span > d->map_len) {
        release_map(d);
        map = mmap(NULL, span, PROT_READ, MAP_SHARED, d->fd, (off_t)md.offset);
        if (map == MAP_FAILED) {
            snprintf(f->note, sizeof f->note, "framebuffer %u cannot be mapped: %s, showing black", fb.fb_id,
                     strerror(errno));
            return black(d, f, &fb);
        }
        d->map = map;
        d->map_len = span;
        d->map_off = md.offset;
    }
    close_handles(d->fd, &fb);

    f->base = d->map + fb.offsets[0];
    f->stride = fb.pitches[0];
    f->w = fb.width;
    f->h = fb.height;
    f->fmt = fmt;
    return MIRROR_DRM_FRAME;
}
