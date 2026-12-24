/* ssh_page.c — control_panel's SSH page: who may log in over the network, and
 * what this unit is called there.
 *
 * Exposed only as cp_ssh_page (cp_page.h).  Four settings, read on entry and
 * after every change:
 *
 *   MODE        OFF / KEY ONLY / KEY+PASS.  A password mode never turns key
 *               login off (sys_ssh_set_mode() rewrites an active
 *               PubkeyAuthentication no to yes).  OFF is the marker file
 *               /etc/ssh/sshd_off plus a stopped sshd; the init script honours
 *               the marker at boot.  Leaving OFF removes the marker and starts
 *               sshd; KEY ONLY <-> KEY+PASS rewrites sshd_config and sends the
 *               listener SIGHUP, so open sessions survive.
 *   ROOT LOGIN  PermitRootLogin prohibit-password <-> yes.  Separate from MODE:
 *               a password only reaches root when both allow it.
 *   PASSWORD    root's and the default user's password state is shown ("ROOT SET, <USER> DEFAULT"), not edited here: the USERS button opens the Users
 *               page (through a confirmation: a page cannot be opened from input()).  The state comes from the open verb users-status.
 *   HOST NAME   typed on the keyboard, confirmed, then applied at once.
 *
 * Every write (sshd_config, the OFF marker, the service, the host name) is an admin verb of
 * the privileged helper, run through cp_priv(), which asks for the admin password.  The page
 * runs as the normal user, so it reads only what that user can: sshd_config and the marker
 * are world-readable, root's authorized_keys is not (key state is then "unknown" and the
 * lockout guard does not judge it).  Every change is confirmed and passes
 * sys_ssh_refuse_change() first (a key mode needs a key, a password mode or root login
 * yes needs a password).
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "sys_settings.h"
#include "../common/arca_user.h"
#include "../common/common.h"
#include "../common/keyboard.h"
#include "../common/priv_client.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SSHD_CONFIG      "/etc/ssh/sshd_config"
#define SSHD_OFF_MARKER  "/etc/ssh/sshd_off"
#define AUTH_KEYS        "/home/root/.ssh/authorized_keys"   /* root-only: unreadable to the user, see read_ssh() */
#define SSH_BUF          16384          /* a sshd_config is a few KB; a longer one is refused */
#define HOST_MAX         63
#define NET_REFRESH_MS   2000

/* ── State ──────────────────────────────────────────────────────────────── */

static SshMode      mode = SSH_MODE_UNKNOWN;     /* in force (OFF from the marker) */
static SshMode      cfg_mode = SSH_MODE_UNKNOWN; /* what sshd_config says */
static SshRootLogin root = SSH_ROOT_UNKNOWN;
static bool         has_pw;
static int          root_key, user_key;        /* 1 yes, 0 no: an authorized key for root / for the default user */
static bool         pw_known;                  /* false: users-status gave no answer */
static bool         def_pw;                    /* the default user still has the image default password */
static int          user_pw = -1;              /* the default user's password: 1 set, 0 locked, -1 unknown */
static char         uname[12];                 /* the default user's name, upper case, cut to fit the PASSWORD row */
static char         host[HOST_MAX + 1];
static char         ip[20];
static uint32_t     sampled_ms;

/* What the open confirmation will apply. */
static SshMode      pend_mode;
static SshRootLogin pend_root;
static bool         pend_is_root;       /* the change is the root login, not the mode */
static char         pend_host[HOST_MAX + 1];

/* What input() queued for run_fullscreen. */
static bool         host_queued;

/* Reads a whole file into buf (NUL-terminated); the length, or -1 if it cannot
 * be opened or does not fit (a cut file must never be rewritten). */
static int read_whole(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    bool more = fgetc(f) != EOF;
    fclose(f);
    if (more) return -1;
    buf[n] = '\0';
    return (int)n;
}

