/* retro — the core's OpenGL / OpenGL ES context (libretro SET_HW_RENDER), on the Raspberry Pi 4 only.
 *
 * The Pi 4 card carries Mesa's V3D driver, and the context is EGL surfaceless on the V3D render node. The
 * core renders into a frame buffer object of ours. Under vc4 KMS each shown frame is blitted by the GPU into
 * a scanout buffer and goes on the display plane with a non-blocking commit (zero-copy, below). Otherwise
 * (the firmware framebuffer, a rotated screen, the pause menu's grab, any failed zero-copy step) the frame
 * is read back into an XRGB8888 copy, which takes the software path to the surface like any other frame.
 * EGL is loaded with dlopen, so the frontend runs unchanged on a card without it, and refuses the request
 * there. The ABI subset is declared here, as retro.h declares libretro's. */
#define _GNU_SOURCE
#include "retro.h"
#include "gpu_cap.h"
#include "fb_drm.h"
#include <drm/drm_fourcc.h>
#include <errno.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* struct retro_hw_render_callback */
struct hwcb {
    unsigned type;
    void (*context_reset)(void);
    uintptr_t (*get_current_framebuffer)(void);
    void (*(*get_proc_address)(const char *))(void);
    bool depth, stencil, bottom_left_origin;
    unsigned version_major, version_minor;
    bool cache_context;
    void (*context_destroy)(void);
    bool debug_context;
};
enum { HW_OPENGL = 1, HW_OPENGLES2, HW_OPENGL_CORE, HW_OPENGLES3, HW_OPENGLES_VERSION };

typedef void *EGLDisplay, *EGLContext;
typedef int32_t EGLint;
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_NONE 0x3038
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_OPENGL_API 0x30A2
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x1

#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_UNSIGNED_BYTE 0x1401
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_NEAREST 0x2600
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_LINUX_DMA_BUF_EXT 0x3270
#define EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define EGL_DMA_BUF_PLANE0_FD_EXT 0x3272
#define EGL_DMA_BUF_PLANE0_OFFSET_EXT 0x3273
#define EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274
#define EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT 0x3443
#define EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT 0x3444

static struct {
    EGLDisplay (*GetPlatformDisplay)(unsigned, void *, const intptr_t *);
    unsigned (*Initialize)(EGLDisplay, EGLint *, EGLint *);
    unsigned (*BindAPI)(unsigned);
    EGLContext (*CreateContext)(EGLDisplay, void *, EGLContext, const EGLint *);
    unsigned (*MakeCurrent)(EGLDisplay, void *, void *, EGLContext);
    unsigned (*DestroyContext)(EGLDisplay, EGLContext);
    unsigned (*Terminate)(EGLDisplay);
    EGLint (*GetError)(void);
    void (*(*GetProcAddress)(const char *))(void);
} egl;

static struct {
    const unsigned char *(*GetString)(unsigned);
    unsigned (*GetError)(void);
    void (*GetIntegerv)(unsigned, int *);
    void (*GenFramebuffers)(int, unsigned *);
    void (*DeleteFramebuffers)(int, const unsigned *);
    void (*BindFramebuffer)(unsigned, unsigned);
    void (*GenRenderbuffers)(int, unsigned *);
    void (*DeleteRenderbuffers)(int, const unsigned *);
    void (*BindRenderbuffer)(unsigned, unsigned);
    void (*RenderbufferStorage)(unsigned, unsigned, int, int);
    void (*FramebufferRenderbuffer)(unsigned, unsigned, unsigned, unsigned);
    unsigned (*CheckFramebufferStatus)(unsigned);
    void (*ReadPixels)(int, int, int, int, unsigned, unsigned, void *);
    void (*PixelStorei)(unsigned, int);
    void (*BindBuffer)(unsigned, unsigned);
    /* zero-copy present only: missing ones leave the read-back path */
    void (*BlitFramebuffer)(int, int, int, int, int, int, int, int, unsigned, unsigned);
    void (*EGLImageTargetRenderbufferStorageOES)(unsigned, void *);
    void (*Flush)(void);
    void (*Finish)(void);
    void *(*CreateImageKHR)(EGLDisplay, EGLContext, unsigned, void *, const EGLint *);
    unsigned (*DestroyImageKHR)(EGLDisplay, void *);
} gl;

