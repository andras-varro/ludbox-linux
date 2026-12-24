/* mirror_page.c — control_panel's Screen Mirror page: the on/off switch of the screen
 * mirror, the REMOTE CONTROL switch, the address to open in a browser, and whether a
 * password is set, with SET/CHANGE to type one.
 *
 * The switch is the config key screen_mirror=on|off, which /etc/init.d/screen-mirror
 * reads at boot; the page starts and stops the service by running that script,
 * so no start logic lives here.  REMOTE CONTROL is screen_mirror_control=on|off; a change
 * restarts the service.  The password is the first line of MIRROR_PW_FILE (root-only; its state comes from the helper), which the page
 * writes from the masked keyboard and never reads back for display; the mirror cannot be
 * switched on without one.  Pure text rules are mirror_logic.c.
 * Exposed as cp_mirror_page.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "cp_exec.h"
#include "mirror_logic.h"
#include "sys_settings.h"
#include "../common/priv_client.h"
#include "../common/common.h"
#include "../common/keyboard.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MIRROR_INIT     "/etc/init.d/screen-mirror"
#define MIRROR_PW_FILE  "/opt/screen_mirror/password"
#define MIRROR_REFRESH_MS 2000

#define BTN_H     34
#define BTN_W     104
#define VALUE_GAP 8
#define TRACK_W   60
#define TRACK_H   28

enum { PEND_NONE, PEND_START, PEND_STOP, PEND_CONTROL };

static bool          mirror_on;
static bool          ctl_on;
static int           pending;
static bool          dirty;
static bool          have_addr;
static char          addr[48];
static MirrorPwState pw_state;
static uint32_t      sampled_ms;

static ToggleSwitch  sw_tg, ctl_tg;
static Button        pw_btn;
static bool          pw_queued;
static int           note_y, addr_y, pw_y, vx;

static int run_init(const char *verb) {
    if (strcmp(verb, "status") == 0) {          /* read-only: the init script runs as the user */
        char *const sargv[] = { MIRROR_INIT, (char *)verb, NULL };
        return cp_exec(sargv, NULL, NULL, 0, NULL, 0);
    }
    const char *word = strcmp(verb, "start") == 0 ? "on" : strcmp(verb, "stop") == 0 ? "off" : "restart";
    const char *const argv[] = { "mirror-enable", word, NULL };
    return cp_priv(argv, NULL, 0, NULL, 0) ? 0 : 1;
}

static void read_address(void) {
    char ip[20];
    cp_local_ipv4(ip, sizeof ip);
    have_addr = mirror_address(ip, addr, sizeof addr) != 0;
}

static void wipe(void *p, size_t n) {
    volatile unsigned char *v = p;
    while (n--) {
        *v++ = 0;
    }
}

/* The state of the password file only; the text never leaves this function.  The file is root-only, so the helper's
 * users-status says its state (mirror=set|none|bad); an older helper has no such field, and then the page reads the
 * file itself, which only works while the file is readable to this user. */
static void read_password(void) {
    char st[160] = "";
    const char *const sargv[] = { "users-status", NULL };
    int m = priv_run(sargv, NULL, 0, NULL, st, sizeof st) == 0 ? sys_users_status_mirror(st) : -1;
    if (m >= 0) {
        pw_state = m == 1 ? MIRROR_PW_OK : m == 0 ? MIRROR_PW_ABSENT : MIRROR_PW_UNREADABLE;
        return;
    }
    char buf[64] = "", pw[MIRROR_PW_MAX + 1];
    FILE *f = fopen(MIRROR_PW_FILE, "r");
    if (!f) {
        pw_state = errno == ENOENT ? MIRROR_PW_ABSENT : MIRROR_PW_UNREADABLE;
        return;
    }
    if (!fgets(buf, sizeof buf, f)) {
        buf[0] = '\0';
    }
    fclose(f);
    pw_state = mirror_pw_parse(buf, pw, sizeof pw) == 0 ? MIRROR_PW_OK : MIRROR_PW_UNREADABLE;
    wipe(buf, sizeof buf);
    wipe(pw, sizeof pw);
}

static void mirror_load(const Config *cfg) {
    mirror_on = !strcmp(config_get(cfg, "screen_mirror", "off"), "on");
    ctl_on = !strcmp(config_get(cfg, "screen_mirror_control", "off"), "on");
}

static void mirror_enter(void) {
    pending = PEND_NONE;
    read_address();
    read_password();
    sampled_ms = get_time_ms();
    dirty = true;
}

