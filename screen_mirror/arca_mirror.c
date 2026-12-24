/* arca_mirror: RFB/WebSocket/HTTP mirror of the Linux display (KMS scanout buffer or framebuffer
 * device); view-only unless --control. */
#include "mirror_drm.h"
#include "mirror_fb.h"
#include "mirror_input.h"
#include "product.h"

#include <rfb/rfb.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TILE 32
#define VNC_PASSWD_MAX 8
#define RATE_WINDOW_US 60000000LL
#define RATE_MAX_LINES 3
#define HTTP_SLICE_US 5000LL
#define HTTP_BUSY_US 2000000LL
#define HTTP_HOLD_US 3000000LL
#define KEEPALIVE_IDLE_S 10
#define KEEPALIVE_INTERVAL_S 5
#define KEEPALIVE_PROBES 3
#define UNACKED_TIMEOUT_MS 30000
#define IDLE_AFTER_US 500000LL
#define IDLE_PERIOD_US 500000LL
#define SOURCE_RETRY_US 1000000LL
#define NO_SOURCE_W 640
#define NO_SOURCE_H 480

static volatile sig_atomic_t g_stop;
static long long g_input_us;

typedef enum { SRC_NONE, SRC_FBDEV, SRC_DRM } Source;

typedef struct {
    Source src;
    long long retry_us;
    char card[32];
    MirrorDrm drm;
    int fd;
    uint8_t *map;
    size_t map_len;
    uint32_t line_length;
    uint32_t w, h;
    uint32_t *shown;
    uint32_t *cur;
    uint8_t *raw;
    size_t raw_cap;
    rfbScreenInfoPtr screen;
    MirrorConv conv;
    int conv_ok;
    MirrorFmt fmt;
    int last_err;
} Mirror;

static long long now_us(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s --password-file <path> --www <dir> [--fb /dev/fb0] [--port 5900]\n"
            "          [--http-port 5800] [--fps 10] [--control]\n"
            "       %s --snapshot <file|->   one frame of the KMS scanout as a PPM, then exit\n"
            "  --fb is the framebuffer device read when no KMS device with a connector exists.\n", prog, prog);
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || *s == '\0' || *end != '\0' || v < lo || v > hi) {
        return -1;
    }
    *out = (int)v;
    return 0;
}