static struct hwcb hw;
static bool active, pbo;            /* pbo: the context has pixel pack buffers (ES 3, desktop GL) */
static EGLDisplay dpy;
static EGLContext ctx;
static unsigned fbo, rb_color, rb_depth, fb_w, fb_h;
static uint32_t *rgba, *out;
static bool read_failed;

static uintptr_t cur_fb(void) { return fbo; }
static void (*proc_addr(const char *name))(void) { return egl.GetProcAddress(name); }

static bool egl_open(void)
{
    if (egl.GetProcAddress) { return true; }
    void *h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { fprintf(stderr, "retro: hw render: %s\n", dlerror()); return false; }
#define E(f) if (!(*(void **)&egl.f = dlsym(h, "egl" #f))) { fprintf(stderr, "retro: hw render: no egl" #f "\n"); return false; }
    E(GetPlatformDisplay) E(Initialize) E(BindAPI) E(CreateContext) E(MakeCurrent) E(DestroyContext)
    E(Terminate) E(GetError) E(GetProcAddress)
#undef E
    return true;
}

static bool gl_load(void)
{
#define G(f) if (!(*(void **)&gl.f = (void *)egl.GetProcAddress("gl" #f))) { fprintf(stderr, "retro: hw render: no gl" #f "\n"); return false; }
    G(GetString) G(GetError) G(GetIntegerv) G(GenFramebuffers) G(DeleteFramebuffers) G(BindFramebuffer)
    G(GenRenderbuffers) G(DeleteRenderbuffers) G(BindRenderbuffer) G(RenderbufferStorage)
    G(FramebufferRenderbuffer) G(CheckFramebufferStatus) G(ReadPixels) G(PixelStorei) G(BindBuffer)
#undef G
#define O(f, n) *(void **)&gl.f = (void *)egl.GetProcAddress(n);
    O(BlitFramebuffer, "glBlitFramebuffer") O(EGLImageTargetRenderbufferStorageOES, "glEGLImageTargetRenderbufferStorageOES")
    O(Flush, "glFlush") O(Finish, "glFinish") O(CreateImageKHR, "eglCreateImageKHR") O(DestroyImageKHR, "eglDestroyImageKHR")
#undef O
    return true;
}

static void ctx_free(void)
{
    if (dpy) {
        egl.MakeCurrent(dpy, NULL, NULL, NULL);
        if (ctx) { egl.DestroyContext(dpy, ctx); }
        egl.Terminate(dpy);
    }
    dpy = ctx = NULL;
}

static bool ctx_create(const struct hwcb *cb)
{
    dpy = egl.GetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    if (!dpy || !egl.Initialize(dpy, NULL, NULL)) {
        fprintf(stderr, "retro: hw render: no EGL display (0x%x): no GPU render node\n", egl.GetError());
        dpy = NULL; return false;
    }
    bool es = cb->type == HW_OPENGLES2 || cb->type == HW_OPENGLES3 || cb->type == HW_OPENGLES_VERSION;
    unsigned major = cb->type == HW_OPENGLES2 ? 2 : cb->type == HW_OPENGLES3 ? 3 : cb->version_major;
    unsigned minor = cb->type == HW_OPENGLES_VERSION || cb->type == HW_OPENGL_CORE ? cb->version_minor : 0;
    EGLint a[8]; int n = 0;
    if (major) { a[n++] = EGL_CONTEXT_MAJOR_VERSION; a[n++] = (EGLint)major; a[n++] = EGL_CONTEXT_MINOR_VERSION; a[n++] = (EGLint)minor; }
    if (cb->type == HW_OPENGL_CORE) { a[n++] = EGL_CONTEXT_OPENGL_PROFILE_MASK; a[n++] = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT; }
    a[n] = EGL_NONE;
    if (!egl.BindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API)
        || !(ctx = egl.CreateContext(dpy, NULL, NULL, a))
        || !egl.MakeCurrent(dpy, NULL, NULL, ctx)) {
        fprintf(stderr, "retro: hw render: no %s %u.%u context (0x%x)\n", es ? "OpenGL ES" : "OpenGL", major, minor, egl.GetError());
        ctx_free(); return false;
    }
    if (!gl_load()) { ctx_free(); return false; }
    const char *r = (const char *)gl.GetString(GL_RENDERER), *v = (const char *)gl.GetString(GL_VERSION);
    fprintf(stderr, "retro: hw render: %s, %s\n", r ? r : "?", v ? v : "?");
    if (!r || !strstr(r, "V3D")) {
        fprintf(stderr, "retro: hw render: renderer is not the V3D GPU, refused\n");
        ctx_free(); return false;
    }
    pbo = !es || major >= 3;
    return true;
}

