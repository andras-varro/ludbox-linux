#include "hardware.h"
#include "config.h"
#include "board.h"
#include "blank_decide.h"
#include "profile_blank.h"
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/fb.h>


/* ── Config cache ───────────────────────────────────────────────────────── */

static bool     hw_config_loaded = false;
static bool     hw_led_enabled = true;
static int      hw_led_brightness_pct = 100;
static int      hw_backlight_brightness_pct = 100;
static int      hw_blank_minutes = BLANK_DEFAULT_MINUTES;

static void hw_load_config(void) {
    if (hw_config_loaded) return;
    hw_config_loaded = true;

    Config cfg;
    config_init(&cfg);
    if (config_load(&cfg) == 0) {
        hw_led_enabled = config_led_enabled(&cfg);
        hw_led_brightness_pct = config_led_brightness(&cfg);
        hw_backlight_brightness_pct = config_backlight_brightness(&cfg);
    }
    /* the blank delay is the active profile's own (profile_blank.h); an empty cfg (no file) gives the default */
    hw_blank_minutes = profile_blank_minutes(&cfg);
}

void hw_reload_config(void) {
    hw_config_loaded = false;
    hw_load_config();
}

/** Scale a 0-100 brightness value by a percentage factor. */
static uint8_t hw_scale_brightness(uint8_t brightness, int pct) {
    if (pct >= 100) return brightness;
    if (pct <= 0) return 0;
    return (uint8_t)((int)brightness * pct / 100);
}

/**
 * Inverse of hw_scale_brightness(): raw sysfs duty cycle -> setter space.
 *
 * The setters take "percent of the user's configured maximum" and scale down
 * before writing, so a getter that returned the raw sysfs value put the two
 * halves of the API in different units. Every save/restore pair then multiplied
 * the panel by pct/100 again on each run — three sweeps at 50% left the
 * backlight at 12%. Returning setter space makes
 * hw_set_backlight(hw_get_backlight()) a no-op, which is what callers assume.
 *
 * A raw value larger than the configured maximum can only come from something
 * that bypassed the API, so it clamps to 100 rather than reporting >100.
 */
static int hw_unscale_brightness(int raw, int pct) {
    if (raw < 0) return raw;          /* propagate the read error unchanged */
    if (pct >= 100) return raw;
    if (pct <= 0) return 0;
    int v = raw * 100 / pct;
    return (v > 100) ? 100 : v;
}

/* Sysfs nodes per board.  A node is the first candidate that exists; none found
 * is logged once and every later call on it fails quietly.  A node with no
 * candidates on a board (the rpi4 LEDs) is absent by design: writes succeed as
 * a no-op and reads report 0.  The rpi4 backlight names are the kernel's
 * backlight class for the official DSI panel [unverified on a unit]; its range is
 * max_brightness, mapped from the 0-100 the API speaks. */
typedef enum { NODE_RED, NODE_GREEN, NODE_BACKLIGHT, NODE_COUNT } HwNode;

static const char *const rw20_red[]   = { "/sys/class/leds/red_led/brightness", NULL };
static const char *const rw20_green[] = { "/sys/class/leds/green_led/brightness", NULL };
static const char *const rw20_bl[]    = { "/sys/class/leds/backlight/brightness", NULL };
static const char *const rpi4_bl[]    = { "/sys/class/backlight/rpi_backlight/brightness",
                                          "/sys/class/backlight/10-0045/brightness",
                                          "/sys/class/backlight/backlight/brightness", NULL };
static const char *const none_nodes[] = { NULL };

static const char *const *node_candidates(HwNode n) {
    if (board_profile() == BOARD_RPI4) {
        return n == NODE_BACKLIGHT ? rpi4_bl : none_nodes;
    }
    return n == NODE_RED ? rw20_red : n == NODE_GREEN ? rw20_green : rw20_bl;
}

static const char *node_label[NODE_COUNT] = { "red LED", "green LED", "backlight" };

static char        sysfs_prefix[128] = "";
static char        node_path_buf[NODE_COUNT][256];
static int         node_max[NODE_COUNT];
static bool        node_probed[NODE_COUNT];
static bool        node_found[NODE_COUNT];