static int read_password(const char *path, char out[VNC_PASSWD_MAX + 1])
{
    FILE *f = fopen(path, "r");
    char line[256];
    size_t n;

    if (f == NULL) {
        fprintf(stderr, "arca_mirror: cannot read password file %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (fgets(line, sizeof line, f) == NULL) {
        fclose(f);
        fprintf(stderr, "arca_mirror: password file %s is empty\n", path);
        return -1;
    }
    fclose(f);
    n = strcspn(line, "\r\n");
    line[n] = '\0';
    if (n == 0) {
        fprintf(stderr, "arca_mirror: first line of %s is empty\n", path);
        return -1;
    }
    if (n > VNC_PASSWD_MAX) {
        fprintf(stderr, "arca_mirror: VNC passwords are at most %d characters; refusing %s\n",
                VNC_PASSWD_MAX, path);
        return -1;
    }
    memcpy(out, line, n + 1);
    return 0;
}

static void log_once(Mirror *m, int code, const char *msg)
{
    if (m->last_err != code) {
        m->last_err = code;
        fprintf(stderr, "arca_mirror: %s\n", msg);
    }
}

static void mark_rect(void *ud, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    Mirror *m = ud;

    rfbMarkRectAsModified(m->screen, (int)x, (int)y, (int)(x + w), (int)(y + h));
}

static int resize(Mirror *m, uint32_t w, uint32_t h)
{
    size_t bytes = (size_t)w * h * 4;
    uint32_t *shown = calloc(1, bytes);
    uint32_t *cur = calloc(1, bytes);

    if (shown == NULL || cur == NULL) {
        free(shown);
        free(cur);
        return -1;
    }
    rfbNewFramebuffer(m->screen, (char *)shown, (int)w, (int)h, 8, 3, 4);
    free(m->shown);
    free(m->cur);
    m->shown = shown;
    m->cur = cur;
    m->w = w;
    m->h = h;
    return 0;
}

/* The mirror takes the size of the frame it shows, so viewer coordinates map 1:1 to it. */
static int fit_size(Mirror *m, uint32_t w, uint32_t h)
{
    if (w == m->w && h == m->h) {
        return 0;
    }
    if (resize(m, w, h) < 0) {
        log_once(m, 5, "out of memory resizing the mirror");
        return -1;
    }
    m->conv_ok = 0;
    return 0;
}

/* Copies a w x h frame of layout fmt, rows stride bytes apart, into the mirror and returns the
 * number of changed tiles. */
static uint32_t present(Mirror *m, const uint8_t *src, uint32_t stride, uint32_t w, uint32_t h,
                        const MirrorFmt *fmt)
{
    size_t rowb;

    if (fit_size(m, w, h) < 0) {
        return 0;
    }
    if (!m->conv_ok || memcmp(fmt, &m->fmt, sizeof *fmt) != 0) {
        const rfbPixelFormat *pf = &m->screen->serverFormat;

        m->fmt = *fmt;
        m->conv_ok = mirror_conv_init(&m->conv, &m->fmt, pf->redShift, pf->greenShift, pf->blueShift) == 0;
    }
    if (!m->conv_ok) {
        log_once(m, 6, "unsupported pixel bitfields, frames skipped");
        return 0;
    }
    rowb = (size_t)m->w * (fmt->bpp / 8);
    if (m->raw_cap < rowb * m->h) {
        uint8_t *raw = realloc(m->raw, rowb * m->h);

        if (raw == NULL) {
            log_once(m, 7, "out of memory for the frame copy");
            return 0;
        }
        m->raw = raw;
        m->raw_cap = rowb * m->h;
    }
    m->last_err = 0;
    /* Framebuffer memory is uncached: reading it pixel by pixel in the conversion costs several
       times more than one bulk copy per row into ordinary memory. */
    for (uint32_t y = 0; y < m->h; y++) {
        memcpy(m->raw + y * rowb, src + (size_t)y * stride, rowb);
    }
    mirror_convert(&m->conv, m->raw, (uint32_t)rowb, m->w, m->h, m->cur);
    return mirror_diff_tiles(m->shown, m->cur, m->w, m->h, TILE, mark_rect, m);
}

static uint32_t show_black(Mirror *m, uint32_t w, uint32_t h)
{
    if (fit_size(m, w, h) < 0) {
        return 0;
    }
    memset(m->cur, 0, (size_t)m->w * m->h * 4);
    return mirror_diff_tiles(m->shown, m->cur, m->w, m->h, TILE, mark_rect, m);
}

static uint32_t grab_fbdev(Mirror *m)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    MirrorFmt fmt;
    size_t off;

    if (ioctl(m->fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(m->fd, FBIOGET_FSCREENINFO, &f) < 0) {
        log_once(m, 1, "framebuffer ioctl failed");
        return 0;
    }
    if (v.bits_per_pixel != 16 && v.bits_per_pixel != 32) {
        char msg[64];

        snprintf(msg, sizeof msg, "unsupported depth %u bpp, frames skipped", v.bits_per_pixel);
        log_once(m, 100 + (int)v.bits_per_pixel, msg);
        return 0;
    }
    if (v.xres == 0 || v.yres == 0) {
        log_once(m, 2, "framebuffer reports an empty mode");
        return 0;
    }
    if (m->map == NULL || m->map_len != f.smem_len || m->line_length != f.line_length) {
        if (m->map != NULL) {
            munmap(m->map, m->map_len);
            m->map = NULL;
        }
        m->map = mmap(NULL, f.smem_len, PROT_READ, MAP_SHARED, m->fd, 0);
        if (m->map == MAP_FAILED) {
            m->map = NULL;
            log_once(m, 3, "mmap of the framebuffer failed");
            return 0;
        }
        m->map_len = f.smem_len;
        m->line_length = f.line_length;
    }
    off = mirror_visible_offset(v.yoffset, f.line_length, v.xoffset, v.bits_per_pixel);
    if (!mirror_page_fits(off, f.line_length, v.yres, v.xres, v.bits_per_pixel, m->map_len)) {
        log_once(m, 4, "visible page lies outside the mapping, frames skipped");
        return 0;
    }
    fmt = (MirrorFmt){ v.bits_per_pixel, v.red.offset, v.red.length,
                       v.green.offset, v.green.length, v.blue.offset, v.blue.length };
    return present(m, m->map + off, f.line_length, v.xres, v.yres, &fmt);
}

static void source_close(Mirror *m)
{
    if (m->map != NULL) {
        munmap(m->map, m->map_len);
        m->map = NULL;
    }
    if (m->fd >= 0) {
        close(m->fd);
        m->fd = -1;
    }
    mirror_drm_close(&m->drm);
    m->src = SRC_NONE;
}

static void lose_source(Mirror *m, const char *msg)
{
    log_once(m, 12, msg);
    source_close(m);
    m->retry_us = now_us() + SOURCE_RETRY_US;
}

static uint32_t grab_drm(Mirror *m)
{
    MirrorDrmFrame f;

    if (m->drm.fd < 0 && mirror_drm_open(&m->drm, m->card) < 0) {
        int e = errno;
        char msg[96];

        snprintf(msg, sizeof msg, "cannot open %s: %s", m->card, strerror(e));
        if (e == ENOENT || e == ENODEV) {
            lose_source(m, msg);
        } else {
            log_once(m, 9, msg);
        }
        return 0;
    }
    switch (mirror_drm_frame(&m->drm, &f)) {
    case MIRROR_DRM_FRAME:
        return present(m, f.base, f.stride, f.w, f.h, &f.fmt);
    case MIRROR_DRM_BLACK:
        log_once(m, 10, f.note);
        return show_black(m, f.w, f.h);
    case MIRROR_DRM_IDLE:
        log_once(m, 11, f.note);
        return 0;
    case MIRROR_DRM_LOST:
        lose_source(m, f.note);
        return 0;
    case MIRROR_DRM_FAIL:
    default:
        log_once(m, 13, f.note);
        return 0;
    }
}

static uint32_t grab(Mirror *m)
{
    switch (m->src) {
    case SRC_FBDEV:
        return grab_fbdev(m);
    case SRC_DRM:
        return grab_drm(m);
    default:
        return 0;
    }
}

/* Picks the capture source: a KMS device with a connector when there is one, else the
 * framebuffer device.  Returns 0 with m->src set, or -1 when neither is ready.  *w and *h are
 * the framebuffer's size; they are untouched for KMS, whose size follows the scanout buffer. */
static int acquire(Mirror *m, const char *fb_path, uint32_t *w, uint32_t *h)
{
    struct fb_var_screeninfo v;
    char why[96];
    char msg[160];

    if (mirror_drm_find(m->card, sizeof m->card) == 0) {
        m->src = SRC_DRM;
        return 0;
    }
    m->fd = open(fb_path, O_RDONLY);
    if (m->fd >= 0) {
        if (ioctl(m->fd, FBIOGET_VSCREENINFO, &v) == 0 && v.xres != 0 && v.yres != 0) {
            m->src = SRC_FBDEV;
            *w = v.xres;
            *h = v.yres;
            return 0;
        }
        snprintf(why, sizeof why, "%s reports no usable mode", fb_path);
        close(m->fd);
        m->fd = -1;
    } else {
        snprintf(why, sizeof why, "cannot open %s: %s", fb_path, strerror(errno));
    }
    snprintf(msg, sizeof msg, "no display yet (no KMS device; %s), retrying", why);
    log_once(m, 8, msg);
    return -1;
}

static const char *source_name(const Mirror *m, const char *fb_path)
{
    switch (m->src) {
    case SRC_FBDEV:
        return fb_path;
    case SRC_DRM:
        return m->card;
    default:
        return "no display yet";
    }
}

static void retry_source(Mirror *m, const char *fb_path)
{
    uint32_t w, h;

    m->retry_us = now_us() + SOURCE_RETRY_US;
    if (acquire(m, fb_path, &w, &h) == 0) {
        m->last_err = 0;
        fprintf(stderr, "arca_mirror: capturing from %s\n", source_name(m, fb_path));
    }
}

/* A viewer that vanishes without closing never errors on a static screen; probes find it. */
static int keepalive(int fd)
{
    int on = 1, idle = KEEPALIVE_IDLE_S, interval = KEEPALIVE_INTERVAL_S, probes = KEEPALIVE_PROBES;
    unsigned int unacked = UNACKED_TIMEOUT_MS;

    if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on) < 0
        || setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle) < 0
        || setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof interval) < 0
        || setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &probes, sizeof probes) < 0
        || setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &unacked, sizeof unacked) < 0) {
        return -1;
    }
    return 0;
}

