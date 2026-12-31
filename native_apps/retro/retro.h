/* retro — libretro frontend for Arca: shared declarations.
 * The libretro ABI subset is declared here (stable ABI), not taken from libretro.h. */
#ifndef RETRO_H
#define RETRO_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

enum { PF_0RGB1555 = 0, PF_XRGB8888 = 1, PF_RGB565 = 2 };
#define RDEV_NONE 0
#define RDEV_JOYPAD 1
#define RDEV_ANALOG 5
#define RDEV_KEYBOARD 3
#define RDEV_MOUSE 2
#define RJ_SELECT 2
#define RJ_START 3

double now_s(void);

/* video backend: init once, present the core's newest frame, close restores */
typedef struct {
    const char *name;
    int  (*init)(void);
    /* convert/scale (timed as "conv") then flip on the next vsync ("present") */
    void (*frame)(const void *data, unsigned w, unsigned h, size_t pitch, int fmt, float aspect);
    void (*present)(void);
    void (*fill)(uint16_t rgb565);   /* whole screen, both pages (loading screen) */
    void (*close)(void);
} VideoBackend;
extern const VideoBackend video_sw, video_overlay, video_fbdev;
extern double vstat_conv, vstat_present, vstat_wait;   /* seconds, accumulated */
extern unsigned vstat_vsync_waits;
extern double vstat_hwread, vstat_hwswz;   /* GL read-back and the R/B swizzle, seconds, accumulated */
void video_dst_rect(unsigned w, unsigned h, float aspect, int integer,
                    unsigned *x, unsigned *y, unsigned *dw, unsigned *dh);
/* retro_scale.c: no device access */
void video_fit_rect(unsigned pw, unsigned ph, unsigned w, unsigned h, float aspect, int integer,
                    unsigned *x, unsigned *y, unsigned *dw, unsigned *dh);
void video_build_map(unsigned *map, unsigned dn, unsigned sn);
/* The mode-space rect of what video_fit_rect shows on a sw x sh surface that the display plane maps
 * onto mx,my mw x mh of the mode (kms_fit_rect): the plane rect a frame bypassing the surface takes. */
void video_kms_rect(unsigned sw, unsigned sh, unsigned w, unsigned h, float aspect,
                    int mx, int my, int mw, int mh, int *x, int *y, int *cw, int *ch);
/* The scanout buffer (of n) a zero-copy GPU frame may be drawn into: the first from turn on, wrapping, whose
 * busy[] is 0 (busy: on the display plane, or in a commit still waiting for its vblank).  -1 when none is. */
int  video_zc_pick(int n, const int *busy, int turn);
int  video_blit_nearest(void *dst, size_t dst_pitch, unsigned dbpp, unsigned dw, unsigned dh,
                        const unsigned *xmap, const unsigned *ymap,
                        const void *src, size_t pitch, int fmt);
/* The backend name a request resolves to: "overlay", "fbdev" or "sw". With the OMAP display
 * subsystem present: overlay and fbdev as named, anything else (sw, none) is sw. Without it the
 * plane ioctls of sw and overlay do not exist, so every request is fbdev. */
const char *video_resolve(const char *name, int omap_present);
/* Creates the folder and any missing parents (mkdir -p). 0 when it is now a directory, else -1 with errno set. */
int  retro_ensure_dir(const char *path);
/* retro_unzip.c: a zip content file unpacked for a core that loads from memory. retro_ext_in_list: 1 when
 * the name's extension is a token of the core's '|' list, case-insensitive, and never "zip". retro_unzip:
 * unpacks `zip` into /tmp/retro-unzip-<uid> and writes the path of the first matching file to out; -1 on failure. */
int  retro_ext_in_list(const char *name, const char *exts);
int  retro_unzip(const char *zip, const char *exts, char *out, size_t outsz);
int  fb0_open(void);       /* shared: fd of /dev/fb0, 16bpp 2-page mode */
void fb0_restore(void);
void vsync_guard(double pan_time);   /* returns once a vsync happened after pan_time */
void vsync_wait(void);

