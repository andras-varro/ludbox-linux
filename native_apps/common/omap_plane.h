/* omap_plane.h: the RW20's DSS overlay plane (/dev/fb1, omapfb ioctls) and the one rule both users share:
 * the plane sits ABOVE fb0, so anything drawn on fb0 while it is enabled stays hidden behind it.  Holds no
 * state of its own: the caller owns the struct it saved.  Absent on every other board: open fails, callers no-op. */
#ifndef OMAP_PLANE_H
#define OMAP_PLANE_H
#include <stdint.h>
#include <sys/ioctl.h>

#define OMAP_IO(nr)      _IO('O', nr)
#define OMAP_IOW(nr, t)  _IOW('O', nr, t)
struct ofb_plane { uint32_t pos_x, pos_y; uint8_t enabled, channel_out, mirror, mem_idx;
    uint32_t out_width, out_height; uint32_t reserved2[12]; };
struct ofb_mem { uint32_t size; uint8_t type, reserved[3]; };
#define OMAPFB_SETUP_PLANE  OMAP_IOW(52, struct ofb_plane)
#define OMAPFB_QUERY_PLANE  OMAP_IOW(53, struct ofb_plane)
#define OMAPFB_SETUP_MEM    OMAP_IOW(55, struct ofb_mem)
#define OMAPFB_QUERY_MEM    OMAP_IOW(56, struct ofb_mem)
#define OMAPFB_WAITFORVSYNC OMAP_IO(57)

/* Switch the plane described by *live off (a copy with enabled = 0 is sent; *live is untouched).  No-op when fd < 0. */
void omap_plane_hide(int fd, const struct ofb_plane *live);
/* Send *live exactly as it is (puts a hidden plane back).  No-op when fd < 0. */
void omap_plane_put(int fd, const struct ofb_plane *live);

/* A saved plane, for a caller that does not configure it itself (arca_cad). */
typedef struct { int fd; int have; struct ofb_plane saved; } OmapPlane;
/* Open dev (/dev/fb1) and query the plane.  0, or -1 when absent (fd stays -1: every call below is then a no-op). */
int  omap_plane_open(OmapPlane *p, const char *dev);
/* Hide the plane if it is enabled (the saved copy is kept). */
void omap_plane_save_hide(OmapPlane *p);
/* Put the saved plane back if it was enabled. */
void omap_plane_restore(OmapPlane *p);
void omap_plane_close(OmapPlane *p);
#endif