/* A login page waiting for its password is a client too; only a logged-in viewer needs frames. */
static int have_viewer(rfbScreenInfoPtr s)
{
    rfbClientIteratorPtr it = rfbGetClientIterator(s);
    rfbClientPtr cl;
    int seen = 0;

    while (!seen && (cl = rfbClientIteratorNext(it)) != NULL) {
        seen = cl->state == RFB_NORMAL;
    }
    rfbReleaseClientIterator(it);
    return seen;
}

static void log_discard(const char *format, ...)
{
    (void)format;
}

/* Each failed login logs an error; the limit keeps a hammered port from growing the log. */
static void log_limited(const char *format, ...)
{
    static long long window_start = -RATE_WINDOW_US;
    static int window_lines;
    long long t = now_us();
    va_list ap;

    if (t - window_start >= RATE_WINDOW_US) {
        window_start = t;
        window_lines = 0;
    }
    if (window_lines >= RATE_MAX_LINES) {
        return;
    }
    window_lines++;
    fputs("arca_mirror: rfb: ", stderr);
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
}

static void ignore_ptr(int mask, int x, int y, rfbClientPtr cl)
{
    (void)mask; (void)x; (void)y; (void)cl;
}

/* Remote control: a virtual keyboard, an absolute pointer and a relative mouse, made once at start
   so every app that scans /dev/input finds them, fed by the browser's key and pointer events. */