static void mirror_layout(void) {
    int top_y = CONTENT_Y + 8;
    toggle_init(&sw_tg, CONTENT_LEFT + 5, top_y + 2, TRACK_W, TRACK_H, "SCREEN MIRROR", false);
    toggle_init(&ctl_tg, CONTENT_LEFT + 5, top_y + 40, TRACK_W, TRACK_H, "REMOTE CONTROL", false);
    note_y = top_y + 82;
    addr_y = note_y + 30;
    pw_y   = addr_y + 68;
    vx = CONTENT_LEFT + 10 + text_measure_width("PASSWORD:", 2) + VALUE_GAP;
    button_init_full(&pw_btn, CONTENT_RIGHT - BTN_W, pw_y, BTN_W, BTN_H, "SET",
                     RGB(0, 110, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);

    /* ⚠️ THE RECEIPT: everything hangs off CONTENT_Y, which comes from a per-unit
     * touch inset; the widest values are the toggle row and a full address. */
    int bottom = pw_y + BTN_H - CONTENT_Y;
    int right = CONTENT_LEFT + 10 + text_measure_width("HTTP://255.255.255.255:5800", 2);
    UiRect trs[2] = { toggle_hit_rect(&sw_tg), toggle_hit_rect(&ctl_tg) };
    for (int i = 0; i < 2; i++) {
        if (trs[i].x + trs[i].w > right) {
            right = trs[i].x + trs[i].w;
        }
    }
    const char *verdict = bottom > CONTENT_H     ? "⚠ PAST CONTENT BOTTOM"
                        : right > CONTENT_RIGHT  ? "⚠ PAST CONTENT RIGHT"
                        : "fits";
    printf("control_panel: screen mirror stack %s — bottom +%d of CONTENT_H %d, right %d of "
           "CONTENT_RIGHT %d (safe %dx%d, %s)\n",
           verdict, bottom, CONTENT_H, right, CONTENT_RIGHT, SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
           CONTENT_WIDTH < 600 ? "portrait" : "landscape");
}

static void sync_widgets(void) {
    sw_tg.state    = mirror_on;
    sw_tg.disabled = pending != PEND_NONE || (!mirror_on && pw_state != MIRROR_PW_OK);
    ctl_tg.state    = ctl_on;
    ctl_tg.disabled = !mirror_on || pending != PEND_NONE;
    pw_btn.disabled = pending != PEND_NONE;
    button_set_text(&pw_btn, pw_state == MIRROR_PW_ABSENT ? "SET" : "CHANGE");
}

static void mirror_draw(Framebuffer *fb) {
    char cut[96];
    dirty = false;
    sync_widgets();
    toggle_draw(fb, &sw_tg);
    toggle_draw(fb, &ctl_tg);
    fb_draw_text(fb, CONTENT_LEFT + 5, note_y, mirror_note(mirror_on, ctl_on, pw_state), COLOR_LABEL, 1);

    fb_draw_text(fb, CONTENT_LEFT + 10, addr_y, "ADDRESS:", COLOR_LABEL, 2);
    fit_value(addr, CONTENT_LEFT + 10, 2, cut, sizeof cut);
    fb_draw_text(fb, CONTENT_LEFT + 10, addr_y + 26, cut,
                 !have_addr ? COLOR_ORANGE : mirror_on ? COLOR_WHITE : COLOR_LABEL, 2);

    draw_info_row_at(fb, pw_y + 4, "PASSWORD:", mirror_pw_word(pw_state),
                     pw_state == MIRROR_PW_OK ? COLOR_GREEN
                     : pw_state == MIRROR_PW_UNREADABLE ? COLOR_ORANGE : COLOR_LABEL, vx);
    button_draw(fb, &pw_btn);
}

/* The real state after a failed start, stop or restart. */
static bool service_running(void) {
    return run_init("status") == 0;
}

/* Writes the key; false (the reason is on the status line) when it did not land, and the caller must not act on it. */
static bool persist_key(Config *cfg, const char *key, bool on) {
    config_set(cfg, key, on ? "on" : "off");
    return cp_config_save(cfg);
}

/* A toggle whose key could not be saved goes back to what the file says; the status line keeps the reason. */
static CpPageResult mirror_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    if (pending != PEND_NONE) {               /* the status line was painted: do the slow part */
        int what = pending;
        pending = PEND_NONE;
        if (what == PEND_CONTROL) {
            bool want = ctl_on;
            if (!persist_key(cfg, "screen_mirror_control", want)) {
                ctl_on = !want;
                config_set(cfg, "screen_mirror_control", ctl_on ? "on" : "off");
            } else if (run_init("restart") != 0) {
                cp_status("REMOTE CONTROL FAILED", false);
                ctl_on = false;
                persist_key(cfg, "screen_mirror_control", false);
                run_init("restart");
                mirror_on = service_running();
            }
        } else {
            bool on = what == PEND_START;
            if (!persist_key(cfg, "screen_mirror", on)) {
                mirror_on = !on;
                config_set(cfg, "screen_mirror", mirror_on ? "on" : "off");
            } else if (run_init(on ? "start" : "stop") != 0) {
                cp_status("SCREEN MIRROR FAILED", false);
                mirror_on = service_running();
                persist_key(cfg, "screen_mirror", mirror_on);
            }
        }
        read_password();
        return CP_PAGE_REDRAW;
    }

    if (now - sampled_ms >= MIRROR_REFRESH_MS) {
        sampled_ms = now;
        char old[sizeof addr];
        memcpy(old, addr, sizeof old);
        read_address();
        if (memcmp(old, addr, sizeof old) != 0) {
            dirty = true;
        }
    }

    sync_widgets();
    if (toggle_check_press(&sw_tg, tx, ty, touching, now)) {
        pending = sw_tg.state ? PEND_START : PEND_STOP;
        mirror_on = sw_tg.state;
        cp_status(sw_tg.state ? "STARTING SCREEN MIRROR..." : "STOPPING SCREEN MIRROR...", true);
        return CP_PAGE_REDRAW;
    }
    if (toggle_check_press(&ctl_tg, tx, ty, touching, now)) {
        pending = PEND_CONTROL;
        ctl_on = ctl_tg.state;
        cp_status("RESTARTING SCREEN MIRROR...", true);
        return CP_PAGE_REDRAW;
    }
    if (button_update(&pw_btn, tx, ty, touching, now)) {
        pw_queued = true;
        return CP_PAGE_FULLSCREEN;
    }
    return dirty ? CP_PAGE_REDRAW : CP_PAGE_IDLE;
}