bool hw_request(void *data)
{
    struct hwcb *cb = data;
    if (!cb) { return false; }
    if (!gpu_cap_gles3()) {
        fprintf(stderr, "retro: hw render: refused, no GLES 3 render node (V3D)\n");
        return false;
    }
    if (cb->type < HW_OPENGL || cb->type > HW_OPENGLES_VERSION) {
        fprintf(stderr, "retro: hw render: context type %u refused (OpenGL and OpenGL ES only)\n", cb->type);
        return false;
    }
    if (active) { ctx_free(); active = false; }
    if (!egl_open() || !ctx_create(cb)) { return false; }
    cb->get_current_framebuffer = cur_fb;
    cb->get_proc_address = proc_addr;
    hw = *cb;
    active = true;
    return true;
}

bool hw_active(void) { return active; }

static void zc_setup(void);

int hw_start(unsigned w, unsigned h, void (**reset)(void))
{
    *reset = NULL;
    if (!active) { return 0; }
    if (!w || !h || w > 4096 || h > 4096) { fprintf(stderr, "retro: hw render: frame size %ux%u refused\n", w, h); return -1; }
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenRenderbuffers(1, &rb_color);
    gl.BindRenderbuffer(GL_RENDERBUFFER, rb_color);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (int)w, (int)h);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb_color);
    if (hw.depth || hw.stencil) {
        gl.GenRenderbuffers(1, &rb_depth);
        gl.BindRenderbuffer(GL_RENDERBUFFER, rb_depth);
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (int)w, (int)h);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb_depth);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb_depth);
    }
    gl.BindRenderbuffer(GL_RENDERBUFFER, 0);
    unsigned st = gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "retro: hw render: frame buffer incomplete (0x%x)\n", st); return -1; }
    rgba = malloc((size_t)w * h * 4); out = malloc((size_t)w * h * 4);
    if (!rgba || !out) { fprintf(stderr, "retro: hw render: out of memory\n"); return -1; }
    fb_w = w; fb_h = h;
    fprintf(stderr, "retro: hw render: frame buffer %ux%u%s\n", w, h, rb_depth ? " with depth/stencil" : "");
    zc_setup();
    *reset = hw.context_reset;
    return 0;
}

double vstat_hwread, vstat_hwswz;   /* read-back and swizzle time, for the stats line */