typedef struct {
    int on;
    int kbd_fd;
    int mouse_fd;
    int rel_fd;
    MirrorKeys keys;
    MirrorPtr ptr;
    MirrorPtr rel;
} Control;

static Control g_ctl = { 0, -1, -1, -1, { { 0 }, { 0 }, 0 }, { 0 }, { 0 } };

/* QEMU Pointer Motion Change pseudo-encoding, -257 */
#define ENC_POINTER_MOTION_CHANGE 0xFFFFFEFFu

static int uinput_finish(int fd, const char *name, int abs_max)
{
    struct uinput_user_dev ud;

    memset(&ud, 0, sizeof ud);
    snprintf(ud.name, sizeof ud.name, "%s", name);
    ud.id.bustype = BUS_VIRTUAL;
    if (abs_max > 0) {
        ud.absmax[ABS_X] = abs_max;
        ud.absmax[ABS_Y] = abs_max;
    }
    if (write(fd, &ud, sizeof ud) != (ssize_t)sizeof ud || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int make_keyboard(void)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    for (int k = 1; k < 256; k++) {
        ioctl(fd, UI_SET_KEYBIT, k);
    }
    return uinput_finish(fd, "arca-mirror virtual keyboard", 0);
}

static int make_mouse(void)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    /* joydev skips an absolute mouse only when its event types are one of a
     * few exact sets (joydev_dev_is_absolute_mouse); with the wheel's EV_REL
     * that set includes EV_MSC, so without it the pointer is also a js node. */
    ioctl(fd, UI_SET_EVBIT, EV_MSC);
    ioctl(fd, UI_SET_MSCBIT, MSC_SCAN);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    ioctl(fd, UI_SET_ABSBIT, ABS_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER);
    return uinput_finish(fd, "arca-mirror virtual pointer", MIRROR_ABS_MAX);
}

static int make_rel_mouse(void)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_EVBIT, EV_MSC);
    ioctl(fd, UI_SET_MSCBIT, MSC_SCAN);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    return uinput_finish(fd, "arca-mirror virtual mouse", 0);
}

static void put_event(int fd, int type, int code, int value)
{
    struct input_event ev;

    memset(&ev, 0, sizeof ev);
    ev.type = (uint16_t)type;
    ev.code = (uint16_t)code;
    ev.value = value;
    if (write(fd, &ev, sizeof ev) != (ssize_t)sizeof ev) {
        return;
    }
}

static void put_syn(int fd)
{
    put_event(fd, EV_SYN, SYN_REPORT, 0);
}

static void put_key(int code, int down)
{
    put_event(g_ctl.kbd_fd, EV_KEY, code, down);
    put_syn(g_ctl.kbd_fd);
}

static void put_pointer(int fd, const MirrorEv *ev, int n)
{
    for (int i = 0; i < n; i++) {
        int type = ev[i].type == MIRROR_EV_KEY ? EV_KEY : ev[i].type == MIRROR_EV_ABS ? EV_ABS : EV_REL;

        put_event(fd, type, ev[i].code, ev[i].value);
    }
    if (n > 0) {
        put_syn(fd);
    }
}

