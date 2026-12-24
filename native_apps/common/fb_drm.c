#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64    /* MAP_DUMB offsets are 64-bit; the target is 32-bit ARM */
#endif

#include "fb_drm.h"
#include "kms_probe.h"
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define LOGGER_LIB_CLIENT
#include "logger.h"

/* CLOSEFB is Linux 6.8 uapi; the build host's kernel headers can be older. The
 * ioctl is runtime-optional (failure falls back to RMFB), so a local copy is safe. */
#ifndef DRM_IOCTL_MODE_CLOSEFB
struct drm_mode_closefb {
    __u32 fb_id;
    __u32 pad;
};
#define DRM_IOCTL_MODE_CLOSEFB DRM_IOWR(0xD0, struct drm_mode_closefb)
#endif

// Plain-type prototypes: config.h cannot be included here (fb_drm.o is also
// built inside ScummVM, whose own config.h shadows ours).
const char *config_display_output_stored(void);
const char *config_display_mode_stored(void);
const char *config_display_fit_stored(void);

#define KMS_PLANE_PRIMARY 1     /* value of the plane "type" property; the enum is not uapi */
#define KMS_POLL_GAP_S    3
#define KMS_MAX_OBJS      16
#define KMS_MAX_PLANES    128   /* vc4 on a Pi 4 lists 60 */
#define KMS_MAX_PROPS     64
#define KMS_REQ_OBJS      32
#define KMS_REQ_PROPS     128
#define ZC_FLIP_LOST_MS   250   /* a scanout flip event this late is not coming: forget the commit */

#define U64(p) ((uint64_t)(uintptr_t)(p))

typedef struct {
    uint32_t fb_id, handle, pitch;
    uint64_t size;
    void *map;
    int w, h, bpp;
    int closed;     /* CLOSEFB done: the plane may still show it, RMFB must not run */
} KmsBuf;

typedef struct {
    uint32_t conn_crtc, crtc_mode, crtc_active;
    uint32_t fb, crtc, src_x, src_y, src_w, src_h, crtc_x, crtc_y, crtc_w, crtc_h;
} KmsProps;

typedef struct {
    uint32_t crtcs[KMS_MAX_OBJS], conns[KMS_MAX_OBJS];
    int n_crtcs, n_conns;
} KmsRes;

typedef struct {
    uint32_t id, encoder_id, encoders[8];
    int n_enc, n_modes;
    struct drm_mode_modeinfo *modes;
    char name[32];
} KmsConnInfo;

static struct {
    int fd;
    pid_t pid;
    int master;
    int active;
    char card[64];
    char conn_path[256];
    char conn_name[32];
    uint32_t conn_id, crtc_id, plane_id;
    int has_xrgb8888, has_rgb565;
    struct drm_mode_modeinfo mode;
    int fill;
    uint32_t modes_sig;
    char set_output[64], set_mode[64], set_fit[64];
    KmsProps p;
    KmsBuf cur;
    uint32_t zc_shown, zc_pending;  /* scanout fb ids on the plane and in a non-blocking commit */
    long zc_since;                  /* ms clock at the pending commit */
    time_t last_poll;
    char desc[96];
} K = { .fd = -1 };

static int kioctl(unsigned long req, void *arg) {
    int r;
    do {
        r = ioctl(K.fd, req, arg);
    } while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r;
}

static time_t mono_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

/* ── Object lookups ───────────────────────────────────────────────────── */

static int res_read(KmsRes *r) {
    struct drm_mode_card_res q;
    memset(r, 0, sizeof *r);
    memset(&q, 0, sizeof q);
    q.crtc_id_ptr = U64(r->crtcs);
    q.count_crtcs = KMS_MAX_OBJS;
    q.connector_id_ptr = U64(r->conns);
    q.count_connectors = KMS_MAX_OBJS;
    if (kioctl(DRM_IOCTL_MODE_GETRESOURCES, &q) != 0) {
        return -1;
    }
    if (q.count_crtcs > KMS_MAX_OBJS || q.count_connectors > KMS_MAX_OBJS) {
        errno = E2BIG;
        return -1;
    }
    r->n_crtcs = (int)q.count_crtcs;
    r->n_conns = (int)q.count_connectors;
    return 0;
}

/* Id of the property `name` on an object, and its value; 0 when absent. */
static uint32_t prop_find(uint32_t obj, uint32_t type, const char *name, uint64_t *value) {
    uint32_t ids[KMS_MAX_PROPS];
    uint64_t vals[KMS_MAX_PROPS];
    struct drm_mode_obj_get_properties q;
    memset(&q, 0, sizeof q);
    q.obj_id = obj;
    q.obj_type = type;
    q.count_props = KMS_MAX_PROPS;
    q.props_ptr = U64(ids);
    q.prop_values_ptr = U64(vals);
    if (kioctl(DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &q) != 0) {
        return 0;
    }
    uint32_t n = q.count_props < KMS_MAX_PROPS ? q.count_props : KMS_MAX_PROPS;
    for (uint32_t i = 0; i < n; i++) {
        struct drm_mode_get_property p;
        memset(&p, 0, sizeof p);
        p.prop_id = ids[i];
        if (kioctl(DRM_IOCTL_MODE_GETPROPERTY, &p) == 0 && strcmp(p.name, name) == 0) {
            if (value) {
                *value = vals[i];
            }
            return ids[i];
        }
    }
    return 0;
}

static void conn_free(KmsConnInfo *c) {
    free(c->modes);
    c->modes = NULL;
}

/* A connector's state.  probe = 1 makes the kernel re-read the EDID (only for
 * a master, and only when count_modes is 0); 0 reports what it has. */