/* The helper writes the file (root-owned dir); the password travels on stdin, never argv. */
static bool write_password(const char *pw) {
    const char *const argv[] = { "mirror-password", NULL };
    return cp_priv(argv, pw, strlen(pw), NULL, 0);
}

static void run_password(Framebuffer *fb, TouchInput *touch) {
    char a[MIRROR_PW_MAX + 1] = "", b[MIRROR_PW_MAX + 1] = "", chk[MIRROR_PW_MAX + 1] = "";
    if (keyboard_enter_masked(fb, touch, cp_gamepad(), "SCREEN MIRROR PASSWORD, UP TO 8", a,
                              MIRROR_PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) {
        goto done;
    }
    if (keyboard_enter_masked(fb, touch, cp_gamepad(), "TYPE IT AGAIN, UP TO 8", b,
                              MIRROR_PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) {
        goto done;
    }
    if (strcmp(a, b) != 0) {
        cp_status("PASSWORDS DIFFER, NOT CHANGED", false);
        goto done;
    }
    if (mirror_pw_parse(a, chk, sizeof chk) != 0 || strcmp(chk, a) != 0) {
        cp_status("PASSWORD: 1 TO 8 CHARACTERS, NO SPACES", false);
        goto done;
    }
    if (!write_password(a)) {
        cp_status("PASSWORD NOT SAVED (NEEDS ROOT)", false);
    } else if (run_init("status") == 0 && run_init("restart") != 0) {
        cp_status("PASSWORD SET, RESTART FAILED", false);
    } else {
        cp_status("MIRROR PASSWORD SET", true);
    }
    mirror_on = service_running();
    read_password();
    dirty = true;
done:
    wipe(a, sizeof a);
    wipe(b, sizeof b);
    wipe(chk, sizeof chk);
}

static void mirror_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    if (pw_queued) {
        pw_queued = false;
        run_password(fb, touch);
    }
}

static void mirror_reset_defaults(Config *cfg) {
    (void)cfg;                                /* config_clear() has dropped the key */
    if (mirror_on) {
        run_init("stop");
    }
    mirror_on = false;
    ctl_on = false;
}

static bool mirror_busy(void) {
    return pending != PEND_NONE;
}

static int mirror_focusables(UiRect *out, int max) {
    int n = focus_add_toggle(out, 0, max, &sw_tg);
    n = focus_add_toggle(out, n, max, &ctl_tg);
    return focus_add_button(out, n, max, &pw_btn);
}

const CpPage cp_mirror_page = {
    .name   = "Screen Mirror",
    .icon   = "cp_mirror",
    .load   = mirror_load,
    .layout = mirror_layout,
    .enter  = mirror_enter,
    .draw   = mirror_draw,
    .input  = mirror_input,
    .reset_defaults = mirror_reset_defaults,
    .run_fullscreen = mirror_run_fullscreen,
    .busy   = mirror_busy,
    .focusables = mirror_focusables,
};