static void release_pointers(void)
{
    MirrorEv ev[MIRROR_PTR_OUT_MAX];

    put_pointer(g_ctl.mouse_fd, ev, mirror_ptr_release_all(&g_ctl.ptr, ev, MIRROR_PTR_OUT_MAX));
    put_pointer(g_ctl.rel_fd, ev, mirror_ptr_release_all(&g_ctl.rel, ev, MIRROR_PTR_OUT_MAX));
}

/* The -257 rectangle with x 0 switches the client to relative deltas. It goes out as an update
   message of its own between two of the library's updates: this loop is the only writer, and the
   send mutex covers a library built with threads. */
static void send_relative_mode(rfbClientPtr cl)
{
    uint8_t buf[sz_rfbFramebufferUpdateMsg + sz_rfbFramebufferUpdateRectHeader];
    rfbFramebufferUpdateMsg msg;
    rfbFramebufferUpdateRectHeader rect;
    rfbBool ok;

    memset(&msg, 0, sizeof msg);
    memset(&rect, 0, sizeof rect);
    msg.type = rfbFramebufferUpdate;
    msg.nRects = Swap16IfLE(1);
    rect.r.w = Swap16IfLE(cl->screen->width);
    rect.r.h = Swap16IfLE(cl->screen->height);
    rect.encoding = Swap32IfLE(ENC_POINTER_MOTION_CHANGE);
    memcpy(buf, &msg, sz_rfbFramebufferUpdateMsg);
    memcpy(buf + sz_rfbFramebufferUpdateMsg, &rect, sz_rfbFramebufferUpdateRectHeader);
    LOCK(cl->sendMutex);
    ok = (cl->ublen == 0 || rfbSendUpdateBuf(cl)) && rfbWriteExact(cl, (char *)buf, sizeof buf) >= 0;
    UNLOCK(cl->sendMutex);
    if (!ok) {
        rfbCloseClient(cl);
    }
}

/* Applies the pointer mode the client's latest SetEncodings asks for. The library gives no hook
   on that message; its own received-message counter says which SetEncodings is the latest. */
static void client_sync(rfbClientPtr cl)
{
    MirrorMode *mode = cl->clientData;
    rfbStatList *st;

    if (mode == NULL) {
        return;
    }
    st = rfbStatLookupMessage(cl, rfbSetEncodings);
    if (st == NULL) {
        return;
    }
    switch (mirror_mode_step(mode, st->rcvdCount)) {
    case MIRROR_MODE_TO_REL:
        release_pointers();
        send_relative_mode(cl);
        break;
    case MIRROR_MODE_TO_ABS:
        release_pointers();
        break;
    default:
        break;
    }
}

static void sync_clients(rfbScreenInfoPtr s)
{
    rfbClientIteratorPtr it = rfbGetClientIterator(s);
    rfbClientPtr cl;

    while ((cl = rfbClientIteratorNext(it)) != NULL) {
        if (cl->state == RFB_NORMAL) {
            client_sync(cl);
        }
    }
    rfbReleaseClientIterator(it);
}

static rfbBool enable_pointer_motion(rfbClientPtr cl, void **data, int enc)
{
    rfbStatList *st;

    (void)data;
    if ((uint32_t)enc != ENC_POINTER_MOTION_CHANGE || cl->clientData == NULL) {
        return FALSE;
    }
    st = rfbStatLookupMessage(cl, rfbSetEncodings);
    if (st != NULL) {
        mirror_mode_listed(cl->clientData, st->rcvdCount);
    }
    return TRUE;
}

static int g_motion_encs[] = { (int)ENC_POINTER_MOTION_CHANGE, 0 };

static rfbProtocolExtension g_motion_ext = { NULL, NULL, g_motion_encs, enable_pointer_motion,
                                             NULL, NULL, NULL, NULL, NULL };

static void control_key(rfbBool down, rfbKeySym key, rfbClientPtr cl)
{
    int code;

    (void)cl;
    g_input_us = now_us();
    code = down ? mirror_keys_down(&g_ctl.keys, (uint32_t)key) : mirror_keys_up(&g_ctl.keys, (uint32_t)key);
    if (code != 0) {
        put_key(code, down ? 1 : 0);
    }
}