void hw_set_sysfs_prefix(const char *prefix) {
    snprintf(sysfs_prefix, sizeof(sysfs_prefix), "%s", prefix ? prefix : "");
    memset(node_probed, 0, sizeof(node_probed));
    memset(node_found, 0, sizeof(node_found));
}

static void node_probe(HwNode n) {
    if (node_probed[n]) {
        return;
    }
    node_probed[n] = true;
    node_max[n] = 100;
    const char *const *c = node_candidates(n);
    if (c[0] == NULL) {
        return;
    }
    for (; *c != NULL; c++) {
        snprintf(node_path_buf[n], sizeof(node_path_buf[n]), "%s%s", sysfs_prefix, *c);
        if (access(node_path_buf[n], W_OK) == 0) {
            node_found[n] = true;
            if (board_profile() == BOARD_RPI4 && n == NODE_BACKLIGHT) {
                char mp[256];
                snprintf(mp, sizeof(mp), "%s", node_path_buf[n]);
                char *slash = strrchr(mp, '/');
                if (slash != NULL) {
                    snprintf(slash + 1, sizeof(mp) - (size_t)(slash + 1 - mp), "max_brightness");
                    FILE *f = fopen(mp, "r");
                    int m = 0;
                    if (f != NULL) {
                        if (fscanf(f, "%d", &m) != 1) {
                            m = 0;
                        }
                        fclose(f);
                    }
                    if (m > 0) {
                        node_max[n] = m;
                    }
                }
            }
            return;
        }
    }
    fprintf(stderr, "hardware: no %s node on this board (first tried %s%s)\n",
            node_label[n], sysfs_prefix, node_candidates(n)[0]);
}

/* True when the board has this node by design (a candidate list exists). */
static bool node_expected(HwNode n) {
    return node_candidates(n)[0] != NULL;
}

/* Resolved path, or NULL when absent. */
static const char *node_path(HwNode n) {
    node_probe(n);
    return node_found[n] ? node_path_buf[n] : NULL;
}

bool hw_backlight_present(void) {
    return node_path(NODE_BACKLIGHT) != NULL;
}

bool hw_leds_present(void) {
    return node_path(NODE_RED) != NULL && node_path(NODE_GREEN) != NULL;
}