static int conn_read(uint32_t id, int probe, KmsConnInfo *c) {
    memset(c, 0, sizeof *c);
    struct drm_mode_modeinfo one;
    struct drm_mode_get_connector q;
    memset(&q, 0, sizeof q);
    q.connector_id = id;
    if (!probe) {
        q.count_modes = 1;
        q.modes_ptr = U64(&one);
    }
    if (kioctl(DRM_IOCTL_MODE_GETCONNECTOR, &q) != 0) {
        return -1;
    }
    for (int attempt = 0; attempt < 3; attempt++) {
        uint32_t cap = q.count_modes ? q.count_modes : 1;
        free(c->modes);
        c->modes = calloc(cap, sizeof *c->modes);
        if (!c->modes) {
            return -1;
        }
        memset(&q, 0, sizeof q);
        q.connector_id = id;
        q.count_modes = cap;
        q.modes_ptr = U64(c->modes);
        q.count_encoders = 8;
        q.encoders_ptr = U64(c->encoders);
        if (kioctl(DRM_IOCTL_MODE_GETCONNECTOR, &q) != 0) {
            conn_free(c);
            return -1;
        }
        if (q.count_modes <= cap) {
            break;
        }
    }
    c->id = id;
    c->encoder_id = q.encoder_id;
    c->n_modes = (int)q.count_modes;
    c->n_enc = q.count_encoders < 8 ? (int)q.count_encoders : 8;
    const char *kind = q.connector_type == DRM_MODE_CONNECTOR_HDMIA ? "HDMI-A"
                     : q.connector_type == DRM_MODE_CONNECTOR_HDMIB ? "HDMI-B" : NULL;
    if (kind) {
        snprintf(c->name, sizeof c->name, "%s-%u", kind, q.connector_type_id);
    }
    return 0;
}

static uint32_t encoder_crtc(uint32_t enc, uint32_t *possible) {
    struct drm_mode_get_encoder e;
    memset(&e, 0, sizeof e);
    e.encoder_id = enc;
    if (kioctl(DRM_IOCTL_MODE_GETENCODER, &e) != 0) {
        return 0;
    }
    if (possible) {
        *possible = e.possible_crtcs;
    }
    return e.crtc_id;
}

/* The CRTC the connector is routed to, else the first one an encoder of it can use. */
static int conn_crtc(const KmsRes *r, const KmsConnInfo *c, uint32_t *crtc, int *index) {
    uint32_t cur = c->encoder_id ? encoder_crtc(c->encoder_id, NULL) : 0;
    for (int i = 0; cur && i < r->n_crtcs; i++) {
        if (r->crtcs[i] == cur) {
            *crtc = cur;
            *index = i;
            return 0;
        }
    }
    for (int e = 0; e < c->n_enc; e++) {
        uint32_t possible = 0;
        encoder_crtc(c->encoders[e], &possible);
        for (int i = 0; i < r->n_crtcs && i < 32; i++) {
            if (possible & (1u << i)) {
                *crtc = r->crtcs[i];
                *index = i;
                return 0;
            }
        }
    }
    return -1;
}

static int plane_formats(uint32_t plane, int *xrgb, int *rgb565) {
    uint32_t fmts[128];
    struct drm_mode_get_plane gp;
    memset(&gp, 0, sizeof gp);
    gp.plane_id = plane;
    gp.count_format_types = 128;
    gp.format_type_ptr = U64(fmts);
    if (kioctl(DRM_IOCTL_MODE_GETPLANE, &gp) != 0) {
        return -1;
    }
    uint32_t n = gp.count_format_types < 128 ? gp.count_format_types : 128;
    *xrgb = *rgb565 = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (fmts[i] == DRM_FORMAT_XRGB8888) {
            *xrgb = 1;
        } else if (fmts[i] == DRM_FORMAT_RGB565) {
            *rgb565 = 1;
        }
    }
    return 0;
}

static uint32_t primary_plane(int crtc_index) {
    uint32_t ids[KMS_MAX_PLANES];
    struct drm_mode_get_plane_res pr;
    memset(&pr, 0, sizeof pr);
    pr.plane_id_ptr = U64(ids);
    pr.count_planes = KMS_MAX_PLANES;
    if (kioctl(DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) != 0) {
        return 0;
    }
    uint32_t n = pr.count_planes < KMS_MAX_PLANES ? pr.count_planes : KMS_MAX_PLANES;
    for (uint32_t i = 0; i < n; i++) {
        struct drm_mode_get_plane gp;
        memset(&gp, 0, sizeof gp);
        gp.plane_id = ids[i];
        if (kioctl(DRM_IOCTL_MODE_GETPLANE, &gp) != 0 || !(gp.possible_crtcs & (1u << crtc_index))) {
            continue;
        }
        uint64_t type = 0;
        if (prop_find(ids[i], DRM_MODE_OBJECT_PLANE, "type", &type) && type == KMS_PLANE_PRIMARY) {
            return ids[i];
        }
    }
    return 0;
}

static uint32_t modes_sig(const KmsConnInfo *c) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < c->n_modes; i++) {
        const struct drm_mode_modeinfo *m = &c->modes[i];
        uint32_t v[6] = { m->hdisplay, m->vdisplay, m->vrefresh, m->clock, m->flags,
                          m->type & DRM_MODE_TYPE_PREFERRED };
        for (int k = 0; k < 6; k++) {
            h = (h ^ v[k]) * 16777619u;
        }
    }
    return h ^ (uint32_t)c->n_modes;
}

static int mode_same(const struct drm_mode_modeinfo *a, const struct drm_mode_modeinfo *b) {
    return a->clock == b->clock && a->hdisplay == b->hdisplay && a->hsync_start == b->hsync_start &&
           a->hsync_end == b->hsync_end && a->htotal == b->htotal && a->hskew == b->hskew &&
           a->vdisplay == b->vdisplay && a->vsync_start == b->vsync_start &&
           a->vsync_end == b->vsync_end && a->vtotal == b->vtotal && a->vscan == b->vscan &&
           a->flags == b->flags;
}

/* ── Settings ─────────────────────────────────────────────────────────── */

static char warned_mode[64], warned_fit[64];

