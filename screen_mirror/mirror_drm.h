#ifndef MIRROR_DRM_H
#define MIRROR_DRM_H

#include <stddef.h>
#include <stdint.h>

#include "mirror_fb.h"

/* Reads the scanout buffer of the active CRTC's primary plane through the DRM uapi
 * (raw ioctls, no libdrm).  The card is opened read-only; GETFB2 needs CAP_SYS_ADMIN
 * unless the caller is master, so the daemon runs as root. */

typedef struct {
    int fd;                /* -1 while the card is closed */
    uint32_t plane_id;     /* cached primary plane of the active CRTC, 0 = look it up */
    uint32_t type_prop;    /* id of the plane property "type" once found */
    uint64_t map_off;      /* MAP_DUMB offset of the mapped buffer, identifies it across framebuffers */
    uint8_t *map;
    size_t map_len;
} MirrorDrm;

typedef enum {
    MIRROR_DRM_FRAME,      /* f describes a readable frame */
    MIRROR_DRM_BLACK,      /* a frame is on screen that cannot be read; f->w/h give its size */
    MIRROR_DRM_IDLE,       /* nothing is scanned out */
    MIRROR_DRM_LOST,       /* the card is gone */
    MIRROR_DRM_FAIL        /* the lookup failed; try again on the next grab */
} MirrorDrmState;

typedef struct {
    const uint8_t *base;   /* first pixel, valid until the next call or close */
    uint32_t stride;       /* bytes per row */
    uint32_t w, h;
    MirrorFmt fmt;
    char note[96];         /* why the state is not FRAME, for the log */
} MirrorDrmFrame;

/* Writes the path of the first /dev/dri/cardN that has a connector into path.
 * Returns 0, or -1 when there is none. */
int mirror_drm_find(char *path, size_t cap);

/* Opens the card.  The first opener of a card becomes its master; the daemon gives that up
 * so that an app can modeset.  Returns 0, or -1 with errno set. */
int mirror_drm_open(MirrorDrm *d, const char *path);

/* Unmaps the buffer and closes the card.  Safe on a closed MirrorDrm. */
void mirror_drm_close(MirrorDrm *d);

/* Looks up the current scanout buffer and maps it when it is not the mapped one. */
MirrorDrmState mirror_drm_frame(MirrorDrm *d, MirrorDrmFrame *f);

#endif
