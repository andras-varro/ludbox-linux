/*
 * arca_rescue - the rescue screen.  The respawn loop (root) starts it, instead of any app a user could
 * have changed, when the launcher keeps failing or no default app is set.  It is a fixed root
 * binary and it never executes a manifest or a path a user wrote: its only inputs are root-owned
 * (/var/log/arca/respawn.log, /etc/shadow, /etc/arca/admin-mode).  The one action on user data, the
 * launcher-settings reset, forks and drops to the user before it opens any path (rescue_core.c).
 *
 * Actions: show why, retry, reset launcher settings, roll back the last update, enable SSH
 * (admin: the root password on the on-screen keyboard, or /etc/arca/admin-mode present), reboot, power off.
 * Exit codes are the contract with the respawn loop: rescue_core.h.
 *
 *   arca_rescue [--fb <dev>] [--touch <dev>] [--log <file>]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/hardware.h"
#include "../common/common.h"
#include "../common/gamepad.h"
#include "../common/keyboard.h"
#include "../common/product.h"
#include "../common/arca_user.h"
#include "rescue_core.h"

#define LOG_PATH     "/var/log/arca/respawn.log"
#define SHADOW_PATH  "/etc/shadow"
#define ADMIN_MODE   "/etc/arca/admin-mode"
#define SSHD_OFF     "/etc/ssh/sshd_off"
#define UPDATE_BIN   "/usr/sbin/arca-update"
#define SSHD_INIT    "/etc/init.d/sshd"

typedef struct { Framebuffer fb; TouchInput touch; GamepadManager gp; } Dev;
static Dev g_dev;
static InputState g_in;
static TouchState g_ts;
static const char *g_fb_dev = "/dev/fb0", *g_touch_dev = "/dev/input/touchscreen0", *g_log = LOG_PATH;
static char g_msg[96] = "";
static int g_bad_pw;
static volatile sig_atomic_t g_running = 1;
static void on_signal(int s) { (void)s; g_running = 0; }

static const char *const LABEL[RESCUE_ACTION_COUNT] = {
    "SHOW WHY", "TRY AGAIN", "RESET LAUNCHER SETTINGS", "ROLL BACK LAST UPDATE",
    "TURN ON SSH", "REBOOT", "POWER OFF"
};

/* ---- root-side helpers ---- */

/* Runs a fixed program with a fixed environment and no shell; returns its exit status or -1. */
static int run_fixed(const char *path, const char *arg)
{
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        char *const envp[] = { "PATH=/sbin:/usr/sbin:/bin:/usr/bin", NULL };
        char *const argv[] = { (char *)path, (char *)arg, NULL };
        execve(path, argv, envp);
        _exit(127);
    }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* A root-owned regular file or nothing: the log and shadow are read only if root owns them. */
static int read_root_file(const char *path, char *buf, size_t cap, size_t tail)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & S_IWOTH)) { close(fd); return -1; }
    if (tail && st.st_size > (off_t)tail) lseek(fd, st.st_size - (off_t)tail, SEEK_SET);
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = '\0';
    return (int)n;
}

static int real_drop(const struct passwd *pw)
{
    if (initgroups(pw->pw_name, pw->pw_gid) != 0) return -1;
    if (setgid(pw->pw_gid) != 0 || setuid(pw->pw_uid) != 0) return -1;
    /* Root must not be regainable, and the ids must be the user's. */
    if (getuid() != pw->pw_uid || geteuid() != pw->pw_uid || getgid() != pw->pw_gid) return -1;
    if (pw->pw_uid != 0 && setuid(0) == 0) return -1;
    return 0;
}
static int real_exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }
static const RescueOps REAL_OPS = { getpwnam, real_drop, real_exists, rename, NULL };

static int reset_launcher(void)
{
    char stamp[32];
    time_t t = time(NULL);
    struct tm tmv;
    if (!localtime_r(&t, &tmv) || strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv) == 0) snprintf(stamp, sizeof stamp, "%ld", (long)t);
    pid_t p = fork();
    if (p < 0) return RESCUE_RESET_FAIL;
    if (p == 0) _exit(rescue_reset_launcher(&REAL_OPS, arca_user_name(), stamp));
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return RESCUE_RESET_FAIL;
    return WIFEXITED(st) ? WEXITSTATUS(st) : RESCUE_RESET_FAIL;
}

