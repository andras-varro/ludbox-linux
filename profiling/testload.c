/* testload.c - small loads for checking the profiling tools against known behaviour.
 *
 *   testload cpu <secs>            nested calls that burn one core; the hot leaf and its callers are known
 *   testload grow <secs> <kb/s>    allocates and touches <kb/s> every second and leaks one file descriptor a second
 *   testload steady <secs>         fixed allocation, fixed descriptors
 *   testload gl <secs> [passes]    GLES2 render node load: a heavy fragment shader into an offscreen target
 *
 * Every mode ends by itself after <secs>. The GL mode loads libEGL, libgbm and libGLESv2 at run time, so the
 * program builds without GL headers; it needs /dev/dri/renderD128 and the Mesa libraries of the system it runs on.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile unsigned sink;

__attribute__((noinline)) static unsigned leaf_mix(unsigned x)
{
    for (int i = 0; i < 4000; i++) {
        x = x * 1664525u + 1013904223u;
    }
    return x;
}

__attribute__((noinline)) static unsigned mid_a(unsigned x)
{
    return leaf_mix(x) + 1;
}

__attribute__((noinline)) static unsigned mid_b(unsigned x)
{
    return mid_a(x ^ 5u) + leaf_mix(x);
}

__attribute__((noinline)) static unsigned top_work(unsigned x)
{
    return mid_b(x) + mid_a(x);
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int run_cpu(double secs)
{
    double end = now() + secs;
    unsigned x = 1;
    while (now() < end) {
        for (int i = 0; i < 200; i++) {
            x = top_work(x);
        }
    }
    sink = x;
    return 0;
}

static int run_grow(double secs, long kb)
{
    double end = now() + secs;
    while (now() < end) {
        size_t n = (size_t)kb * 1024;
        char *p = malloc(n);
        if (p == NULL) {
            return 1;
        }
        memset(p, 0x5a, n);
        if (open("/dev/null", O_RDONLY) < 0) {
            return 1;
        }
        usleep(1000000);
    }
    return 0;
}

static int run_steady(double secs)
{
    size_t n = 8u << 20;
    char *p = malloc(n);
    if (p == NULL) {
        return 1;
    }
    memset(p, 0x5a, n);
    double end = now() + secs;
    while (now() < end) {
        usleep(200000);
        p[(size_t)(now() * 1000) % n] ^= 1;
    }
    return 0;
}

typedef void *(*fn_get_proc)(const char *);
typedef void *(*fn_get_platform_display)(unsigned, void *, const int *);
typedef unsigned (*fn_initialize)(void *, int *, int *);
typedef unsigned (*fn_bind_api)(unsigned);
typedef unsigned (*fn_choose_config)(void *, const int *, void **, int, int *);
typedef void *(*fn_create_context)(void *, void *, void *, const int *);
typedef unsigned (*fn_make_current)(void *, void *, void *, void *);
typedef void *(*fn_gbm_create)(int);

#define EGL_PLATFORM_GBM_KHR 0x31D7
#define EGL_NONE 0x3038
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 4
#define EGL_SURFACE_TYPE 0x3033
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_CONTEXT_CLIENT_VERSION 0x3098

#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_TRIANGLE_STRIP 5
#define GL_FLOAT 0x1406
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_NEAREST 0x2600

static void *must(void *h, const char *name)
{
    void *p = dlsym(h, name);
    if (p == NULL) {
        fprintf(stderr, "testload: %s is missing\n", name);
        exit(2);
    }
    return p;
}

static int run_gl(double secs, int passes)
{
    void *egl = dlopen("libEGL.so.1", RTLD_NOW);
    void *gles = dlopen("libGLESv2.so.2", RTLD_NOW);
    void *gbm = dlopen("libgbm.so.1", RTLD_NOW);
    if (egl == NULL || gles == NULL || gbm == NULL) {
        fprintf(stderr, "testload: libEGL, libGLESv2 or libgbm is not available\n");
        return 2;
    }
    fn_get_proc get_proc = (fn_get_proc)must(egl, "eglGetProcAddress");
    fn_get_platform_display get_display = (fn_get_platform_display)get_proc("eglGetPlatformDisplayEXT");
    fn_initialize initialize = (fn_initialize)must(egl, "eglInitialize");
    fn_bind_api bind_api = (fn_bind_api)must(egl, "eglBindAPI");
    fn_choose_config choose_config = (fn_choose_config)must(egl, "eglChooseConfig");
    fn_create_context create_context = (fn_create_context)must(egl, "eglCreateContext");
    fn_make_current make_current = (fn_make_current)must(egl, "eglMakeCurrent");
    fn_gbm_create gbm_create = (fn_gbm_create)must(gbm, "gbm_create_device");
    if (get_display == NULL) {
        fprintf(stderr, "testload: eglGetPlatformDisplayEXT is missing\n");
        return 2;
    }

    int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("testload: /dev/dri/renderD128");
        return 2;
    }
    void *dev = gbm_create(fd);
    void *dpy = dev != NULL ? get_display(EGL_PLATFORM_GBM_KHR, dev, NULL) : NULL;
    int major = 0;
    int minor = 0;
    if (dpy == NULL || !initialize(dpy, &major, &minor)) {
        fprintf(stderr, "testload: no EGL display on the render node\n");
        return 2;
    }
    bind_api(EGL_OPENGL_ES_API);
    const int cfg_attr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE };
    void *cfg = NULL;
    int ncfg = 0;
    if (!choose_config(dpy, cfg_attr, &cfg, 1, &ncfg) || ncfg < 1) {
        fprintf(stderr, "testload: no usable EGL config\n");
        return 2;
    }
    const int ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    void *ctx = create_context(dpy, cfg, NULL, ctx_attr);
    if (ctx == NULL || !make_current(dpy, NULL, NULL, ctx)) {
        fprintf(stderr, "testload: surfaceless context failed\n");
        return 2;
    }

    unsigned (*create_shader)(unsigned) = must(gles, "glCreateShader");
    void (*shader_source)(unsigned, int, const char *const *, const int *) = must(gles, "glShaderSource");
    void (*compile_shader)(unsigned) = must(gles, "glCompileShader");
    void (*get_shaderiv)(unsigned, unsigned, int *) = must(gles, "glGetShaderiv");
    unsigned (*create_program)(void) = must(gles, "glCreateProgram");
    void (*attach_shader)(unsigned, unsigned) = must(gles, "glAttachShader");
    void (*link_program)(unsigned) = must(gles, "glLinkProgram");
    void (*get_programiv)(unsigned, unsigned, int *) = must(gles, "glGetProgramiv");
    void (*use_program)(unsigned) = must(gles, "glUseProgram");
    void (*gen_textures)(int, unsigned *) = must(gles, "glGenTextures");
    void (*bind_texture)(unsigned, unsigned) = must(gles, "glBindTexture");
    void (*tex_image)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *) = must(gles, "glTexImage2D");
    void (*tex_param)(unsigned, unsigned, int) = must(gles, "glTexParameteri");
    void (*gen_fbo)(int, unsigned *) = must(gles, "glGenFramebuffers");
    void (*bind_fbo)(unsigned, unsigned) = must(gles, "glBindFramebuffer");
    void (*fbo_tex)(unsigned, unsigned, unsigned, unsigned, int) = must(gles, "glFramebufferTexture2D");
    unsigned (*fbo_status)(unsigned) = must(gles, "glCheckFramebufferStatus");
    void (*viewport)(int, int, int, int) = must(gles, "glViewport");
    int (*attrib_loc)(unsigned, const char *) = must(gles, "glGetAttribLocation");
    void (*vattrib)(unsigned, int, unsigned, unsigned char, int, const void *) = must(gles, "glVertexAttribPointer");
    void (*enable_attrib)(unsigned) = must(gles, "glEnableVertexAttribArray");
    void (*draw)(unsigned, int, int) = must(gles, "glDrawArrays");
    void (*finish)(void) = must(gles, "glFinish");
    int (*uniform_loc)(unsigned, const char *) = must(gles, "glGetUniformLocation");
    void (*uniform1f)(int, float) = must(gles, "glUniform1f");

    const char *vs_src = "attribute vec2 p; varying vec2 uv; void main(){ uv = p; gl_Position = vec4(p, 0.0, 1.0); }";
    char fs_src[512];
    snprintf(fs_src, sizeof(fs_src),
             "precision mediump float; varying vec2 uv; uniform float t;"
             "void main(){ float a = uv.x * 3.0 + t; float s = 0.0;"
             "for (int i = 0; i < 64; i++) { a = sin(a) * 1.7 + cos(a * 0.5 + uv.y); s += a * 0.015625; }"
             "gl_FragColor = vec4(fract(s), fract(s * 2.0), fract(s * 3.0), 1.0); }");
    const char *fs_ptr = fs_src;
    unsigned vs = create_shader(GL_VERTEX_SHADER);
    unsigned fs = create_shader(GL_FRAGMENT_SHADER);
    int ok = 0;
    shader_source(vs, 1, &vs_src, NULL);
    compile_shader(vs);
    get_shaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        fprintf(stderr, "testload: vertex shader failed\n");
        return 2;
    }
    shader_source(fs, 1, &fs_ptr, NULL);
    compile_shader(fs);
    get_shaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        fprintf(stderr, "testload: fragment shader failed\n");
        return 2;
    }
    unsigned prog = create_program();
    attach_shader(prog, vs);
    attach_shader(prog, fs);
    link_program(prog);
    get_programiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        fprintf(stderr, "testload: program link failed\n");
        return 2;
    }
    use_program(prog);

    unsigned tex = 0;
    unsigned fbo = 0;
    gen_textures(1, &tex);
    bind_texture(GL_TEXTURE_2D, tex);
    tex_image(GL_TEXTURE_2D, 0, GL_RGBA, 1024, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_param(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gen_fbo(1, &fbo);
    bind_fbo(GL_FRAMEBUFFER, fbo);
    fbo_tex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (fbo_status(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "testload: offscreen target is incomplete\n");
        return 2;
    }
    viewport(0, 0, 1024, 1024);
    static const float quad[8] = { -1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f };
    int loc = attrib_loc(prog, "p");
    vattrib((unsigned)loc, 2, GL_FLOAT, 0, 0, quad);
    enable_attrib((unsigned)loc);
    int tloc = uniform_loc(prog, "t");

    double end = now() + secs;
    unsigned frames = 0;
    while (now() < end) {
        for (int i = 0; i < passes; i++) {
            uniform1f(tloc, (float)(frames++) * 0.01f);
            draw(GL_TRIANGLE_STRIP, 0, 4);
        }
        finish();
    }
    printf("testload gl: %u draws\n", frames);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "cpu") == 0) {
        return run_cpu(atof(argv[2]));
    }
    if (argc >= 4 && strcmp(argv[1], "grow") == 0) {
        return run_grow(atof(argv[2]), atol(argv[3]));
    }
    if (argc >= 3 && strcmp(argv[1], "steady") == 0) {
        return run_steady(atof(argv[2]));
    }
    if (argc >= 3 && strcmp(argv[1], "gl") == 0) {
        return run_gl(atof(argv[2]), argc >= 4 ? atoi(argv[3]) : 1);
    }
    fprintf(stderr, "usage: testload cpu <secs> | grow <secs> <kb/s> | steady <secs> | gl <secs> [passes]\n");
    return 2;
}