static int mode_pick(const KmsConnInfo *c, const char *setting, struct drm_mode_modeinfo *out) {
    if (c->n_modes == 0) {
        return -1;
    }
    KmsSize want = { 0, 0 };
    int pick = -1;
    if (kms_mode_parse(setting, &want) != 0) {
        if (strcmp(warned_mode, setting) != 0) {
            LIB_LOG(LOG_LEVEL_WARN, "KMS: display_mode '%s' is neither auto nor WxH: using auto", setting);
            snprintf(warned_mode, sizeof warned_mode, "%s", setting);
        }
        want.w = want.h = 0;
    }
    for (int i = 0; want.w > 0 && i < c->n_modes && pick < 0; i++) {
        const struct drm_mode_modeinfo *m = &c->modes[i];
        if (m->hdisplay == want.w && m->vdisplay == want.h && !(m->flags & DRM_MODE_FLAG_INTERLACE)) {
            pick = i;
        }
    }
    if (want.w > 0 && pick < 0 && strcmp(warned_mode, setting) != 0) {
        LIB_LOG(LOG_LEVEL_WARN, "KMS: %s offers no %dx%d mode: using auto", c->name, want.w, want.h);
        snprintf(warned_mode, sizeof warned_mode, "%s", setting);
    }
    for (int i = 0; i < c->n_modes && pick < 0; i++) {
        if (c->modes[i].type & DRM_MODE_TYPE_PREFERRED) {
            pick = i;
        }
    }
    *out = c->modes[pick < 0 ? 0 : pick];
    return 0;
}

static int fit_pick(const char *setting) {
    if (strcmp(setting, "fill") == 0) {
        return 1;
    }
    if (strcmp(setting, "fit") != 0 && strcmp(warned_fit, setting) != 0) {
        LIB_LOG(LOG_LEVEL_WARN, "KMS: display_fit '%s' is neither fit nor fill: using fit", setting);
        snprintf(warned_fit, sizeof warned_fit, "%s", setting);
    }
    return 0;
}

/* Connector, CRTC, primary plane, property ids and mode from the settings,
 * stored in K only when all of them resolve. */