static void control_ptr(int mask, int x, int y, rfbClientPtr cl)
{
    MirrorEv ev[MIRROR_PTR_OUT_MAX];
    MirrorMode *mode = cl->clientData;

    g_input_us = now_us();
    client_sync(cl);
    if (mode != NULL && mode->rel) {
        put_pointer(g_ctl.rel_fd, ev, mirror_rel_event(&g_ctl.rel, x, y, mask, ev, MIRROR_PTR_OUT_MAX));
        return;
    }
    /* the library's cursor position: drawn into frames for a viewer without cursor encoding */
    rfbDefaultPtrAddEvent(mask, x, y, cl);
    put_pointer(g_ctl.mouse_fd, ev, mirror_ptr_event(&g_ctl.ptr, x, y, cl->screen->width,
                                                     cl->screen->height, mask, ev, MIRROR_PTR_OUT_MAX));
}

static void control_release_all(void)
{
    int codes[MIRROR_HELD_MAX];
    int n;

    if (!g_ctl.on) {
        return;
    }
    n = mirror_keys_release_all(&g_ctl.keys, codes, MIRROR_HELD_MAX);
    for (int i = 0; i < n; i++) {
        put_key(codes[i], 0);
    }
    release_pointers();
}

static void client_gone(rfbClientPtr cl)
{
    free(cl->clientData);
    cl->clientData = NULL;
    control_release_all();
}

static enum rfbNewClientAction new_client(rfbClientPtr cl)
{
    if (keepalive(cl->sock) < 0) {
        rfbErr("cannot enable keepalive on a viewer socket: %s\n", strerror(errno));
    }
    if (g_ctl.on) {
        MirrorMode *mode = malloc(sizeof *mode);

        if (mode == NULL) {
            return RFB_CLIENT_REFUSE;
        }
        mirror_mode_init(mode);
        cl->clientData = mode;
    }
    cl->clientGoneHook = client_gone;
    return RFB_CLIENT_ACCEPT;
}

static int control_start(void)
{
    mirror_keys_init(&g_ctl.keys);
    mirror_ptr_init(&g_ctl.ptr);
    mirror_ptr_init(&g_ctl.rel);
    g_ctl.kbd_fd = make_keyboard();
    if (g_ctl.kbd_fd < 0) {
        return -1;
    }
    g_ctl.mouse_fd = make_mouse();
    if (g_ctl.mouse_fd >= 0) {
        g_ctl.rel_fd = make_rel_mouse();
    }
    if (g_ctl.mouse_fd < 0 || g_ctl.rel_fd < 0) {
        if (g_ctl.mouse_fd >= 0) {
            ioctl(g_ctl.mouse_fd, UI_DEV_DESTROY);
            close(g_ctl.mouse_fd);
            g_ctl.mouse_fd = -1;
        }
        ioctl(g_ctl.kbd_fd, UI_DEV_DESTROY);
        close(g_ctl.kbd_fd);
        g_ctl.kbd_fd = -1;
        return -1;
    }
    g_ctl.on = 1;
    return 0;
}

static void control_stop(void)
{
    if (!g_ctl.on) {
        return;
    }
    control_release_all();
    g_ctl.on = 0;
    ioctl(g_ctl.rel_fd, UI_DEV_DESTROY);
    ioctl(g_ctl.mouse_fd, UI_DEV_DESTROY);
    ioctl(g_ctl.kbd_fd, UI_DEV_DESTROY);
    close(g_ctl.rel_fd);
    close(g_ctl.mouse_fd);
    close(g_ctl.kbd_fd);
}

static int start_failed(Mirror *m)
{
    control_stop();
    rfbScreenCleanup(m->screen);
    source_close(m);
    return 1;
}

/* One-shot capture of the KMS scanout as a PPM: no password, no web directory, no server, and
 * nothing that disturbs a running daemon or the app holding the card.  The app draws to its
 * own DRM buffer, so /dev/fb0 on a KMS board shows a stale frame.  Exit 0, or 1 with the
 * reason on stderr when there is no readable scanout. */