static void read_ssh(void) {
    static char cfg[SSH_BUF], keys[4096];
    char st[160] = "";
    bool ok = read_whole(SSHD_CONFIG, cfg, sizeof(cfg)) >= 0;
    cfg_mode = ok ? sys_ssh_mode(cfg) : SSH_MODE_UNKNOWN;
    root = ok ? sys_ssh_root_login(cfg) : SSH_ROOT_UNKNOWN;
    mode = sys_ssh_effective(cfg_mode, access(SSHD_OFF_MARKER, F_OK) == 0);
    /* root's key file sits under the root-only /home/root, so this user usually cannot read it (n < 0) */
    int n = read_whole(AUTH_KEYS, keys, sizeof(keys));
    int file_key = n >= 0 && sys_authkeys_plausible(keys) && sys_authkeys_safe(AUTH_KEYS, 0);
    /* root's password state: the open verb users-status (no hashes in its answer) */
    const char *const argv[] = { "users-status", NULL };
    bool pw_ok = priv_run(argv, NULL, 0, NULL, st, sizeof(st)) == 0;
    int pw = pw_ok ? sys_users_status_root(st) : -1;
    int hk = pw_ok ? sys_users_status_keys(st) : -1;
    def_pw = pw_ok && sys_users_status_defpw(st) == 1;
    user_pw = pw_ok ? sys_users_status_user(st) : -1;
    {
        struct passwd *pwd = getpwuid(getuid());
        const char *n = pwd ? pwd->pw_name : arca_user_name();
        size_t i = 0;
        for (; n[i] && i < sizeof uname - 1; i++) uname[i] = (n[i] >= 'a' && n[i] <= 'z') ? (char)(n[i] - 32) : n[i];
        uname[i] = '\0';
    }
    pw_known = pw >= 0;
    has_pw = pw == 1;
    /* root's file is unreadable to this user: only the helper's keys= field can say yes; the user's key is the helper's ukeys=; unknown counts as no key */
    root_key = sys_ssh_has_key(hk, file_key) ? 1 : 0;
    user_key = pw_ok && sys_users_status_ukeys(st) == 1 ? 1 : 0;
}

/* The first up, non-loopback, non-link-local IPv4 address (cp_page.h). */
bool cp_local_ipv4(char *out, size_t cap) {
    if (cap == 0) return false;
    out[0] = '\0';
    struct ifaddrs *ifa0;
    if (getifaddrs(&ifa0) != 0) return false;
    bool found = false;
    for (struct ifaddrs *a = ifa0; a && !found; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if ((a->ifa_flags & IFF_LOOPBACK) || !(a->ifa_flags & IFF_UP)) continue;
        struct in_addr ad = ((struct sockaddr_in *)a->ifa_addr)->sin_addr;
        if ((ntohl(ad.s_addr) >> 16) == 0xA9FE) continue;            /* 169.254/16 */
        found = inet_ntop(AF_INET, &ad, out, (socklen_t)cap) != NULL;
    }
    freeifaddrs(ifa0);
    if (!found) out[0] = '\0';
    return found;
}

static void read_net(void) {
    char hn[HOST_MAX + 1];
    if (gethostname(hn, sizeof(hn)) == 0) { hn[HOST_MAX] = '\0'; snprintf(host, sizeof(host), "%s", hn); }
    else snprintf(host, sizeof(host), "UNKNOWN");
    if (!cp_local_ipv4(ip, sizeof(ip))) snprintf(ip, sizeof(ip), "NO IPV4");
}

/* ── Layout ─────────────────────────────────────────────────────────────── */

#define SSH_HEADER_H   26
#define SSH_ROW_H      28           /* an info row without a button */
#define SSH_BAND_H     36           /* an info row with a button at its right */
#define SSH_BTN_H      34
#define SSH_MODE_BTN_H 40
#define SSH_GAP         6
#define SSH_BTN_W     104
#define SSH_VALUE_GAP   8
#define SSH_MODE_N      3

static const struct { SshMode mode; const char *label; } mode_choice[SSH_MODE_N] = {
    { SSH_MODE_OFF,      "OFF" },
    { SSH_MODE_KEY_ONLY, "KEY ONLY" },
    { SSH_MODE_PASSWORD, "KEY+PASS" },
};
#define NOTE_PW_ROOT  "PASSWORD NEEDS ROOT LOGIN: ALLOW, ELSE ONLY KEYS WORK"
#define NOTE_OFF      "SSH IS OFF, AND STAYS OFF AFTER A REBOOT"
#define NOTE_NO_PW    "ROOT HAS NO PASSWORD: SET ONE ON THE USERS PAGE"