/* crypt(3) is not in the cross toolchain's libc, so the hash is made by the image's own mkpasswd
 * (the tool that set the password), with the stored salt and the typed password on its stdin
 * (never argv).  Only sha512 ("$6$") fields are checked; anything else never matches. */
static const char *mkpasswd_crypt(const char *pw, const char *field)
{
    static char hash[300];
    if (strncmp(field, "$6$", 3) != 0) return NULL;
    char salt[40];
    size_t sl = strcspn(field + 3, "$");
    if (sl == 0 || sl >= sizeof salt || field[3 + sl] != '$') return NULL;
    memcpy(salt, field + 3, sl);
    salt[sl] = '\0';
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC) != 0) return NULL;
    if (pipe2(out, O_CLOEXEC) != 0) { close(in[0]); close(in[1]); return NULL; }
    pid_t p = fork();
    if (p < 0) { close(in[0]); close(in[1]); close(out[0]); close(out[1]); return NULL; }
    if (p == 0) {
        dup2(in[0], 0); dup2(out[1], 1);
        char *const envp[] = { "PATH=/sbin:/usr/sbin:/bin:/usr/bin", NULL };
        char *const argv[] = { "mkpasswd", "-m", "sha512", "-S", salt, NULL };
        execve("/usr/bin/mkpasswd", argv, envp);
        _exit(127);
    }
    close(in[0]); close(out[1]);
    char line[80];
    int n = snprintf(line, sizeof line, "%s\n", pw);
    if (write(in[1], line, (size_t)n) < 0) { /* mkpasswd gone: the read below fails */ }
    memset(line, 0, sizeof line);
    close(in[1]);
    ssize_t r = read(out[0], hash, sizeof hash - 1);
    close(out[0]);
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) break;
    if (r <= 0) return NULL;
    hash[r] = '\0';
    hash[strcspn(hash, "\n")] = '\0';
    return hash;
}