static int kms_select(void) {
    char out[64], mset[64], fset[64], card[64], conn[256];
    snprintf(out, sizeof out, "%s", config_display_output_stored());
    snprintf(mset, sizeof mset, "%s", config_display_mode_stored());
    snprintf(fset, sizeof fset, "%s", config_display_fit_stored());
    if (kms_probe("", out, card, sizeof card, conn, sizeof conn) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: no HDMI connector under /sys/class/drm");
        return -1;
    }
    if (strcmp(card, K.card) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: the display moved from %s to %s", K.card, card);
        return -1;
    }
    const char *dash = strchr(strrchr(conn, '/') + 1, '-');
    const char *name = dash ? dash + 1 : "";

    KmsRes r;
    if (res_read(&r) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: %s: GETRESOURCES failed: %s", K.card, strerror(errno));
        return -1;
    }
    KmsConnInfo c;
    int found = 0;
    for (int i = 0; i < r.n_conns && !found; i++) {
        if (conn_read(r.conns[i], 0, &c) != 0) {
            continue;
        }
        found = strcmp(c.name, name) == 0;
        if (!found) {
            conn_free(&c);
        }
    }
    if (!found) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: %s has no connector %s", K.card, name);
        return -1;
    }

    uint32_t crtc = 0, plane = 0;
    int index = 0, xrgb = 0, rgb565 = 0;
    struct drm_mode_modeinfo mode;
    KmsProps p;
    memset(&mode, 0, sizeof mode);
    memset(&p, 0, sizeof p);
    int rc = -1;
    if (conn_crtc(&r, &c, &crtc, &index) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: no CRTC can drive %s", name);
    } else if ((plane = primary_plane(index)) == 0 || plane_formats(plane, &xrgb, &rgb565) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: no primary plane for CRTC %u", crtc);
    } else if (mode_pick(&c, mset, &mode) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: %s reports no modes", name);
    } else {
        p.conn_crtc   = prop_find(c.id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", NULL);
        p.crtc_mode   = prop_find(crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", NULL);
        p.crtc_active = prop_find(crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", NULL);
        p.fb     = prop_find(plane, DRM_MODE_OBJECT_PLANE, "FB_ID", NULL);
        p.crtc   = prop_find(plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", NULL);
        p.src_x  = prop_find(plane, DRM_MODE_OBJECT_PLANE, "SRC_X", NULL);
        p.src_y  = prop_find(plane, DRM_MODE_OBJECT_PLANE, "SRC_Y", NULL);
        p.src_w  = prop_find(plane, DRM_MODE_OBJECT_PLANE, "SRC_W", NULL);
        p.src_h  = prop_find(plane, DRM_MODE_OBJECT_PLANE, "SRC_H", NULL);
        p.crtc_x = prop_find(plane, DRM_MODE_OBJECT_PLANE, "CRTC_X", NULL);
        p.crtc_y = prop_find(plane, DRM_MODE_OBJECT_PLANE, "CRTC_Y", NULL);
        p.crtc_w = prop_find(plane, DRM_MODE_OBJECT_PLANE, "CRTC_W", NULL);
        p.crtc_h = prop_find(plane, DRM_MODE_OBJECT_PLANE, "CRTC_H", NULL);
        if (!p.conn_crtc || !p.crtc_mode || !p.crtc_active || !p.fb || !p.crtc || !p.src_x ||
            !p.src_y || !p.src_w || !p.src_h || !p.crtc_x || !p.crtc_y || !p.crtc_w || !p.crtc_h) {
            LIB_LOG(LOG_LEVEL_ERROR, "KMS: an atomic property is missing on %s / CRTC %u / plane %u",
                    name, crtc, plane);
        } else {
            rc = 0;
        }
    }
    if (rc == 0) {
        K.conn_id = c.id;
        K.crtc_id = crtc;
        K.plane_id = plane;
        K.has_xrgb8888 = xrgb;
        K.has_rgb565 = rgb565;
        K.mode = mode;
        K.fill = fit_pick(fset);
        K.modes_sig = modes_sig(&c);
        K.p = p;
        snprintf(K.conn_path, sizeof K.conn_path, "%s", conn);
        snprintf(K.conn_name, sizeof K.conn_name, "%s", name);
        snprintf(K.set_output, sizeof K.set_output, "%s", out);
        snprintf(K.set_mode, sizeof K.set_mode, "%s", mset);
        snprintf(K.set_fit, sizeof K.set_fit, "%s", fset);
        snprintf(K.desc, sizeof K.desc, "%s %ux%u@%u %s", K.conn_name, mode.hdisplay,
                 mode.vdisplay, mode.vrefresh, K.fill ? "fill" : "fit");
    }
    conn_free(&c);
    return rc;
}

/* ── Atomic requests ──────────────────────────────────────────────────── */

typedef struct {
    uint32_t objs[KMS_REQ_OBJS], counts[KMS_REQ_OBJS], props[KMS_REQ_PROPS];
    uint64_t vals[KMS_REQ_PROPS];
    int n_objs, n_props, bad;
} KmsReq;

/* Properties of one object must be added consecutively. */
static void req_add(KmsReq *q, uint32_t obj, uint32_t prop, uint64_t val) {
    if (!prop || q->n_props >= KMS_REQ_PROPS) {
        q->bad = 1;
        return;
    }
    if (q->n_objs == 0 || q->objs[q->n_objs - 1] != obj) {
        if (q->n_objs >= KMS_REQ_OBJS) {
            q->bad = 1;
            return;
        }
        q->objs[q->n_objs] = obj;
        q->counts[q->n_objs++] = 0;
    }
    q->counts[q->n_objs - 1]++;
    q->props[q->n_props] = prop;
    q->vals[q->n_props++] = val;
}

static int req_commit(KmsReq *q, uint32_t flags) {
    if (q->bad) {
        errno = EINVAL;
        return -1;
    }
    struct drm_mode_atomic a;
    memset(&a, 0, sizeof a);
    a.flags = flags;
    a.count_objs = (uint32_t)q->n_objs;
    a.objs_ptr = U64(q->objs);
    a.count_props_ptr = U64(q->counts);
    a.props_ptr = U64(q->props);
    a.prop_values_ptr = U64(q->vals);
    return kioctl(DRM_IOCTL_MODE_ATOMIC, &a);
}

static int crtc_lit(uint32_t crtc, struct drm_mode_modeinfo *mode) {
    struct drm_mode_crtc c;
    memset(&c, 0, sizeof c);
    c.crtc_id = crtc;
    if (kioctl(DRM_IOCTL_MODE_GETCRTC, &c) != 0 || !c.mode_valid) {
        return 0;
    }
    if (mode) {
        *mode = c.mode;
    }
    return 1;
}

/* A plane-only commit is enough when our CRTC already shows our mode, is
 * active and routed to our connector, and no other CRTC is lit. */
static int needs_modeset(const KmsRes *r) {
    struct drm_mode_modeinfo cur;
    uint64_t active = 0, routed = 0;
    if (!crtc_lit(K.crtc_id, &cur) || !mode_same(&cur, &K.mode) ||
        !prop_find(K.crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", &active) || !active ||
        !prop_find(K.conn_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &routed) || routed != K.crtc_id) {
        return 1;
    }
    for (int i = 0; i < r->n_crtcs; i++) {
        if (r->crtcs[i] != K.crtc_id && crtc_lit(r->crtcs[i], NULL)) {
            return 1;
        }
    }
    return 0;
}

/* Every other lit CRTC off with its planes and connectors.  A plane left on
 * a disabled CRTC fails the atomic check. */
static void req_others_off(KmsReq *q, const KmsRes *r) {
    uint32_t planes[KMS_MAX_PLANES];
    struct drm_mode_get_plane_res pr;
    memset(&pr, 0, sizeof pr);
    pr.plane_id_ptr = U64(planes);
    pr.count_planes = KMS_MAX_PLANES;
    uint32_t n_planes = 0;
    if (kioctl(DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) == 0) {
        n_planes = pr.count_planes < KMS_MAX_PLANES ? pr.count_planes : KMS_MAX_PLANES;
    }
    for (int i = 0; i < r->n_crtcs; i++) {
        uint32_t c = r->crtcs[i];
        if (c == K.crtc_id || !crtc_lit(c, NULL)) {
            continue;
        }
        for (uint32_t k = 0; k < n_planes; k++) {
            struct drm_mode_get_plane gp;
            memset(&gp, 0, sizeof gp);
            gp.plane_id = planes[k];
            if (planes[k] != K.plane_id && kioctl(DRM_IOCTL_MODE_GETPLANE, &gp) == 0 && gp.crtc_id == c) {
                req_add(q, planes[k], K.p.fb, 0);
                req_add(q, planes[k], K.p.crtc, 0);
            }
        }
        for (int k = 0; k < r->n_conns; k++) {
            uint64_t on = 0;
            if (r->conns[k] != K.conn_id &&
                prop_find(r->conns[k], DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &on) && on == c) {
                req_add(q, r->conns[k], K.p.conn_crtc, 0);
            }
        }
        req_add(q, c, K.p.crtc_active, 0);
        req_add(q, c, K.p.crtc_mode, 0);
    }
}

static void req_plane(KmsReq *q, const KmsBuf *b) {
    int x, y, w, h;
    kms_fit_rect(b->w, b->h, K.mode.hdisplay, K.mode.vdisplay, K.fill, &x, &y, &w, &h);
    req_add(q, K.plane_id, K.p.fb, b->fb_id);
    req_add(q, K.plane_id, K.p.crtc, K.crtc_id);
    req_add(q, K.plane_id, K.p.src_x, 0);
    req_add(q, K.plane_id, K.p.src_y, 0);
    req_add(q, K.plane_id, K.p.src_w, (uint64_t)b->w << 16);
    req_add(q, K.plane_id, K.p.src_h, (uint64_t)b->h << 16);
    req_add(q, K.plane_id, K.p.crtc_x, (uint64_t)x);
    req_add(q, K.plane_id, K.p.crtc_y, (uint64_t)y);
    req_add(q, K.plane_id, K.p.crtc_w, (uint64_t)w);
    req_add(q, K.plane_id, K.p.crtc_h, (uint64_t)h);
}

/* The foreign (GPU) scanout buffer on the plane, if one is showing: the SIGCONT re-put must
 * bring that back, not K.cur.  commit_buf puts K.cur on the plane, so it clears this. */
static struct { uint32_t fb_id; int sw, sh, x, y, w, h; } K_zc;

static int commit_buf(const KmsBuf *b) {
    KmsRes r;
    if (res_read(&r) != 0) {
        return -1;
    }
    int full = needs_modeset(&r);
    for (;;) {
        KmsReq q;
        memset(&q, 0, sizeof q);
        struct drm_mode_create_blob blob;
        memset(&blob, 0, sizeof blob);
        if (full) {
            blob.data = U64(&K.mode);
            blob.length = sizeof K.mode;
            if (kioctl(DRM_IOCTL_MODE_CREATEPROPBLOB, &blob) != 0) {
                return -1;
            }
            req_others_off(&q, &r);
            req_add(&q, K.conn_id, K.p.conn_crtc, K.crtc_id);
            req_add(&q, K.crtc_id, K.p.crtc_mode, blob.blob_id);
            req_add(&q, K.crtc_id, K.p.crtc_active, 1);
        }
        req_plane(&q, b);
        int rc = req_commit(&q, full ? DRM_MODE_ATOMIC_ALLOW_MODESET : 0);
        int err = errno;
        if (blob.blob_id) {
            struct drm_mode_destroy_blob d = { .blob_id = blob.blob_id };
            kioctl(DRM_IOCTL_MODE_DESTROYPROPBLOB, &d);
        }
        if (rc == 0) {
            K.active = 1;
            K_zc.fb_id = 0;
            return 0;
        }
        if (full) {
            errno = err;
            return -1;
        }
        full = 1;
    }
}

/* ── Buffers ──────────────────────────────────────────────────────────── */

static void buf_destroy(KmsBuf *b) {
    if (b->map) {
        munmap(b->map, (size_t)b->size);
    }
    if (b->fb_id && !b->closed) {
        uint32_t id = b->fb_id;
        kioctl(DRM_IOCTL_MODE_RMFB, &id);
    }
    if (b->handle) {
        struct drm_mode_destroy_dumb d = { .handle = b->handle };
        kioctl(DRM_IOCTL_MODE_DESTROY_DUMB, &d);
    }
    memset(b, 0, sizeof *b);
}

static int buf_create(KmsBuf *b, int w, int h, int bpp) {
    memset(b, 0, sizeof *b);
    struct drm_mode_create_dumb cd;
    memset(&cd, 0, sizeof cd);
    cd.width = (uint32_t)w;
    cd.height = (uint32_t)h;
    cd.bpp = (uint32_t)bpp;
    if (kioctl(DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: CREATE_DUMB %dx%d %d bpp failed: %s", w, h, bpp, strerror(errno));
        return -1;
    }
    b->handle = cd.handle;
    b->pitch = cd.pitch;
    b->size = cd.size;
    b->w = w;
    b->h = h;
    b->bpp = bpp;

    struct drm_mode_fb_cmd2 fc;
    memset(&fc, 0, sizeof fc);
    fc.width = (uint32_t)w;
    fc.height = (uint32_t)h;
    fc.pixel_format = bpp == 16 ? DRM_FORMAT_RGB565 : DRM_FORMAT_XRGB8888;
    fc.handles[0] = cd.handle;
    fc.pitches[0] = cd.pitch;
    if (kioctl(DRM_IOCTL_MODE_ADDFB2, &fc) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: ADDFB2 %dx%d %d bpp failed: %s", w, h, bpp, strerror(errno));
        buf_destroy(b);
        return -1;
    }
    b->fb_id = fc.fb_id;

    struct drm_mode_map_dumb md;
    memset(&md, 0, sizeof md);
    md.handle = cd.handle;
    void *m = MAP_FAILED;
    if (kioctl(DRM_IOCTL_MODE_MAP_DUMB, &md) == 0) {
        m = mmap(NULL, (size_t)cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, K.fd, (off_t)md.offset);
    }
    if (m == MAP_FAILED) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: mapping a %dx%d buffer failed: %s", w, h, strerror(errno));
        buf_destroy(b);
        return -1;
    }
    b->map = m;
    return 0;
}

/* ── Process lifetime ─────────────────────────────────────────────────── */

/* After a fork without exec the fd and the mapping are the parent's open
 * file: an RMFB from here would remove the parent's buffer. */
static void forget_inherited(void) {
    if (K.cur.map) {
        munmap(K.cur.map, (size_t)K.cur.size);
    }
    close(K.fd);
    memset(&K, 0, sizeof K);
    K.fd = -1;
}

int fb_drm_available(void) {
    static int avail = -1;
    if (avail < 0) {
        char card[64], conn[256];
        avail = kms_probe("", NULL, card, sizeof card, conn, sizeof conn) == 0;
    }
    return avail;
}

int kms_display_conn(char *conn, int n) {
    char card[64];
    return kms_probe("", config_display_output_stored(), card, sizeof card, conn, n);
}

static int open_locked(int *mode_w, int *mode_h) {
    *mode_w = *mode_h = 0;
    if (K.fd >= 0 && K.pid != getpid()) {
        forget_inherited();
    }
    if (K.fd < 0) {
        char card[64], conn[256];
        if (kms_probe("", config_display_output_stored(), card, sizeof card, conn, sizeof conn) != 0) {
            LIB_LOG(LOG_LEVEL_ERROR, "KMS: no HDMI connector under /sys/class/drm");
            return -1;
        }
        int fd = open(card, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            LIB_LOG(LOG_LEVEL_ERROR, "KMS: cannot open %s: %s", card, strerror(errno));
            return -1;
        }
        K.fd = fd;
        K.pid = getpid();
        snprintf(K.card, sizeof K.card, "%s", card);
        struct drm_set_client_cap planes = { DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
        struct drm_set_client_cap atomic = { DRM_CLIENT_CAP_ATOMIC, 1 };
        if (kioctl(DRM_IOCTL_SET_CLIENT_CAP, &planes) != 0 || kioctl(DRM_IOCTL_SET_CLIENT_CAP, &atomic) != 0) {
            LIB_LOG(LOG_LEVEL_ERROR, "KMS: %s refuses atomic modesetting: %s", card, strerror(errno));
            close(fd);
            memset(&K, 0, sizeof K);
            K.fd = -1;
            return -1;
        }
    }
    if (kioctl(DRM_IOCTL_SET_MASTER, NULL) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: %s: cannot become DRM master (%s): another process drives the display",
                K.card, strerror(errno));
        return -1;
    }
    K.master = 1;
    if (kms_select() != 0) {
        kioctl(DRM_IOCTL_DROP_MASTER, NULL);
        K.master = 0;
        return -1;
    }
    K.last_poll = mono_s();
    *mode_w = K.mode.hdisplay;
    *mode_h = K.mode.vdisplay;
    return 0;
}

static int show_locked(int w, int h, int bpp, void **map, uint32_t *pitch, size_t *len) {
    if (K.fd < 0 || !K.master) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: no display to show a buffer on");
        return -1;
    }
    if ((bpp != 16 && bpp != 32) || (bpp == 32 && !K.has_xrgb8888) || (bpp == 16 && !K.has_rgb565)) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: plane %u takes no %d bpp format", K.plane_id, bpp);
        return -1;
    }
    KmsBuf nb;
    if (buf_create(&nb, w, h, bpp) != 0) {
        return -1;
    }
    if (commit_buf(&nb) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: putting a %dx%d %d bpp buffer on %s failed: %s",
                w, h, bpp, K.desc, strerror(errno));
        buf_destroy(&nb);
        return -1;
    }
    buf_destroy(&K.cur);
    K.cur = nb;
    *map = nb.map;
    *pitch = nb.pitch;
    *len = (size_t)nb.size;
    return 0;
}

static void release_locked(void) {
    if (K.fd < 0) {
        return;
    }
    if (K.pid != getpid()) {
        forget_inherited();
        return;
    }
    if (K.cur.map) {
        munmap(K.cur.map, (size_t)K.cur.size);
        K.cur.map = NULL;
    }
    /* CLOSEFB (Linux 6.8) detaches the buffer from this file without turning
     * the plane off, so the frame outlives the process; the removal at exit
     * would disable the CRTC and force a modeset on the next commit. */
    if (K.cur.fb_id && !K.cur.closed) {
        struct drm_mode_closefb cf = { .fb_id = K.cur.fb_id };
        if (kioctl(DRM_IOCTL_MODE_CLOSEFB, &cf) == 0) {
            K.cur.closed = 1;
        } else {
            LIB_LOG(LOG_LEVEL_DEBUG, "KMS: CLOSEFB %u failed: %s", K.cur.fb_id, strerror(errno));
        }
    }
    if (K.master) {
        if (kioctl(DRM_IOCTL_DROP_MASTER, NULL) != 0) {
            LIB_LOG(LOG_LEVEL_WARN, "KMS: dropping DRM master failed: %s", strerror(errno));
        }
        K.master = 0;
    }
}

void fb_drm_mode_size(int *w, int *h) {
    *w = K.fd >= 0 ? K.mode.hdisplay : 0;
    *h = K.fd >= 0 ? K.mode.vdisplay : 0;
}

const char *fb_drm_desc(void) {
    return K.desc;
}

static void flip_drain(int wait_ms);

static int blank_locked(int dark) {
    if (K.fd < 0 || !K.master || K.pid != getpid()) {
        return -1;
    }
    if (K.active == !dark) {
        return 0;
    }
    flip_drain(ZC_FLIP_LOST_MS);   /* a pending scanout flip first: its event belongs to the lit CRTC */
    KmsReq q;
    memset(&q, 0, sizeof q);
    req_add(&q, K.crtc_id, K.p.crtc_active, dark ? 0 : 1);
    if (req_commit(&q, DRM_MODE_ATOMIC_ALLOW_MODESET) != 0) {
        LIB_LOG(LOG_LEVEL_WARN, "KMS: %s %s failed: %s", dark ? "blanking" : "unblanking", K.desc, strerror(errno));
        return -1;
    }
    K.active = !dark;
    return 0;
}

int fb_drm_poll(void) {
    if (K.fd < 0 || !K.master || K.pid != getpid()) {
        return 0;
    }
    time_t now = mono_s();
    if (now - K.last_poll < KMS_POLL_GAP_S) {
        return 0;
    }
    K.last_poll = now;
    char out[64];
    snprintf(out, sizeof out, "%s", config_display_output_stored());
    if (strcmp(out, K.set_output) != 0 || strcmp(config_display_mode_stored(), K.set_mode) != 0 ||
        strcmp(config_display_fit_stored(), K.set_fit) != 0) {
        return 1;
    }
    char card[64], conn[256];
    KmsSize sizes[KMS_MODES_MAX];
    if (kms_probe("", out, card, sizeof card, conn, sizeof conn) == 0 && strcmp(conn, K.conn_path) != 0 &&
        kms_modes_read(conn, sizes, KMS_MODES_MAX) > 0) {
        return 1;
    }
    KmsConnInfo c;
    if (conn_read(K.conn_id, 1, &c) != 0) {
        return 0;
    }
    int changed = c.n_modes > 0 && modes_sig(&c) != K.modes_sig;
    conn_free(&c);
    return changed;
}

static int apply_locked(void) {
    if (K.fd < 0 || !K.master || K.cur.fb_id == 0) {
        return -1;
    }
    if (kms_select() != 0) {
        return -1;
    }
    if (commit_buf(&K.cur) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: moving the picture to %s failed: %s", K.desc, strerror(errno));
        return -1;
    }
    return 0;
}

/* ── Resume after a freeze ────────────────────────────────────────────── */

/* The Ctrl+Alt+Del screen SIGSTOPs this process with its buffer on the plane, then forces the
 * kernel's fbdev emulation back onto it (fb_attach_take_scanout) to draw on /dev/fb0; nothing
 * tells us when it SIGCONTs us, so a SIGCONT handler puts our buffer back.  The handler may run
 * on any thread, so it only commits while no other call into this file is running (k_busy);
 * otherwise that call re-puts on its way out.  The re-put uses only the stack and ioctls. */
static int k_busy;
static volatile sig_atomic_t k_pending;

static int zc_put(uint32_t fb_id, int sw, int sh, int x, int y, int w, int h, uint32_t flags);

static void recommit(void) {
    int was_active = K.active;
    typeof(K_zc) zc = K_zc;   /* commit_buf clears it: a GPU buffer showing is re-put after K.cur */
    if (commit_buf(&K.cur) == 0) {
        if (zc.fb_id && zc_put(zc.fb_id, zc.sw, zc.sh, zc.x, zc.y, zc.w, zc.h, 0) == 0) {
            K_zc = zc;
            K.zc_shown = zc.fb_id;   /* the blocking commit has flipped; a stale pending flip is moot */
            K.zc_pending = 0;
        }
        if (!was_active) {   /* it was blanked: stay dark */
            KmsReq q;
            memset(&q, 0, sizeof q);
            req_add(&q, K.crtc_id, K.p.crtc_active, 0);
            if (req_commit(&q, DRM_MODE_ATOMIC_ALLOW_MODESET) == 0) {
                K.active = 0;
            }
        }
    }
}

static int resume_action(int busy) {
    return kms_resume_action(K.master, K.pid == getpid(), K.cur.fb_id != 0 && !K.cur.closed, busy);
}

static void on_cont(int sig) {
    (void)sig;
    int saved = errno;
    int busy = __atomic_exchange_n(&k_busy, 1, __ATOMIC_SEQ_CST);
    int act = resume_action(busy);
    if (act == KMS_RESUME_DEFER) {
        k_pending = 1;
    } else if (!busy) {
        if (act == KMS_RESUME_NOW) {
            recommit();
        }
        __atomic_store_n(&k_busy, 0, __ATOMIC_SEQ_CST);
    }
    errno = saved;
}

/* Only when nothing else handles SIGCONT; SA_RESTART keeps reads and writes from failing. */
static void install_on_cont(void) {
    struct sigaction cur;
    if (sigaction(SIGCONT, NULL, &cur) != 0 || cur.sa_handler == on_cont) {
        return;
    }
    if (cur.sa_handler != SIG_DFL || (cur.sa_flags & SA_SIGINFO)) {
        LIB_LOG(LOG_LEVEL_WARN, "KMS: SIGCONT has a handler: the picture is not re-put after a freeze");
        return;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_cont;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGCONT, &sa, NULL);
}

static void busy_enter(void) {
    while (__atomic_exchange_n(&k_busy, 1, __ATOMIC_SEQ_CST)) {
        struct timespec t = { 0, 1000000L };   /* a handler on another thread is committing */
        nanosleep(&t, NULL);
    }
}

static void busy_leave(void) {
    if (k_pending) {
        k_pending = 0;
        if (resume_action(0) == KMS_RESUME_NOW) {
            recommit();
            LIB_LOG(LOG_LEVEL_INFO, "KMS: resumed: fb %u back on plane %u", K.cur.fb_id, K.plane_id);
        }
    }
    __atomic_store_n(&k_busy, 0, __ATOMIC_SEQ_CST);
}

int fb_drm_open(int *mode_w, int *mode_h) {
    busy_enter();
    int rc = open_locked(mode_w, mode_h);
    if (rc == 0) {
        install_on_cont();
    }
    busy_leave();
    return rc;
}

int fb_drm_show(int w, int h, int bpp, void **map, uint32_t *pitch, size_t *len) {
    busy_enter();
    int rc = show_locked(w, h, bpp, map, pitch, len);
    busy_leave();
    return rc;
}

void fb_drm_release(void) {
    busy_enter();
    release_locked();
    busy_leave();
}

int fb_drm_blank(int dark) {
    busy_enter();
    int rc = blank_locked(dark);
    busy_leave();
    return rc;
}

int fb_drm_apply(void) {
    busy_enter();
    int rc = apply_locked();
    busy_leave();
    return rc;
}

/* ── Foreign scanout buffers (a GPU renders into them) ────────────────── */

static int fb_drm_mine(void) {
    return K.fd >= 0 && K.master && K.pid == getpid();
}

static int plane_has_locked(uint32_t fourcc) {
    if (!fb_drm_mine()) {
        return 0;
    }
    uint32_t fmts[128];
    struct drm_mode_get_plane gp;
    memset(&gp, 0, sizeof gp);
    gp.plane_id = K.plane_id;
    gp.count_format_types = 128;
    gp.format_type_ptr = U64(fmts);
    if (kioctl(DRM_IOCTL_MODE_GETPLANE, &gp) != 0) {
        return 0;
    }
    uint32_t n = gp.count_format_types < 128 ? gp.count_format_types : 128;
    for (uint32_t i = 0; i < n; i++) {
        if (fmts[i] == fourcc) {
            return 1;
        }
    }
    return 0;
}

static long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}