static Button mode_btn[SSH_MODE_N], root_btn, host_btn, users_btn;
static int sec_ssh_y, mode_y, root_y, pw_y, sec_net_y, host_y, hostval_y, ip_y, note_y;
static int vx;                      /* the value column: past the widest label */

static const char *mode_name(SshMode m) {
    return m == SSH_MODE_OFF ? "OFF" : m == SSH_MODE_KEY_ONLY ? "KEY ONLY"
         : m == SSH_MODE_PASSWORD ? "KEY + PASSWORD" : "UNKNOWN";
}

static uint32_t mode_color(SshMode m) {
    return m == SSH_MODE_OFF ? COLOR_LABEL : m == SSH_MODE_KEY_ONLY ? COLOR_GREEN
         : m == SSH_MODE_PASSWORD ? COLOR_YELLOW : COLOR_ORANGE;
}

static const char *root_name(SshRootLogin r) {
    return r == SSH_ROOT_KEY ? "KEY ONLY" : r == SSH_ROOT_PASSWORD ? "PASSWORD" : "UNKNOWN";
}

/* The buttons that show state: the chosen mode green, the others grey; each of
 * ROOT LOGIN and PASSWORD offers what a tap does. */
static void refresh_buttons(void) {
    for (int i = 0; i < SSH_MODE_N; i++)
        button_set_colors(&mode_btn[i], mode_choice[i].mode == mode ? RGB(0, 130, 70) : RGB(80, 80, 80),
                          COLOR_WHITE, BTN_COLOR_HIGHLIGHT);
    button_set_text(&root_btn, root == SSH_ROOT_PASSWORD ? "KEY ONLY" : "ALLOW");
}

static void ssh_page_load(const Config *cfg) {
    (void)cfg;
    read_ssh();
    read_net();
}

static void ssh_page_enter(void) {
    read_ssh();
    read_net();
    refresh_buttons();
    sampled_ms = get_time_ms();
}

