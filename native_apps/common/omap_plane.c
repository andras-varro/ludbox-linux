/* omap_plane.c: see omap_plane.h. */
#include "omap_plane.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

void omap_plane_hide(int fd, const struct ofb_plane *live)
{
    if (fd < 0) return;
    struct ofb_plane off = *live; off.enabled = 0;
    ioctl(fd, OMAPFB_SETUP_PLANE, &off);
}

void omap_plane_put(int fd, const struct ofb_plane *live)
{
    if (fd < 0) return;
    ioctl(fd, OMAPFB_SETUP_PLANE, live);
}

int omap_plane_open(OmapPlane *p, const char *dev)
{
    memset(p, 0, sizeof *p);
    p->fd = open(dev, O_RDWR | O_CLOEXEC);
    if (p->fd < 0) return -1;
    if (ioctl(p->fd, OMAPFB_QUERY_PLANE, &p->saved) < 0) { close(p->fd); p->fd = -1; return -1; }
    p->have = 1;
    return 0;
}

void omap_plane_save_hide(OmapPlane *p)
{
    if (p->fd < 0 || !p->have) return;
    if (ioctl(p->fd, OMAPFB_QUERY_PLANE, &p->saved) < 0) return;
    if (p->saved.enabled) omap_plane_hide(p->fd, &p->saved);
}

void omap_plane_restore(OmapPlane *p)
{
    if (p->fd < 0 || !p->have || !p->saved.enabled) return;
    omap_plane_put(p->fd, &p->saved);
}

void omap_plane_close(OmapPlane *p)
{
    if (p->fd >= 0) close(p->fd);
    p->fd = -1; p->have = 0;
}