static int snapshot(const char *path)
{
    MirrorDrm d = { .fd = -1 };
    MirrorDrmFrame f;
    char card[32];
    FILE *out;
    int rc = 1;

    if (mirror_drm_find(card, sizeof card) < 0) {
        fprintf(stderr, "arca_mirror: no KMS device with a connector\n");
        return 1;
    }
    if (mirror_drm_open(&d, card) < 0) {
        fprintf(stderr, "arca_mirror: cannot open %s: %s\n", card, strerror(errno));
        return 1;
    }
    if (mirror_drm_frame(&d, &f) != MIRROR_DRM_FRAME) {
        fprintf(stderr, "arca_mirror: no readable frame on %s: %s\n", card, f.note);
        mirror_drm_close(&d);
        return 1;
    }
    out = strcmp(path, "-") == 0 ? stdout : fopen(path, "wb");
    if (out == NULL) {
        fprintf(stderr, "arca_mirror: cannot write %s: %s\n", path, strerror(errno));
    } else if (mirror_ppm_write(out, &f.fmt, f.base, f.stride, f.w, f.h) < 0 || fflush(out) != 0) {
        fprintf(stderr, "arca_mirror: writing the snapshot failed\n");
    } else {
        rc = 0;
    }
    if (out != NULL && out != stdout) {
        fclose(out);
    }
    mirror_drm_close(&d);
    return rc;
}