static int node_write(HwNode n, uint8_t pct) {
    const char *path = node_path(n);
    if (path == NULL) {
        return node_expected(n) ? -1 : 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        fprintf(stderr, "Error opening %s: %s\n", path, strerror(errno));
        return -1;
    }
    char buf[12];
    int len = snprintf(buf, sizeof(buf), "%d", (int)pct * node_max[n] / 100);
    ssize_t written = write(fd, buf, (size_t)len);
    close(fd);
    if (written < 0) {
        fprintf(stderr, "Error writing to %s: %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

/* 0-100, or -1 when unreadable; an absent-by-design node reads 0. */
static int node_read(HwNode n) {
    const char *path = node_path(n);
    if (path == NULL) {
        return node_expected(n) ? -1 : 0;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "Error opening %s: %s\n", path, strerror(errno));
        return -1;
    }
    char buf[12];
    ssize_t bytes_read = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (bytes_read < 0) {
        fprintf(stderr, "Error reading from %s: %s\n", path, strerror(errno));
        return -1;
    }
    buf[bytes_read] = '\0';
    int raw = atoi(buf);
    return node_max[n] == 100 ? raw : (raw * 100 + node_max[n] / 2) / node_max[n];
}

static int led_node(LEDColor led) {
    switch (led) {
        case LED_RED:
            return NODE_RED;
        case LED_GREEN:
            return NODE_GREEN;
        default:
            return -1;
    }
}

int hw_init(void) {
    int missing = 0;
    for (int n = 0; n < NODE_COUNT; n++) {
        if (node_expected((HwNode)n) && node_path((HwNode)n) == NULL) {
            missing++;
        }
    }
    if (missing > 0) {
        fprintf(stderr, "Hardware control initialization completed with %d warnings\n", missing);
        fprintf(stderr, "Note: Root privileges may be required for hardware access\n");
    }
    return 0;  // Return success even with warnings
}

int hw_set_led(LEDColor led, uint8_t brightness) {
    hw_load_config();
    if (!hw_led_enabled) return 0;  /* LEDs disabled by config */
    brightness = hw_scale_brightness(brightness, hw_led_brightness_pct);

    int n = led_node(led);
    if (n < 0) {
        fprintf(stderr, "Error: Invalid LED color\n");
        return -1;
    }
    return node_write((HwNode)n, brightness);
}

int hw_get_led(LEDColor led) {
    int n = led_node(led);
    if (n < 0) {
        fprintf(stderr, "Error: Invalid LED color\n");
        return -1;
    }

    hw_load_config();
    return hw_unscale_brightness(node_read((HwNode)n), hw_led_brightness_pct);
}

int hw_set_red_led(uint8_t brightness) {
    return hw_set_led(LED_RED, brightness);
}

int hw_set_green_led(uint8_t brightness) {
    return hw_set_led(LED_GREEN, brightness);
}

int hw_set_leds(uint8_t red, uint8_t green) {
    int ret1 = hw_set_led(LED_RED, red);
    int ret2 = hw_set_led(LED_GREEN, green);
    return (ret1 < 0 || ret2 < 0) ? -1 : 0;
}

int hw_get_led_state(LEDState *state) {
    if (state == NULL) {
        fprintf(stderr, "Error: NULL state pointer\n");
        return -1;
    }
    
    int red = hw_get_led(LED_RED);
    int green = hw_get_led(LED_GREEN);
    
    if (red < 0 || green < 0) {
        return -1;
    }
    
    state->red_brightness = (uint8_t)red;
    state->green_brightness = (uint8_t)green;
    
    return 0;
}

int hw_leds_off(void) {
    /* Always write 0 — cleanup must work regardless of config */
    int ret1 = node_write(NODE_RED, 0);
    int ret2 = node_write(NODE_GREEN, 0);
    return (ret1 < 0 || ret2 < 0) ? -1 : 0;
}

int hw_set_backlight(uint8_t brightness) {
    hw_load_config();
    brightness = hw_scale_brightness(brightness, hw_backlight_brightness_pct);

    return node_write(NODE_BACKLIGHT, brightness);
}

int hw_set_backlight_raw(uint8_t brightness) {
    /* Deliberately unscaled — see the header.  Used by the settings sliders,
     * which are choosing the scale factor itself, so hw_set_backlight() would
     * apply the previous factor on top and preview the wrong brightness. */
    return node_write(NODE_BACKLIGHT, brightness);
}

int hw_get_backlight(void) {
    hw_load_config();
    return hw_unscale_brightness(node_read(NODE_BACKLIGHT),
                                 hw_backlight_brightness_pct);
}

int hw_pulse_led(LEDColor led, uint32_t duration_ms, uint8_t max_brightness) {
    const int steps = 20;
    const uint32_t step_delay_us = (duration_ms * 1000) / (2 * steps);
    
    // Fade in
    for (int i = 0; i <= steps; i++) {
        uint8_t brightness = (max_brightness * i) / steps;
        if (hw_set_led(led, brightness) < 0) {
            return -1;
        }
        usleep(step_delay_us);
    }
    
    // Fade out
    for (int i = steps; i >= 0; i--) {
        uint8_t brightness = (max_brightness * i) / steps;
        if (hw_set_led(led, brightness) < 0) {
            return -1;
        }
        usleep(step_delay_us);
    }
    
    return 0;
}

int hw_blink_led(LEDColor led, int count, uint32_t on_ms, uint32_t off_ms, uint8_t brightness) {
    for (int i = 0; i < count; i++) {
        // Turn on
        if (hw_set_led(led, brightness) < 0) {
            return -1;
        }
        usleep(on_ms * 1000);
        
        // Turn off
        if (hw_set_led(led, 0) < 0) {
            return -1;
        }
        
        // Don't wait after last blink
        if (i < count - 1) {
            usleep(off_ms * 1000);
        }
    }

    return 0;
}

/* ── Non-blocking LED pulse (see hardware.h) ─────────────────────────────── */

void hw_led_pulse_start(LedPulse *p, LEDColor led, int flashes,
                        uint32_t half_period_ms, uint32_t now_ms) {
    if (!p) return;
    p->led            = led;
    p->flashes        = flashes;
    p->half_period_ms = half_period_ms;
    p->start_ms       = now_ms;
    p->phase          = -1;
    p->active         = (flashes > 0 && half_period_ms > 0);
    /* Light it on the frame it was started, so the flourish is visible even if
     * the caller exits before the next update. */
    hw_led_pulse_update(p, now_ms);
}

void hw_led_pulse_update(LedPulse *p, uint32_t now_ms) {
    if (!p || !p->active) return;

    /* Unsigned subtraction, so this stays correct across the ms counter's wrap. */
    uint32_t elapsed = now_ms - p->start_ms;
    /* Phase 0 = first on, 1 = first off, 2 = second on ... 2*flashes = done.
     * A runtime divisor compiles to a call to __aeabi_uidiv on Cortex-A8, which
     * is fine — what would not be is a hardware udiv instruction. */
    uint32_t phase = elapsed / p->half_period_ms;

    if (phase >= (uint32_t)(p->flashes * 2)) {
        p->active = false;
        hw_set_led(p->led, 0);
        return;
    }
    if ((int)phase == p->phase) return;   /* nothing changed this frame */

    p->phase = (int)phase;
    hw_set_led(p->led, (phase & 1u) ? 0 : 100);
}

bool hw_led_pulse_active(const LedPulse *p) {
    return p && p->active;
}

void hw_led_pulse_stop(LedPulse *p) {
    if (!p) return;
    p->active = false;
    p->phase  = -1;
    hw_set_led(p->led, 0);
}

/* ── Screen blanking ────────────────────────────────────────────────────────
 *
 * The idle clock lives here because hardware.c is the one file every process
 * links (the native apps, ScummVM, vnc_client).  The input paths call
 * hw_blank_note_activity() / hw_blank_keepalive(); the present path and both
 * poll paths call hw_blank_poll().  The decision itself is blank_decide.h. */

static bool      blank_enabled   = true;
static bool      blank_dark      = false;    /* the panel is dark because of us */
static bool      blank_started   = false;
static long long blank_last_in_ms = 0;
static long long blank_last_poll_ms = 0;
static long long blank_dark_since_ms = 0;   /* when the panel last went dark */
/* How long the panel had been dark when an input woke it; -1: no such wake
 * since hw_blank_take_wake() last asked (the idle lock, lock_decide.h). */
static long long lock_wake_dark_ms = -1;

/* A process that was not polling this long (the launcher, waiting on a game it
 * started) cannot say how long the panel has been idle: start the clock over. */
#define BLANK_POLL_GAP_MS 5000

static long long blank_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Quiet read of the backlight level; -1 when unreadable or absent. */
static int blank_raw_backlight(void) {
    if (!hw_backlight_present()) {
        return -1;
    }
    char buf[12];
    int fd = open(node_path(NODE_BACKLIGHT), O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    return atoi(buf);
}

/* A board with no backlight node (HDMI: a Pi) blanks the display through the
 * framebuffer instead: FB_BLANK_POWERDOWN, which the Pi firmware turns into
 * HDMI off with hdmi_blanking=1 in config.txt.  A short-lived fd of our own,
 * so no caller has to hand one in.  Never used where a backlight node exists
 * (rw20), so that path is unchanged.  False when the ioctl is refused. */
static bool  (*blank_hook)(void *, bool) = NULL;
static void   *blank_hook_arg = NULL;

void hw_blank_set_blank_hook(bool (*fn)(void *arg, bool dark), void *arg) {
    blank_hook = fn;
    blank_hook_arg = arg;
}

static bool blank_fb(bool dark) {
    if (blank_hook) {
        return blank_hook(blank_hook_arg, dark);
    }
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    int r = ioctl(fd, FBIOBLANK, dark ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK);
    close(fd);
    return r == 0;
}

/* The repaint after an HDMI unblank (hardware.h, hw_blank_set_wake_hook).  The
 * picture can be lost a moment after the unblank, not at it (inferred: the
 * monitor re-syncs out of standby), so the hook runs at the wake and then once
 * a second until WAKE_REPAINT_MS has passed, from hw_blank_poll. */
#define WAKE_REPAINT_MS 10000
static void    (*wake_hook)(void *) = NULL;
static void     *wake_hook_arg = NULL;
static long long wake_at_ms = -1;          /* -1: no repaint window open */
static long long wake_last_ms = 0;

void hw_blank_set_wake_hook(void (*fn)(void *arg), void *arg) {
    wake_hook = fn;
    wake_hook_arg = arg;
}

static void wake_repaint(long long now) {
    wake_last_ms = now;
    if (wake_hook) wake_hook(wake_hook_arg);
}

static long long blank_now_ms(void);

static void blank_wake_panel(void) {
    if (hw_backlight_present()) {
        hw_set_backlight(100);      /* scaled by the configured level */
    } else if (blank_fb(false) && blank_dark) {
        wake_at_ms = blank_now_ms();
        wake_repaint(wake_at_ms);
    }
    blank_dark = false;
}

/* A process starts with a lit panel: whatever blanked it before (a crashed app,
 * or the process that exited while we waited) is not this process's state.
 * Without a backlight the blank state cannot be read back, so unblank always. */
static void blank_resume(long long now) {
    blank_last_in_ms = now;
    if (!hw_backlight_present()) blank_fb(false);
    else if (blank_raw_backlight() == 0) blank_wake_panel();
    blank_dark = false;
}

static void blank_apply(BlankAction a) {
    if (a == BLANK_DO_BLANK) {
        if (!hw_backlight_present()) {
            if (blank_fb(true)) {                    /* refused: stay lit, owe no wake */
                blank_dark = true;
                blank_dark_since_ms = blank_now_ms();
            }
            return;
        }
        hw_set_backlight_raw(0);
        blank_dark = true;
        blank_dark_since_ms = blank_now_ms();
    } else if (a == BLANK_DO_WAKE || a == BLANK_WAKE_SWALLOW) {
        blank_wake_panel();
    }
}

void hw_blank_set_enabled(bool enabled) {
    blank_enabled = enabled;
    blank_apply(blank_decide(0, hw_blank_minutes, blank_dark, false, enabled));
    if (!enabled && blank_raw_backlight() == 0) blank_wake_panel();
}

void hw_blank_poll(void) {
    hw_load_config();
    long long now = blank_now_ms();
    if (!blank_started || now - blank_last_poll_ms > BLANK_POLL_GAP_MS) {
        blank_started = true;
        blank_resume(now);
    }
    blank_last_poll_ms = now;
    blank_apply(blank_decide(now - blank_last_in_ms, hw_blank_minutes,
                             blank_dark, false, blank_enabled));
    if (wake_at_ms >= 0) {
        if (blank_dark || now - wake_at_ms > WAKE_REPAINT_MS) wake_at_ms = -1;
        else if (now - wake_last_ms >= 1000) wake_repaint(now);
    }
}

bool hw_blank_note_activity(void) {
    hw_load_config();
    long long now = blank_now_ms();
    if (!blank_started) { blank_started = true; blank_resume(now); }
    blank_last_poll_ms = now;
    BlankAction a = blank_decide(0, hw_blank_minutes, blank_dark, true, blank_enabled);
    blank_last_in_ms = now;
    if (a == BLANK_WAKE_SWALLOW) lock_wake_dark_ms = now - blank_dark_since_ms;
    blank_apply(a);
    return a == BLANK_WAKE_SWALLOW;
}

bool hw_blank_wake_pending(void) { return lock_wake_dark_ms >= 0; }
long long hw_blank_peek_wake(void) { return lock_wake_dark_ms; }

long long hw_blank_take_wake(void) {
    long long d = lock_wake_dark_ms;
    lock_wake_dark_ms = -1;
    return d;
}

static unsigned input_epoch = 0;

unsigned hw_input_epoch(void) { return input_epoch; }
void hw_input_epoch_bump(void) { input_epoch++; }

void hw_blank_keepalive(void) {
    if (!blank_dark) blank_last_in_ms = blank_now_ms();
}