static int is_admin_mode(void)
{
    struct stat st;
    return lstat(ADMIN_MODE, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0;
}

/* ---- screen ---- */

static void set_msg(const char *m) { snprintf(g_msg, sizeof g_msg, "%s", m); }

static void poll_input(uint32_t now)
{
    touch_poll(&g_dev.touch);
    g_ts = touch_get_state(&g_dev.touch);
    gamepad_poll(&g_dev.gp, &g_in, 0, 0, false);
    gamepad_tick(&g_dev.gp, now);
}

static bool key_pressed(int id) { return g_in.buttons[id].pressed; }

static void text_c(const char *t, int y, int scale, uint32_t col)
{
    int w = (int)strlen(t) * 6 * scale;
    fb_draw_text(&g_dev.fb, SCREEN_SAFE_LEFT + (SCREEN_SAFE_WIDTH - w) / 2, y, t, col, scale);
}

static void show_why(void)
{
    static char raw[8192], lines[RESCUE_TAIL_LINES][RESCUE_LINE_MAX];
    int n = read_root_file(g_log, raw, sizeof raw, sizeof raw - 1);
    int cnt = n >= 0 ? rescue_tail(raw, (size_t)n, RESCUE_TAIL_LINES, lines) : 0;
    bool down = false;
    while (g_running) {
        uint32_t now = get_time_ms();
        poll_input(now);
        fb_clear(&g_dev.fb, COLOR_BLACK);
        text_c("WHY THIS SCREEN", SCREEN_SAFE_TOP + 8, 3, COLOR_YELLOW);
        int y = SCREEN_SAFE_TOP + 50, maxc = SCREEN_SAFE_WIDTH / 6 - 1;
        if (cnt == 0) fb_draw_text(&g_dev.fb, SCREEN_SAFE_LEFT, y, n < 0 ? "THE LOG CANNOT BE READ" : "THE LOG IS EMPTY", COLOR_GRAY, 2);
        for (int i = 0; i < cnt; i++, y += 20) {
            char l[RESCUE_LINE_MAX];
            snprintf(l, sizeof l, "%.*s", maxc < RESCUE_LINE_MAX - 1 ? maxc : RESCUE_LINE_MAX - 1, lines[i]);
            fb_draw_text(&g_dev.fb, SCREEN_SAFE_LEFT, y, l, COLOR_WHITE, 1);
        }
        text_c("TAP OR PRESS ANY KEY TO GO BACK", SCREEN_SAFE_BOTTOM - 24, 2, COLOR_GRAY);
        fb_swap(&g_dev.fb);
        bool any = g_ts.pressed;
        for (int i = 0; i < BTN_ID_COUNT; i++) if (g_in.buttons[i].pressed) any = true;
        if (g_ts.released) down = true;
        if (any && !g_ts.pressed) return;
        if (down && g_ts.released) return;
        usleep(50000);
    }
}

static void ask_ssh(void)
{
    char field[256];
    if (!is_admin_mode()) {
        static char shadow[4096];
        if (read_root_file(SHADOW_PATH, shadow, sizeof shadow, 0) < 0 || rescue_shadow_field(shadow, "root", field, sizeof field) != 0 ||
            rescue_field_locked(field)) {
            memset(shadow, 0, sizeof shadow);
            set_msg("NO ADMIN PASSWORD IS SET, SO SSH STAYS OFF");
            return;
        }
        memset(shadow, 0, sizeof shadow);
        if (g_bad_pw >= 5) { set_msg("TOO MANY WRONG PASSWORDS, REBOOT TO TRY AGAIN"); return; }
        char pw[64] = "";
        int r = keyboard_enter_masked(&g_dev.fb, &g_dev.touch, &g_dev.gp, "ADMIN PASSWORD (ROOT)", pw, (int)sizeof pw - 1, KB_LAYOUT_FULL);
        if (r != KB_RESULT_OK) { memset(pw, 0, sizeof pw); set_msg("CANCELLED"); return; }
        int ok = rescue_password_ok(field, pw, mkpasswd_crypt);
        memset(pw, 0, sizeof pw);
        memset(field, 0, sizeof field);
        if (!ok) { g_bad_pw++; sleep(2); set_msg("WRONG PASSWORD"); return; }
    }
    if (unlink(SSHD_OFF) != 0 && errno != ENOENT) { set_msg("COULD NOT TURN SSH ON"); return; }
    set_msg(run_fixed(SSHD_INIT, "start") == 0 ? "SSH IS ON" : "SSH SWITCH IS ON BUT SSHD DID NOT START");
}

static int pending = -1;   /* the rollback asks twice */

static int do_action(RescueAction a)
{
    if (a != RESCUE_ROLLBACK) pending = -1;
    int ok = 1;
    switch (a) {
    case RESCUE_WHY:   show_why(); set_msg(""); break;
    case RESCUE_RETRY: break;
    case RESCUE_RESET: {
        int r = reset_launcher();
        set_msg(r == RESCUE_RESET_OK ? "LAUNCHER SETTINGS PUT ASIDE; TRY AGAIN NOW"
              : r == RESCUE_RESET_NOTHING ? "THERE WERE NO LAUNCHER SETTINGS TO RESET"
              : "COULD NOT RESET THE LAUNCHER SETTINGS");
        break;
    }
    case RESCUE_ROLLBACK:
        if (pending != (int)a) { pending = (int)a; set_msg("PRESS AGAIN TO ROLL BACK AND RESTART"); return -1; }
        pending = -1;
        ok = run_fixed(UPDATE_BIN, "revert") == 0;
        if (!ok) set_msg("NO UPDATE TO ROLL BACK, OR IT FAILED");
        break;
    case RESCUE_SSH:      ask_ssh(); break;
    case RESCUE_REBOOT:   sync(); ok = run_fixed("/sbin/reboot", NULL) == 0; if (!ok) set_msg("REBOOT FAILED"); break;
    case RESCUE_POWEROFF: sync(); ok = run_fixed("/sbin/poweroff", NULL) == 0; if (!ok) set_msg("POWER OFF FAILED"); break;
    default: break;
    }
    return rescue_exit_for(a, ok);
}

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fb") == 0 && i + 1 < argc) g_fb_dev = argv[++i];
        else if (strcmp(argv[i], "--touch") == 0 && i + 1 < argc) g_touch_dev = argv[++i];
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) g_log = argv[++i];
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    umask(077);
    hw_init();
    memset(&g_dev, 0, sizeof g_dev);
    fb_set_bpp(g_fb_dev, 32);
    if (fb_init(&g_dev.fb, g_fb_dev) < 0) { fprintf(stderr, "arca_rescue: cannot open framebuffer %s\n", g_fb_dev); return RESCUE_EXIT_ERROR; }
    if (touch_init(&g_dev.touch, g_touch_dev) == 0) {
        touch_set_screen_size(&g_dev.touch, g_dev.fb.width, g_dev.fb.height);
        touch_drain_events(&g_dev.touch);
    }
    gamepad_init(&g_dev.gp);
    memset(&g_in, 0, sizeof g_in);
    hw_blank_set_enabled(false);

    Button btn[RESCUE_ACTION_COUNT];
    int cw = (SCREEN_SAFE_WIDTH - 3 * 16) / 2, bh = 56, top = SCREEN_SAFE_TOP + 110;
    for (int i = 0; i < RESCUE_ACTION_COUNT; i++) {
        int col = i % 2, row = i / 2;
        uint32_t bg = i == RESCUE_RETRY ? BTN_COLOR_PRIMARY : (i == RESCUE_POWEROFF || i == RESCUE_REBOOT) ? BTN_COLOR_DANGER : BTN_COLOR_SECONDARY;
        button_init_full(&btn[i], SCREEN_SAFE_LEFT + 16 + col * (cw + 16), top + row * (bh + 10), cw, bh, LABEL[i], bg, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    }
    int focus = RESCUE_RETRY, code = -1;
    char title[96];
    snprintf(title, sizeof title, "%s RESCUE", product_name());
    for (char *c = title; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;

    while (g_running && code < 0) {
        uint32_t now = get_time_ms();
        poll_input(now);
        int act = -1;
        if (btn_step(&g_in.buttons[BTN_ID_UP]))    focus = focus >= 2 ? focus - 2 : focus;
        if (btn_step(&g_in.buttons[BTN_ID_DOWN]))  focus = focus + 2 < RESCUE_ACTION_COUNT ? focus + 2 : focus;
        if (btn_step(&g_in.buttons[BTN_ID_LEFT]))  focus = focus % 2 ? focus - 1 : focus;
        if (btn_step(&g_in.buttons[BTN_ID_RIGHT])) focus = (focus % 2 == 0 && focus + 1 < RESCUE_ACTION_COUNT) ? focus + 1 : focus;
        if (key_pressed(BTN_ID_JUMP) || key_pressed(BTN_ID_ACTION)) act = focus;
        for (int i = 0; i < RESCUE_ACTION_COUNT; i++) if (button_check_tap(&btn[i], &g_ts, now)) { focus = i; act = i; }

        fb_clear(&g_dev.fb, COLOR_BLACK);
        text_c(title, SCREEN_SAFE_TOP + 10, 3, COLOR_YELLOW);
        text_c("THE LAUNCHER KEEPS STOPPING. CHOOSE WHAT TO DO.", SCREEN_SAFE_TOP + 52, 2, COLOR_WHITE);
        text_c(g_msg, SCREEN_SAFE_TOP + 82, 2, COLOR_CYAN);
        for (int i = 0; i < RESCUE_ACTION_COUNT; i++) {
            button_draw(&g_dev.fb, &btn[i]);
            if (i == focus) { Button *b = &btn[i]; fb_draw_rect(&g_dev.fb, b->x - 3, b->y - 3, b->width + 6, b->height + 6, COLOR_YELLOW); }
        }
        fb_swap(&g_dev.fb);
        if (act >= 0) {
            code = do_action((RescueAction)act);
            touch_drain_events(&g_dev.touch);
        }
        usleep(40000);
    }
    gamepad_close(&g_dev.gp);
    touch_close(&g_dev.touch);
    fb_close(&g_dev.fb);
    return code < 0 ? RESCUE_EXIT_ERROR : code;
}
