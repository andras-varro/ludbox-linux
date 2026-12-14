/* retro — the core's OpenGL / OpenGL ES context (libretro SET_HW_RENDER), on the Raspberry Pi 4 only.
 *
 * The Pi 4 card carries Mesa's V3D driver, and its device tree enables the V3D render node beside the
 * firmware framebuffer (no KMS). The context is EGL surfaceless on that node. The core renders into a
 * frame buffer object of ours; each frame that is shown is read back into an XRGB8888 copy, which takes
 * the software path to fb0 like any other frame. EGL is loaded with dlopen, so the frontend runs
 * unchanged on a card without it, and refuses the request there. The ABI subset is declared here, as
 * retro.h declares libretro's. */
#define _GNU_SOURCE
#include "retro.h"
#include "gpu_cap.h"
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

void (*hw_destroy_fn(void))(void) { return active ? hw.context_destroy : NULL; }

void hw_close(void)
{
    if (!active) { return; }
    if (fbo) { gl.DeleteFramebuffers(1, &fbo); }
    if (rb_color) { gl.DeleteRenderbuffers(1, &rb_color); }
    if (rb_depth) { gl.DeleteRenderbuffers(1, &rb_depth); }
    fbo = rb_color = rb_depth = 0;
    ctx_free();
    free(rgba); free(out); rgba = out = NULL;
    active = false;
}