const void *hw_frame(unsigned w, unsigned h, size_t *pitch)
{
    if (!fbo || read_failed) { return NULL; }
    if (w > fb_w) { w = fb_w; }
    if (h > fb_h) { h = fb_h; }
    int prev_fb = 0, prev_pbo = 0, prev_align = 4;
    gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fb);
    gl.GetIntegerv(GL_PACK_ALIGNMENT, &prev_align);
    if (pbo) { gl.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prev_pbo); gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0); }
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    /* error flags stay set until read, so clear the ones the core's frame left (GLideN64 leaves
     * GL_INVALID_ENUM); the bound keeps a lost context, which reports forever, from looping */
    for (int i = 0; i < 8 && gl.GetError(); i++) { }
    double tr0 = now_s();
    gl.ReadPixels(0, 0, (int)w, (int)h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    vstat_hwread += now_s() - tr0;
    unsigned err = gl.GetError();
    gl.PixelStorei(GL_PACK_ALIGNMENT, prev_align);
    if (pbo) { gl.BindBuffer(GL_PIXEL_PACK_BUFFER, (unsigned)prev_pbo); }
    gl.BindFramebuffer(GL_FRAMEBUFFER, (unsigned)prev_fb);
    if (err) { fprintf(stderr, "retro: hw render: frame read failed (0x%x), no picture\n", err); read_failed = true; return NULL; }
    /* GL rows run bottom-up; bytes R,G,B,A become the little-endian XRGB8888 word */
    double ts0 = now_s();
    for (unsigned j = 0; j < h; j++) {
        const uint32_t *s = rgba + (size_t)(hw.bottom_left_origin ? h - 1 - j : j) * w;
        uint32_t *d = out + (size_t)j * w;
        for (unsigned i = 0; i < w; i++) { uint32_t v = s[i]; d[i] = (v & 0xff) << 16 | (v & 0xff00) | (v >> 16 & 0xff); }
    }
    vstat_hwswz += now_s() - ts0;
    *pitch = (size_t)w * 4;
    return out;
}

/* Zero-copy present (vc4 KMS): the shown frame is blitted into a scanout buffer the GPU imported as an
 * EGLImage, and that buffer goes on the display plane; no read-back, no swizzle, no copy to the surface.
 * Any failed step leaves the read-back path. Three buffers: one on the plane, one in a commit waiting for its
 * vblank, one to draw into, so neither the GPU nor the core ever waits for the display; a frame that finds
 * the last commit still pending is dropped (fb_drm_scanout_show answers 1). */
#define ZC_N 3
static FbDrmScanout zs[ZC_N];
static void *zimg[ZC_N];
static unsigned zrb[ZC_N], zfbo[ZC_N];
static int zn, zi;
#define ZC_FINISH 0   /* 1: glFinish instead of glFlush before the commit (implicit dma-buf fences not honoured) */

static void zc_free(void)
{
    video_kms_own();   /* removing a buffer on screen would turn the plane off */
    for (int i = 0; i < ZC_N; i++) {
        if (zfbo[i]) { gl.DeleteFramebuffers(1, &zfbo[i]); }
        if (zrb[i]) { gl.DeleteRenderbuffers(1, &zrb[i]); }
        if (zimg[i]) { gl.DestroyImageKHR(dpy, zimg[i]); }
        if (zs[i].fb_id || zs[i].handle || zs[i].fd > 0) { fb_drm_scanout_free(&zs[i]); }
        zfbo[i] = zrb[i] = 0; zimg[i] = NULL;
    }
    zn = zi = 0;
}

static const char *zc_try(uint32_t fourcc)
{
    for (int i = 0; i < ZC_N; i++) {
        if (fb_drm_scanout_new((int)fb_w, (int)fb_h, fourcc, &zs[i])) { return "no scanout buffer"; }
        /* The modifier must be stated as linear (0): a V3D screen opened on the render node alone takes an
         * import without one as UIF-tiled, and the display, which reads the dumb buffer linear, shows the
         * tiles as a garbled picture. A driver without modifier import refuses the image: read-back. */
        EGLint a[] = { EGL_WIDTH, (EGLint)fb_w, EGL_HEIGHT, (EGLint)fb_h, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)fourcc,
                       EGL_DMA_BUF_PLANE0_FD_EXT, zs[i].fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
                       EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)zs[i].pitch,
                       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, 0, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, 0, EGL_NONE };
        if (!(zimg[i] = gl.CreateImageKHR(dpy, NULL, EGL_LINUX_DMA_BUF_EXT, NULL, a))) {
            fprintf(stderr, "retro: hw render: dma-buf import failed (0x%x)\n", egl.GetError()); return "dma-buf import";
        }
        gl.GenRenderbuffers(1, &zrb[i]);
        gl.BindRenderbuffer(GL_RENDERBUFFER, zrb[i]);
        gl.EGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, zimg[i]);
        gl.BindRenderbuffer(GL_RENDERBUFFER, 0);
        gl.GenFramebuffers(1, &zfbo[i]);
        gl.BindFramebuffer(GL_FRAMEBUFFER, zfbo[i]);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, zrb[i]);
        unsigned st = gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr, "retro: hw render: scanout frame buffer incomplete (0x%x)\n", st); return "scanout frame buffer";
        }
        zn = i + 1;
    }
    return NULL;
}