static void ssh_page_layout(void) {
    int y = CONTENT_Y + CONTENT_TOP_GAP;
    vx = CONTENT_LEFT + 10 + text_measure_width("ROOT LOGIN:", 2) + SSH_VALUE_GAP;

    sec_ssh_y = y;  y += SSH_HEADER_H;
    mode_y = y;     y += SSH_ROW_H;
    int bw = (CONTENT_WIDTH - (SSH_MODE_N - 1) * SSH_GAP) / SSH_MODE_N;
    for (int i = 0; i < SSH_MODE_N; i++)
        button_init_full(&mode_btn[i], CONTENT_LEFT + i * (bw + SSH_GAP), y, bw, SSH_MODE_BTN_H,
                         mode_choice[i].label, RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    y += SSH_MODE_BTN_H + SSH_GAP;
    root_y = y;
    button_init_full(&root_btn, CONTENT_RIGHT - SSH_BTN_W, y, SSH_BTN_W, SSH_BTN_H, "ALLOW",
                     RGB(0, 110, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    y += SSH_BAND_H;
    pw_y = y;
    button_init_full(&users_btn, CONTENT_RIGHT - SSH_BTN_W, y, SSH_BTN_W, SSH_BTN_H, "USERS",
                     RGB(0, 90, 160), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    y += SSH_BAND_H;
    note_y = y;     y += 8 + SSH_GAP;               /* one scale-1 line */
    y += SSH_GAP;
    sec_net_y = y;  y += SSH_HEADER_H;
    host_y = y;
    button_init_full(&host_btn, CONTENT_RIGHT - SSH_BTN_W, y, SSH_BTN_W, SSH_BTN_H, "RENAME",
                     RGB(0, 110, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    y += SSH_BAND_H;
    hostval_y = y;  y += SSH_ROW_H;                 /* the name on its own line: it can be 63 long */
    ip_y = y;       y += SSH_ROW_H;
    refresh_buttons();

    /* ⚠️ THE RECEIPT, in the settings stack's shape.  Everything hangs off
     * CONTENT_Y, which comes from a per-unit touch inset, so a button pushed past
     * the touchable rect looks fine in a screenshot and is dead to a finger.  The
     * bottom is the IP row; the right edge is the widest of the buttons and the
     * values and notes, each measured at its widest string as drawn.  A value
     * that would run under its button is a clash; the host name is cut by
     * fit_value() at CONTENT_RIGHT, and the receipt counts it. */
    {
        char cut[160];
        int bottom = y - CONTENT_Y;
        int right = root_btn.x + root_btn.width;
        const char *clash = NULL;
        int w = vx + text_measure_width("KEY + PASSWORD", 2);
        if (w > right) right = w;
        w = vx + text_measure_width("PASSWORD", 2);
        if (w + 8 > root_btn.x) clash = "ROOT LOGIN VALUE";
        w = CONTENT_LEFT + 10 + text_measure_width("PASSWORD:", 2) + SSH_VALUE_GAP;   /* the info row: its label must end before the value column */
        if (w > vx) clash = "PASSWORD LABEL";
        { char worst[64]; snprintf(worst, sizeof worst, "ROOT NOT SET, %.11s NOT SET", "WWWWWWWWWWW");   /* the longest line, the longest name */
          w = vx + text_measure_width(worst, 2);
          if (w + 8 > users_btn.x) clash = "PASSWORD VALUE"; }
        if (text_measure_width("USERS", 2) + 8 > users_btn.width) clash = "USERS BUTTON";
        w = vx + text_measure_width("UNKNOWN", 2);
        if (w > right) right = w;
        w = vx + text_measure_width("NOT SET", 2);
        if (w > right) right = w;
        w = CONTENT_LEFT + 10 + text_measure_width("HOST NAME:", 2);
        if (w + 8 > host_btn.x) clash = "HOST LABEL";
        w = vx + text_measure_width("255.255.255.255", 2);
        if (w > right) right = w;
        w = CONTENT_LEFT + text_measure_width(NOTE_PW_ROOT, 1);
        if (w > right) right = w;
        w = CONTENT_LEFT + text_measure_width(NOTE_NO_PW, 1);
        if (w > right) right = w;
        w = CONTENT_LEFT + text_measure_width(NOTE_OFF, 1);
        if (w > right) right = w;
        for (int i = 0; i < SSH_MODE_N; i++)
            if (text_measure_width(mode_choice[i].label, 2) + 8 > mode_btn[i].width) clash = "MODE BUTTON";
        if (text_measure_width("RENAME", 2) + 8 > host_btn.width) clash = "RENAME BUTTON";
        int clipped = fit_value(host, CONTENT_LEFT + 10, 2, cut, sizeof(cut)) ? 1 : 0;
        w = CONTENT_LEFT + 10 + text_measure_width(cut, 2);
        if (w > right) right = w;
        const char *verdict = bottom > CONTENT_H     ? "⚠ PAST CONTENT BOTTOM"
                            : right  > CONTENT_RIGHT ? "⚠ PAST CONTENT RIGHT"
                            : clash                  ? "⚠ OVERLAPS A BUTTON"
                            : "fits";
        printf("control_panel: ssh stack %s — bottom +%d of CONTENT_H %d, "
               "right %d of CONTENT_RIGHT %d, %d host name cut%s%s (safe %dx%d, %s)\n",
               verdict, bottom, CONTENT_H, right, CONTENT_RIGHT, clipped,
               clash ? ", clash " : "", clash ? clash : "",
               SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
               CONTENT_WIDTH < 600 ? "portrait" : "landscape");
    }
}

/* ── Draw ───────────────────────────────────────────────────────────────── */

static void ssh_page_draw(Framebuffer *fb) {
    char cut[160];
    draw_section_header(fb, sec_ssh_y, "SSH ACCESS");
    draw_info_row_at(fb, mode_y, "MODE:", mode_name(mode), mode_color(mode), vx);
    for (int i = 0; i < SSH_MODE_N; i++) button_draw(fb, &mode_btn[i]);

    draw_info_row_at(fb, root_y + 4, "ROOT LOGIN:", root_name(root),
                     root == SSH_ROOT_PASSWORD ? COLOR_YELLOW : root == SSH_ROOT_KEY ? COLOR_GREEN : COLOR_ORANGE, vx);
    button_draw(fb, &root_btn);
    {
        char pwt[64];
        sys_ssh_pw_text(pwt, sizeof pwt, pw_known ? (has_pw ? 1 : 0) : -1, user_pw, def_pw ? 1 : (pw_known ? 0 : -1), uname);
        draw_info_row_at(fb, pw_y + 4, "PASSWORD:", pwt,
                         !pw_known ? COLOR_ORANGE : def_pw ? COLOR_YELLOW : has_pw ? COLOR_GREEN : COLOR_LABEL, vx);
        button_draw(fb, &users_btn);
    }
    if (mode == SSH_MODE_OFF)
        fb_draw_text(fb, CONTENT_LEFT, note_y, NOTE_OFF, COLOR_LABEL, 1);
    else if (mode == SSH_MODE_PASSWORD && root != SSH_ROOT_PASSWORD)
        fb_draw_text(fb, CONTENT_LEFT, note_y, NOTE_PW_ROOT, COLOR_YELLOW, 1);
    else if (pw_known && !has_pw)
        fb_draw_text(fb, CONTENT_LEFT, note_y, NOTE_NO_PW, COLOR_YELLOW, 1);
    else {
        char kl[64];
        snprintf(kl, sizeof kl, "KEYS: ROOT %s, USER %s", root_key ? "YES" : "NO", user_key ? "YES" : "NO");
        fb_draw_text(fb, CONTENT_LEFT, note_y, kl, COLOR_LABEL, 1);
    }

    draw_section_header(fb, sec_net_y, "THIS UNIT");
    fb_draw_text(fb, CONTENT_LEFT + 10, host_y + 8, "HOST NAME:", COLOR_LABEL, 2);
    button_draw(fb, &host_btn);
    fit_value(host, CONTENT_LEFT + 10, 2, cut, sizeof(cut));
    fb_draw_text(fb, CONTENT_LEFT + 10, hostval_y, cut, COLOR_WHITE, 2);
    draw_info_row_at(fb, ip_y, "IP:", ip, strcmp(ip, "NO IPV4") ? COLOR_WHITE : COLOR_ORANGE, vx);
}

/* ── Applying ───────────────────────────────────────────────────────────── */

/* Applies pend_mode and pend_root through the privileged helper (admin verb: cp_priv asks for the
 * password).  pend_mode UNKNOWN means "leave the mode alone" (a root-login change).  The helper
 * rewrites sshd_config, checks it with sshd -t and starts, reloads or stops the service. */
static void apply_ssh(Config *cfg) {
    (void)cfg;
    const char *mw, *rw;
    sys_ssh_apply_words(pend_mode, pend_root, &mw, &rw);
    const char *argv[] = { "ssh-apply", mw, rw, NULL };
    bool ok = cp_priv(argv, NULL, 0, NULL, 0);
    read_ssh();
    refresh_buttons();
    if (!ok) return;            /* cp_priv posted the reason */
    cp_status(pend_is_root ? (pend_root == SSH_ROOT_PASSWORD ? "ROOT LOGIN: PASSWORD ALLOWED" : "ROOT LOGIN: KEY ONLY")
              : pend_mode == SSH_MODE_OFF ? "SSH OFF"
              : pend_mode == SSH_MODE_KEY_ONLY ? "SSH: KEY ONLY" : "SSH: KEY + PASSWORD", true);
}

static void apply_host(Config *cfg) {
    (void)cfg;
    const char *argv[] = { "hostname-set", pend_host, NULL };
    if (!cp_priv(argv, NULL, 0, NULL, 0)) return;
    read_net();
    char msg[64];
    snprintf(msg, sizeof(msg), "HOST NAME SET: %.40s", host);
    cp_status(msg, true);
}

/* ── Input ──────────────────────────────────────────────────────────────── */

/* The key state the KEY ONLY rule counts when root login is `r`: root's key only if root may log in, or the user's. */
static bool key_ok(SshRootLogin r) { return sys_ssh_keyonly_allowed(r == SSH_ROOT_PASSWORD, root_key, user_key) != 0; }

/* A refusal for a missing key says which key: root's, the user's, or either. */
static const char *key_refusal(const char *why, SshRootLogin r) {
    if (why && (!strcmp(why, SYS_SSH_WHY_NOKEY) || !strcmp(why, SYS_SSH_WHY_NOKEY_PW))) {
        const char *w = sys_ssh_keyonly_missing(r == SSH_ROOT_PASSWORD, root_key, user_key);
        if (w) return w;
    }
    return why;
}

/* Opens the Users page, where both passwords are set; BACK from it returns here (cp_goto_page). */
static void goto_users(Config *cfg) { (void)cfg; cp_goto_page(&cp_users_page); }

/* The USERS button and the refusal of KEY+PASS while the default user has the image password: a page cannot be
 * opened from input(), so both go through a confirmation whose OK does it. */
static void ask_users(bool refused) {
    char msg[96];
    if (refused) snprintf(msg, sizeof msg, "CHANGE THE %s PASSWORD FIRST\nOPEN THE USERS PAGE?", uname);
    else         snprintf(msg, sizeof msg, "ROOT AND %s PASSWORDS\nARE SET ON THE USERS PAGE", uname);
    cp_confirm(refused ? "DEFAULT PASSWORD" : "PASSWORDS", msg, "USERS PAGE", goto_users);
}

static void ask_mode(SshMode target) {
    read_ssh();     /* a key or password can arrive over SSH while the page is open */
    if (target == mode) { cp_status("ALREADY SET", true); return; }
    /* a root login sshd refuses outright (PermitRootLogin no) is judged as key only */
    SshRootLogin r = root == SSH_ROOT_UNKNOWN ? SSH_ROOT_KEY : root;
    if (target == SSH_MODE_PASSWORD && def_pw) { ask_users(true); return; }   /* refused, and the dialog says where to fix it */
    const char *why = target == SSH_MODE_OFF ? NULL
                    : key_refusal(sys_ssh_refuse_change_k(mode, r, target, r, key_ok(r), key_ok(r), has_pw), r);
    if (why) {
        char msg[64];
        snprintf(msg, sizeof(msg), "REFUSED: %s", why);
        cp_status(msg, false);
        return;
    }
    pend_mode = target;
    pend_root = SSH_ROOT_UNKNOWN;       /* the file's root login is left as it is */
    pend_is_root = false;
    if (target == SSH_MODE_OFF)
        cp_confirm("SSH OFF", "SSHD STOPS NOW AND STAYS OFF\nOPEN SESSIONS ARE KEPT", "TURN OFF", apply_ssh);
    else if (target == SSH_MODE_KEY_ONLY)
        cp_confirm("SSH KEY ONLY", "PASSWORD LOGINS ARE REFUSED\nOPEN SESSIONS ARE KEPT", "APPLY", apply_ssh);
    else
        cp_confirm("SSH KEY + PASSWORD", "KEY LOGIN STAYS ON\nOPEN SESSIONS ARE KEPT", "ALLOW", apply_ssh);
}

static void ask_root(void) {
    read_ssh();
    SshRootLogin target = root == SSH_ROOT_PASSWORD ? SSH_ROOT_KEY : SSH_ROOT_PASSWORD;
    /* judged against the mode in force; OFF or an unreadable mode only has the
     * root-login rule to meet, the mode's own is met when it is chosen */
    SshMode m = (mode == SSH_MODE_UNKNOWN) ? SSH_MODE_OFF : mode;
    SshRootLogin r = root == SSH_ROOT_UNKNOWN ? SSH_ROOT_KEY : root;
    const char *why = key_refusal(sys_ssh_refuse_change_k(mode, r, m, target, key_ok(r), key_ok(target), has_pw), target);
    if (why) {
        char msg[64];
        snprintf(msg, sizeof(msg), "REFUSED: %s", why);
        cp_status(msg, false);
        return;
    }
    pend_mode = SSH_MODE_UNKNOWN;       /* the mode and the service are left alone */
    pend_root = target;
    pend_is_root = true;
    if (target == SSH_ROOT_PASSWORD)
        cp_confirm("ALLOW ROOT PASSWORD", "ROOT MAY LOG IN BY PASSWORD\nIF THE MODE ALLOWS IT", "ALLOW", apply_ssh);
    else
        cp_confirm("ROOT LOGIN KEY ONLY", "ROOT NEEDS A KEY TO LOG IN", "APPLY", apply_ssh);
}

/* The key state is "unknown" when this user cannot read root's key file: the guard then lets the
 * change through (judging unknown as present) and the helper and sshd decide. */
static CpPageResult ssh_page_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    for (int i = 0; i < SSH_MODE_N; i++)
        if (button_update(&mode_btn[i], tx, ty, touching, now)) {
            ask_mode(mode_choice[i].mode);
            return CP_PAGE_REDRAW;
        }
    if (button_update(&root_btn, tx, ty, touching, now)) {
        ask_root();
        return CP_PAGE_REDRAW;
    }
    if (button_update(&users_btn, tx, ty, touching, now)) {
        ask_users(false);
        return CP_PAGE_REDRAW;
    }
    if (button_update(&host_btn, tx, ty, touching, now)) {
        host_queued = true;
        return CP_PAGE_FULLSCREEN;
    }
    if (now - sampled_ms >= NET_REFRESH_MS) {
        sampled_ms = now;
        char old_ip[sizeof(ip)], old_host[sizeof(host)];
        memcpy(old_ip, ip, sizeof(ip));
        memcpy(old_host, host, sizeof(host));
        read_net();
        if (memcmp(old_ip, ip, sizeof(ip)) != 0 || memcmp(old_host, host, sizeof(host)) != 0)
            return CP_PAGE_REDRAW;
    }
    return CP_PAGE_IDLE;
}

/* ── Full-screen: the keyboard ──────────────────────────────────────────── */

static void run_host(Framebuffer *fb, TouchInput *touch) {
    char name[HOST_MAX + 1];
    snprintf(name, sizeof(name), "%s", host);
    if (keyboard_enter(fb, touch, cp_gamepad(), "HOST NAME", name, HOST_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return;
    for (char *c = name; *c; c++) *c = (char)tolower((unsigned char)*c);
    if (strcmp(name, host) == 0) { cp_status("HOST NAME UNCHANGED", false); return; }
    if (!sys_hostname_valid(name)) {
        cp_status("INVALID: LETTERS, DIGITS, - ; NO DOTS", false);
        return;
    }
    snprintf(pend_host, sizeof(pend_host), "%s", name);
    char msg[96];
    snprintf(msg, sizeof(msg), "%.30s\nTHE NETWORK NAME CHANGES AT ONCE", name);
    cp_confirm("RENAME THIS UNIT", msg, "RENAME", apply_host);
}

static void ssh_page_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    if (host_queued) { host_queued = false; run_host(fb, touch); }
}

/* Keyboard focus: every control, in reading order. */
static int ssh_page_focusables(UiRect *out, int max) {
    int n = 0;
    for (int i = 0; i < SSH_MODE_N; i++) n = focus_add_button(out, n, max, &mode_btn[i]);
    n = focus_add_button(out, n, max, &root_btn);
    n = focus_add_button(out, n, max, &users_btn);
    return focus_add_button(out, n, max, &host_btn);
}

const CpPage cp_ssh_page = {
    .name           = "SSH",
    .icon           = "cp_ssh",
    .load           = ssh_page_load,
    .layout         = ssh_page_layout,
    .enter          = ssh_page_enter,
    .draw           = ssh_page_draw,
    .input          = ssh_page_input,
    .run_fullscreen = ssh_page_run_fullscreen,
    .focusables     = ssh_page_focusables,
};