/* Reads the flip events of the non-blocking scanout commits, waiting up to
 * wait_ms for the pending one (0: only what has arrived). */
static void flip_drain(int wait_ms) {
    long end = mono_ms() + wait_ms;
    while (K.zc_pending) {
        long left = end - mono_ms();
        struct pollfd p = { .fd = K.fd, .events = POLLIN };
        int r = poll(&p, 1, left > 0 ? (int)left : 0);
        if (r < 0 && errno == EINTR) {
            continue;
        }
        if (r <= 0) {
            break;
        }
        char buf[256];
        ssize_t n = read(K.fd, buf, sizeof buf);
        if (n <= 0) {
            break;
        }
        for (ssize_t off = 0; off + (ssize_t)sizeof(struct drm_event) <= n;) {
            struct drm_event ev;
            memcpy(&ev, buf + off, sizeof ev);
            if (ev.type == DRM_EVENT_FLIP_COMPLETE && K.zc_pending) {
                K.zc_shown = K.zc_pending;
                K.zc_pending = 0;
            }
            if (ev.length < sizeof ev) {
                break;
            }
            off += ev.length;
        }
    }
    if (K.zc_pending && mono_ms() - K.zc_since > ZC_FLIP_LOST_MS) {
        LIB_LOG(LOG_LEVEL_WARN, "KMS: no flip event for fb %u in %d ms; taking it as shown", K.zc_pending, ZC_FLIP_LOST_MS);
        K.zc_shown = K.zc_pending;
        K.zc_pending = 0;
    }
}