/* GPU context of a core (retro_hw.c, libretro SET_HW_RENDER; Raspberry Pi 4 only). hw_request answers
 * env 14 with the core's retro_hw_render_callback; hw_start sizes the frame buffer after
 * retro_get_system_av_info and hands back the core's context_reset (NULL without a context);
 * hw_frame reads the shown frame into an XRGB8888 copy (NULL: no picture). */
#define RETRO_HW_FRAME ((const void *)(intptr_t)-1)
bool hw_request(void *cb);
bool hw_active(void);
int  hw_start(unsigned max_w, unsigned max_h, void (**reset)(void));
const void *hw_frame(unsigned w, unsigned h, size_t *pitch);
void (*hw_destroy_fn(void))(void);
void hw_close(void);
/* the fbdev backend's KMS plane, for zero-copy GPU frames (retro_video.c): usable now; queue a scanout
 * buffer (an FbDrmScanout) for the next present; put the library surface back on the plane */
int  video_kms_ok(void);
void video_kms_queue(const void *scanout, unsigned w, unsigned h, float aspect);
void video_kms_own(void);
void video_kms_menu_closed(void);
int  video_kms_retry(void);   /* commit a held zero-copy frame whose turn has come: 1 when one went to the plane */
bool hw_zc_frame(unsigned w, unsigned h, float aspect);   /* true: the frame went to the plane */

/* audio */
int  aud_open(double core_rate, double core_fps);
void aud_push(const int16_t *stereo, size_t frames);
void aud_service(void);
void aud_stats(unsigned *ring_underruns, unsigned *dev_starved, double *level_ms, double *ratio);
void aud_close(void);
void aud_pause(void);       /* drop the ring and fall silent until the next push refills it */
bool aud_buffer_status(unsigned *pct, bool *underrun);   /* env 62: fill % of target, underrun since last call; false = audio not running */

/* input */
void in_open(void);
void in_poll(void);
int16_t in_state(unsigned port, unsigned dev, unsigned idx, unsigned id);
bool in_menu_req(void);    /* pad Select+Start, F12 (Esc on pad-style cores) asked for the menu */
void in_menu_mode(bool on); /* on: input goes to the menu queue, not the core */
int  in_menu_ev(void);      /* next MEV_*, 0 when none */
void in_release(void);      /* let go of every key and button the core holds */
extern bool in_computer;   /* keyboard goes to the core's keyboard, not the joypad */
extern void (*in_kbd_cb)(bool down, unsigned keycode, uint32_t ch, uint16_t mods);
void in_close(void);
enum { MEV_UP = 1, MEV_DOWN, MEV_LEFT, MEV_RIGHT, MEV_OK, MEV_BACK };

/* menu (retro_menu.c) */
/* disk_n: images the core has (0 or 1: no disk item in the menu); disk_cur: current index;
 * disk_set: eject, select, insert (libretro disk control); all NULL-safe */
struct menu_core { size_t (*size)(void); bool (*ser)(void *, size_t); bool (*unser)(const void *, size_t);
                   unsigned (*disk_n)(void); unsigned (*disk_cur)(void); bool (*disk_set)(unsigned);
                   /* per-game options page (retro_opts.h): core name, current value of a core option
                    * (NULL: unknown), live change (stores it for the core and flags a variable update) */
                   const char *core; const char *(*opt_get)(const char *key); void (*opt_set)(const char *key, const char *val); };
/* returns 1 to quit, 0 to resume */
int menu_run(const VideoBackend *vb, const struct menu_core *c, const uint16_t *bg, unsigned w, unsigned h,
             float aspect, const char *sys, const char *content, const volatile int *stop);
void video_row565(uint16_t *d, const void *s, unsigned w, int fmt);
#endif