int main(int argc, char **argv)
{
    const char *fb_path = "/dev/fb0";
    const char *www = NULL;
    const char *pw_path = NULL;
    int port = 5900, http_port = 5800, fps = 10;
    char password[VNC_PASSWD_MAX + 1];
    char *pw_list[2];
    struct sigaction sa;
    Mirror m;
    int vargc = 0;
    long long period, slow;
    long long active_us = 0;
    long long http_seen = -HTTP_BUSY_US;
    int control = 0;
    int standin;
    long long http_open_at = -HTTP_HOLD_US;

    if (argc == 3 && strcmp(argv[1], "--snapshot") == 0) {
        return snapshot(argv[2]);
    }
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *val = (i + 1 < argc) ? argv[i + 1] : NULL;

        if (strcmp(a, "--control") == 0) {
            control = 1;
            continue;
        }
        if (val == NULL) {
            usage(argv[0]);
            return 2;
        }
        if (strcmp(a, "--fb") == 0) {
            fb_path = val;
        } else if (strcmp(a, "--www") == 0) {
            www = val;
        } else if (strcmp(a, "--password-file") == 0) {
            pw_path = val;
        } else if (strcmp(a, "--port") == 0) {
            if (parse_int(val, 1, 65535, &port) < 0) {
                usage(argv[0]);
                return 2;
            }
        } else if (strcmp(a, "--http-port") == 0) {
            if (parse_int(val, 1, 65535, &http_port) < 0) {
                usage(argv[0]);
                return 2;
            }
        } else if (strcmp(a, "--fps") == 0) {
            if (parse_int(val, 1, 60, &fps) < 0) {
                usage(argv[0]);
                return 2;
            }
        } else {
            usage(argv[0]);
            return 2;
        }
        i++;
    }
    if (www == NULL || pw_path == NULL) {
        usage(argv[0]);
        return 2;
    }
    if (read_password(pw_path, password) < 0) {
        return 1;
    }

    memset(&m, 0, sizeof m);
    m.fd = -1;
    m.drm.fd = -1;
    m.w = NO_SOURCE_W;
    m.h = NO_SOURCE_H;
    acquire(&m, fb_path, &m.w, &m.h);

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    rfbLog = log_discard;
    rfbErr = log_limited;

    m.screen = rfbGetScreen(&vargc, NULL, (int)m.w, (int)m.h, 8, 3, 4);
    if (m.screen == NULL) {
        fprintf(stderr, "arca_mirror: cannot create the RFB screen\n");
        source_close(&m);
        return 1;
    }
    m.shown = calloc((size_t)m.w * m.h, 4);
    m.cur = calloc((size_t)m.w * m.h, 4);
    if (m.shown == NULL || m.cur == NULL) {
        fprintf(stderr, "arca_mirror: out of memory\n");
        return 1;
    }
    pw_list[0] = password;
    pw_list[1] = NULL;

    m.screen->frameBuffer = (char *)m.shown;
    m.screen->desktopName = (char *)product_name();
    m.screen->port = port;
    m.screen->httpPort = http_port;
    m.screen->httpDir = (char *)www;
    m.screen->alwaysShared = TRUE;
    m.screen->authPasswdData = pw_list;
    /* A login whose password index is at or above this is view-only, and LibVNCServer then drops its
     * key and pointer events before the hooks. */
    m.screen->authPasswdFirstViewOnly = control ? 1 : 0;
    m.screen->passwordCheck = rfbCheckPasswordByList;
    m.screen->ptrAddEvent = control ? control_ptr : ignore_ptr;
    if (control) {
        m.screen->kbdAddEvent = control_key;
    }
    m.screen->newClientHook = new_client;

    if (control && control_start() < 0) {
        fprintf(stderr, "arca_mirror: cannot create the virtual keyboard and mouse (modprobe uinput?): %s\n",
                strerror(errno));
        return start_failed(&m);
    }
    if (control) {
        rfbRegisterProtocolExtension(&g_motion_ext);
    }

    rfbInitServer(m.screen);
    if (m.screen->listenSock == RFB_INVALID_SOCKET || m.screen->httpListenSock == RFB_INVALID_SOCKET) {
        fprintf(stderr, "arca_mirror: cannot listen on ports %d / %d\n", port, http_port);
        return start_failed(&m);
    }
    standin = eventfd(0, EFD_CLOEXEC);
    if (standin < 0) {
        fprintf(stderr, "arca_mirror: cannot create the HTTP gate: %s\n", strerror(errno));
        return start_failed(&m);
    }
    fprintf(stderr, "arca_mirror: %s -> RFB %d, HTTP %d, %d fps%s\n", source_name(&m, fb_path), port, http_port,
            fps, control ? ", remote control on" : "");

    period = 1000000LL / fps;
    slow = period > IDLE_PERIOD_US ? period : IDLE_PERIOD_US;
    while (!g_stop && rfbIsActive(m.screen)) {
        long long start = now_us();
        long long deadline = start + period;

        if (m.src == SRC_NONE && start >= m.retry_us) {
            retry_source(&m, fb_path);
        }
        if (have_viewer(m.screen)) {
            if (grab(&m) > 0) {
                active_us = start;
            }
            /* A static screen is grabbed at the slow rate until a frame changes or the viewer sends input. */
            if (start - active_us >= IDLE_AFTER_US) {
                deadline = start + slow;
            }
        } else {
            /* An open card keeps its console from being restored when the last app exits and pins the
               buffer it maps. */
            mirror_drm_close(&m.drm);
        }
        for (;;) {
            long long left;
            long long t;
            rfbSocket listen4, listen6;
            int gated;

            if (g_input_us > active_us) {
                active_us = g_input_us;
                if (deadline > start + period) {
                    deadline = start + period;
                }
            }
            left = deadline - now_us();
            if (g_stop || left <= 0) {
                break;
            }
            /* Short waits while HTTP is busy: the library polls HTTP once per call, the RFB select blocks. */
            t = now_us();
            if (m.screen->httpSock != RFB_INVALID_SOCKET) {
                http_seen = t;
            }
            if (t - http_seen < HTTP_BUSY_US && left > HTTP_SLICE_US) {
                left = HTTP_SLICE_US;
            }
            /* The library closes the open HTTP connection when a new one is pending; a never-readable
               stand-in keeps a browser's parallel requests queued in the kernel instead. */
            gated = m.screen->httpSock != RFB_INVALID_SOCKET && t - http_open_at < HTTP_HOLD_US;
            if (gated) {
                listen4 = m.screen->httpListenSock;
                listen6 = m.screen->httpListen6Sock;
                m.screen->httpListenSock = standin;
                if (listen6 != RFB_INVALID_SOCKET) {
                    m.screen->httpListen6Sock = standin;
                }
            }
            rfbProcessEvents(m.screen, (long)left);
            if (control) {
                sync_clients(m.screen);
            }
            if (gated) {
                m.screen->httpListenSock = listen4;
                m.screen->httpListen6Sock = listen6;
            } else if (m.screen->httpSock != RFB_INVALID_SOCKET) {
                http_open_at = now_us();
                if (keepalive(m.screen->httpSock) < 0) {
                    rfbErr("cannot enable keepalive on an HTTP socket: %s\n", strerror(errno));
                }
            }
        }
    }

    rfbShutdownServer(m.screen, TRUE);
    control_stop();
    rfbScreenCleanup(m.screen);
    close(standin);
    source_close(&m);
    free(m.shown);
    free(m.cur);
    free(m.raw);
    fprintf(stderr, "arca_mirror: stopped\n");
    return 0;
}