static void zc_setup(void)
{
    const char *why = NULL;
    if (!video_kms_ok()) { why = "no KMS plane"; }
    else if (!gl.BlitFramebuffer || !gl.EGLImageTargetRenderbufferStorageOES || !gl.Flush || !gl.Finish
             || !gl.CreateImageKHR || !gl.DestroyImageKHR) { why = "no EGLImage/blit entry points"; }
    else {
        const uint32_t f[2] = { DRM_FORMAT_XBGR8888, DRM_FORMAT_XRGB8888 };   /* XBGR: the bytes GL writes */
        why = "plane lists neither XBGR8888 nor XRGB8888";
        for (int k = 0; k < 2; k++) {
            if (!fb_drm_plane_has(f[k])) { continue; }
            if (!(why = zc_try(f[k]))) {
                fprintf(stderr, "retro: hw render: zero-copy present on the KMS plane (%d buffers %ux%u %s)\n",
                        zn, fb_w, fb_h, k ? "XRGB8888" : "XBGR8888");
                return;
            }
            zc_free();
        }
    }
    fprintf(stderr, "retro: hw render: read-back (%s)\n", why);
}

bool hw_zc_frame(unsigned w, unsigned h, float aspect)
{
    if (!zn) { return false; }
    if (!video_kms_ok()) { fprintf(stderr, "retro: hw render: KMS plane gone, read-back\n"); zc_free(); return false; }
    double t0 = now_s();
    if (w > fb_w) { w = fb_w; }
    if (h > fb_h) { h = fb_h; }
    /* never the buffer on the plane nor the one whose commit waits for its vblank: with three, one is free */
    int busy[ZC_N];
    for (int i = 0; i < zn; i++) { busy[i] = fb_drm_scanout_busy(&zs[i]); }
    if ((zi = video_zc_pick(zn, busy, zi)) < 0) { zi = 0; video_kms_queue(NULL, w, h, aspect); return true; }   /* dropped */
    int prev_rd = 0, prev_dr = 0;
    gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_rd);
    gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_dr);   /* = GL_DRAW_FRAMEBUFFER_BINDING */
    for (int i = 0; i < 8 && gl.GetError(); i++) { }
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, zfbo[zi]);
    bool flip = hw.bottom_left_origin;   /* the scanout's row 0 is the top */
    gl.BlitFramebuffer(0, 0, (int)w, (int)h, 0, flip ? (int)h : 0, (int)w, flip ? 0 : (int)h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    unsigned err = gl.GetError();
    if (ZC_FINISH) { gl.Finish(); } else { gl.Flush(); }
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, (unsigned)prev_rd);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (unsigned)prev_dr);
    if (err) { fprintf(stderr, "retro: hw render: blit to the scanout failed (0x%x), read-back\n", err); zc_free(); return false; }
    video_kms_queue(&zs[zi], w, h, aspect);
    zi = zi + 1 < zn ? zi + 1 : 0;
    vstat_conv += now_s() - t0;
    return true;
}

void (*hw_destroy_fn(void))(void) { return active ? hw.context_destroy : NULL; }

void hw_close(void)
{
    if (!active) { return; }
    zc_free();
    if (fbo) { gl.DeleteFramebuffers(1, &fbo); }
    if (rb_color) { gl.DeleteRenderbuffers(1, &rb_color); }
    if (rb_depth) { gl.DeleteRenderbuffers(1, &rb_depth); }
    fbo = rb_color = rb_depth = 0;
    ctx_free();
    free(rgba); free(out); rgba = out = NULL;
    active = false;
}