static int scanout_busy_locked(const FbDrmScanout *s) {
    if (!fb_drm_mine() || !s->fb_id) {
        return 0;
    }
    flip_drain(0);
    return s->fb_id == K.zc_shown || s->fb_id == K.zc_pending;
}

static void scanout_free_locked(FbDrmScanout *s) {
    if (s->fb_id && fb_drm_mine()) {
        flip_drain(ZC_FLIP_LOST_MS);   /* a buffer in a pending commit must not go */
        if (s->fb_id == K.zc_shown) {
            K.zc_shown = 0;
        }
    }
    if (s->fd >= 0) {
        close(s->fd);
    }
    if (s->fb_id == K_zc.fb_id) {
        K_zc.fb_id = 0;
    }
    if (s->fb_id && fb_drm_mine()) {
        uint32_t id = s->fb_id;
        kioctl(DRM_IOCTL_MODE_RMFB, &id);
    }
    if (s->handle && K.fd >= 0 && K.pid == getpid()) {
        struct drm_mode_destroy_dumb d = { .handle = s->handle };
        kioctl(DRM_IOCTL_MODE_DESTROY_DUMB, &d);
    }
    memset(s, 0, sizeof *s);
    s->fd = -1;
}

static int scanout_new_locked(int w, int h, uint32_t fourcc, FbDrmScanout *s) {
    memset(s, 0, sizeof *s);
    s->fd = -1;
    if (!fb_drm_mine()) {
        return -1;
    }
    struct drm_mode_create_dumb cd;
    memset(&cd, 0, sizeof cd);
    cd.width = (uint32_t)w;
    cd.height = (uint32_t)h;
    cd.bpp = 32;
    if (kioctl(DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: scanout CREATE_DUMB %dx%d failed: %s", w, h, strerror(errno));
        return -1;
    }
    s->handle = cd.handle;
    s->pitch = cd.pitch;
    s->w = w;
    s->h = h;
    s->fourcc = fourcc;
    struct drm_mode_fb_cmd2 fc;
    memset(&fc, 0, sizeof fc);
    fc.width = (uint32_t)w;
    fc.height = (uint32_t)h;
    fc.pixel_format = fourcc;
    fc.handles[0] = cd.handle;
    fc.pitches[0] = cd.pitch;
    if (kioctl(DRM_IOCTL_MODE_ADDFB2, &fc) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: scanout ADDFB2 %dx%d failed: %s", w, h, strerror(errno));
        scanout_free_locked(s);
        return -1;
    }
    s->fb_id = fc.fb_id;
    struct drm_prime_handle ph;
    memset(&ph, 0, sizeof ph);
    ph.handle = cd.handle;
    ph.flags = DRM_CLOEXEC | DRM_RDWR;
    if (kioctl(DRM_IOCTL_PRIME_HANDLE_TO_FD, &ph) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: scanout PRIME_HANDLE_TO_FD failed: %s", strerror(errno));
        scanout_free_locked(s);
        return -1;
    }
    s->fd = ph.fd;
    return 0;
}

static int zc_put(uint32_t fb_id, int sw, int sh, int x, int y, int w, int h, uint32_t flags) {
    KmsReq q;
    memset(&q, 0, sizeof q);
    req_add(&q, K.plane_id, K.p.fb, fb_id);
    req_add(&q, K.plane_id, K.p.crtc, K.crtc_id);
    req_add(&q, K.plane_id, K.p.src_x, 0);
    req_add(&q, K.plane_id, K.p.src_y, 0);
    req_add(&q, K.plane_id, K.p.src_w, (uint64_t)sw << 16);
    req_add(&q, K.plane_id, K.p.src_h, (uint64_t)sh << 16);
    req_add(&q, K.plane_id, K.p.crtc_x, (uint64_t)(int64_t)x);
    req_add(&q, K.plane_id, K.p.crtc_y, (uint64_t)(int64_t)y);
    req_add(&q, K.plane_id, K.p.crtc_w, (uint64_t)w);
    req_add(&q, K.plane_id, K.p.crtc_h, (uint64_t)h);
    return req_commit(&q, flags);
}

static int scanout_show_locked(const FbDrmScanout *s, int sw, int sh, int x, int y, int w, int h) {
    if (!fb_drm_mine() || !s->fb_id) {
        errno = ENODEV;
        return -1;
    }
    if (!K.active) {
        return 1;   /* blanked: nothing to show, and a commit with a flip event would be refused */
    }
    flip_drain(0);
    if (K.zc_pending) {
        return 1;   /* the last frame is still waiting for its vblank */
    }
    if (zc_put(s->fb_id, sw, sh, x, y, w, h, DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT) != 0) {
        return errno == EBUSY ? 1 : -1;   /* busy: a commit the kernel still holds (ours or the library's) */
    }
    K.zc_pending = s->fb_id;
    K.zc_since = mono_ms();
    K_zc.fb_id = s->fb_id;
    K_zc.sw = sw; K_zc.sh = sh; K_zc.x = x; K_zc.y = y; K_zc.w = w; K_zc.h = h;
    return 0;
}

static int own_locked(void) {
    if (!fb_drm_mine() || !K.cur.fb_id || K.cur.closed) {
        return -1;
    }
    flip_drain(ZC_FLIP_LOST_MS);   /* the library's commit must not race a pending scanout flip */
    KmsReq q;
    memset(&q, 0, sizeof q);
    req_plane(&q, &K.cur);   /* plane only while blanked: commit_buf would light the CRTC */
    if (K.active ? commit_buf(&K.cur) != 0 : req_commit(&q, 0) != 0) {
        LIB_LOG(LOG_LEVEL_ERROR, "KMS: taking the plane back failed: %s", strerror(errno));
        return -1;
    }
    K.zc_shown = 0;
    return 0;
}

int fb_drm_fill(void) {
    return K.fill;
}

int fb_drm_plane_has(uint32_t fourcc) {
    busy_enter();
    int rc = plane_has_locked(fourcc);
    busy_leave();
    return rc;
}

void fb_drm_scanout_free(FbDrmScanout *s) {
    busy_enter();
    scanout_free_locked(s);
    busy_leave();
}

int fb_drm_scanout_new(int w, int h, uint32_t fourcc, FbDrmScanout *s) {
    busy_enter();
    int rc = scanout_new_locked(w, h, fourcc, s);
    busy_leave();
    return rc;
}

int fb_drm_scanout_show(const FbDrmScanout *s, int sw, int sh, int x, int y, int w, int h) {
    busy_enter();
    int rc = scanout_show_locked(s, sw, sh, x, y, w, h);
    busy_leave();
    return rc;
}

int fb_drm_own(void) {
    busy_enter();
    int rc = own_locked();
    busy_leave();
    return rc;
}

int fb_drm_scanout_busy(const FbDrmScanout *s) {
    busy_enter();
    int rc = scanout_busy_locked(s);
    busy_leave();
    return rc;
}
