/* users_page.c - the Users page: who administers the unit and with which passwords.
 *
 * Reads the helper's open verb users-status and offers three things: set or change the admin (root)
 * password, set or change the default user's password, and "user is admin" (admin-mode).  On a fresh
 * image (firstboot=yes) the helper lets the first of "admin password" or "user is admin" through
 * without a password; the page says so at the top, and the launcher opens it at every start until one is chosen.
 * Passwords go to the helper on fd 3 only, typed on the masked on-screen keyboard (pad, keyboard and
 * touch all work there), and every buffer is wiped after use. */
#include "cp_page.h"
#include "cp_ui.h"
#include "users_logic.h"
#include "../common/arca_user.h"
#include "../common/common.h"
#include "../common/keyboard.h"
#include "../common/priv_client.h"
#include "../common/priv_ui.h"

#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define PW_MAX 64
#define BTN_H  48
#define BTN_GAP 12

typedef enum { ACT_NONE, ACT_ROOT_PW, ACT_USER_PW } Action;

static UsersStatus st;
static Action queued;
static char uname[40];                 /* the default user, upper case, for labels */
static Button root_btn, user_btn, admin_btn;
static int sec_y, info_y;
static bool fb_mode;                   /* the first-boot dialog: two buttons, leaving it exits the applet */

static void wipe(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

static void refresh_status(void) {
    char out[160] = "";
    const char *const av[] = { "users-status", NULL };
    if (priv_run(av, NULL, 0, NULL, out, sizeof out) != 0 || !users_parse_status(out, &st)) memset(&st, 0, sizeof st);
}

static void default_user_name(void) {
    struct passwd *pw = getpwuid(getuid());
    const char *n = pw ? pw->pw_name : arca_user_name();
    size_t i = 0;
    for (; n[i] && i < sizeof uname - 1; i++) uname[i] = (n[i] >= 'a' && n[i] <= 'z') ? (char)(n[i] - 32) : n[i];
    uname[i] = '\0';
}

static void build_buttons(void) {
    char t[64];
    if (fb_mode) {
        int y0 = info_y + 100;
        button_init_full(&admin_btn, CONTENT_LEFT + 5, y0, CONTENT_WIDTH - 10, BTN_H, "MAKE THIS USER ADMIN (NOT SECURE)", RGB(150, 90, 0), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        button_init_full(&root_btn, CONTENT_LEFT + 5, y0 + BTN_H + BTN_GAP, CONTENT_WIDTH - 10, BTN_H, "SET ADMIN PASSWORD", RGB(0, 90, 160), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        user_btn.disabled = true;
        root_btn.disabled = admin_btn.disabled = !st.valid;
        return;
    }
    snprintf(t, sizeof t, "%s ADMIN PASSWORD", st.root_set ? "CHANGE" : "SET");
    button_init_full(&root_btn, CONTENT_LEFT + 5, info_y + 130, CONTENT_WIDTH - 10, BTN_H, t, RGB(0, 90, 160), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    snprintf(t, sizeof t, "%s %s PASSWORD", st.user_set ? "CHANGE" : "SET", uname);
    button_init_full(&user_btn, CONTENT_LEFT + 5, info_y + 130 + BTN_H + BTN_GAP, CONTENT_WIDTH - 10, BTN_H, t, RGB(0, 90, 160), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    snprintf(t, sizeof t, "%s IS ADMIN: %s", uname, st.admin ? "YES" : "NO");
    button_init_full(&admin_btn, CONTENT_LEFT + 5, info_y + 130 + 2 * (BTN_H + BTN_GAP), CONTENT_WIDTH - 10, BTN_H, t, st.admin ? RGB(0, 120, 60) : RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    root_btn.disabled = user_btn.disabled = admin_btn.disabled = !st.valid;
}

void cp_users_first_boot(void) { fb_mode = true; }

static void users_load(const Config *cfg) { (void)cfg; default_user_name(); }
static void users_layout(void) { sec_y = CONTENT_Y + CONTENT_TOP_GAP; info_y = sec_y + 28; build_buttons(); }
static void users_enter(void) { refresh_status(); build_buttons(); }

static void users_draw(Framebuffer *fb) {
    draw_section_header(fb, sec_y, fb_mode ? "WELCOME" : "USERS");
    int y = info_y;
    char l[96];
    if (!st.valid) { fb_draw_text(fb, CONTENT_LEFT + 5, y, "PRIVILEGE HELPER MISSING", COLOR_ORANGE, 2); return; }
    if (fb_mode) {
        fb_draw_text(fb, CONTENT_LEFT + 5, y, "CHOOSE HOW THIS UNIT IS ADMINISTERED.", COLOR_ORANGE, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 28, "ADMIN MODE: ANY APP OR USER MAY CHANGE", COLOR_LABEL, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 50, "SYSTEM SETTINGS WITHOUT A PASSWORD.", COLOR_LABEL, 2);
        button_draw(fb, &admin_btn);
        button_draw(fb, &root_btn);
        return;
    }
    if (st.firstboot) {
        fb_draw_text(fb, CONTENT_LEFT + 5, y, "CHOOSE HOW THIS UNIT IS ADMINISTERED:", COLOR_ORANGE, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 22, "SET AN ADMIN PASSWORD, OR LET THE USER", COLOR_ORANGE, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 44, "ADMINISTER (NO PASSWORD ASKED).", COLOR_ORANGE, 2);
    }
    snprintf(l, sizeof l, "ADMIN (ROOT) PASSWORD: %s", st.root_set ? "SET" : "NOT SET");
    fb_draw_text(fb, CONTENT_LEFT + 5, y + 72, l, COLOR_LABEL, 2);
    snprintf(l, sizeof l, "%s PASSWORD: %s", uname, st.user_set ? "SET" : "NOT SET");
    fb_draw_text(fb, CONTENT_LEFT + 5, y + 94, l, COLOR_LABEL, 2);
    if (users_security_off(&st)) fb_draw_text(fb, CONTENT_LEFT + 5, y + 112, "SECURITY: OFF. ANYONE MAY CHANGE SETTINGS.", COLOR_ORANGE, 2);
    button_draw(fb, &root_btn);
    button_draw(fb, &user_btn);
    button_draw(fb, &admin_btn);
}

/* After a first-boot choice: the helper must now say firstboot=no, then the dialog is done and the applet exits;
 * anything else is reported, never a silent close. */
static void fb_check_done(void) {
    refresh_status();
    build_buttons();
    if (st.valid && !st.firstboot) { cp_status("ADMINISTRATION SET", true); cp_quit(); }
    else cp_status("NOT SET: THE UNIT STILL ASKS", false);
}

static CpPageResult users_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    CpPageResult act = CP_PAGE_IDLE;
    if (fb_mode) {
        if (button_update(&root_btn, tx, ty, touching, now)) { queued = ACT_ROOT_PW; return CP_PAGE_FULLSCREEN; }
        if (button_update(&admin_btn, tx, ty, touching, now)) {
            const char *const *av = users_firstboot_argv(FB_CHOICE_ADMIN_MODE);
            if (cp_priv(av, NULL, 0, NULL, 0)) fb_check_done();
            return CP_PAGE_REDRAW;
        }
        return CP_PAGE_IDLE;
    }
    if (button_update(&root_btn, tx, ty, touching, now)) { queued = ACT_ROOT_PW; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&user_btn, tx, ty, touching, now)) { queued = ACT_USER_PW; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&admin_btn, tx, ty, touching, now)) {
        const char *const av[] = { "admin-mode-set", st.admin ? "off" : "on", NULL };
        if (cp_priv(av, NULL, 0, NULL, 0)) cp_status(st.admin ? "USER IS NO LONGER ADMIN" : "USER IS ADMIN", true);
        refresh_status(); build_buttons();
        act = CP_PAGE_REDRAW;
    }
    return act;
}

/* The new password twice on the masked keyboard; false = cancelled or different (status posted). */
static bool ask_new(Framebuffer *fb, TouchInput *touch, char *a, char *b) {
    GamepadManager *gm = cp_gamepad();
    if (keyboard_enter_masked(fb, touch, gm, "NEW PASSWORD", a, PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return false;
    if (keyboard_enter_masked(fb, touch, gm, "REPEAT PASSWORD", b, PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return false;
    if (!*a || strcmp(a, b) != 0) { cp_status(*a ? "PASSWORDS DIFFER" : "PASSWORD IS EMPTY", false); return false; }
    return true;
}

/* The current password on the masked keyboard, checked at once by the helper's auth-check (the helper does the
 * check; this only asks).  A wrong one is said so and asked again; the failure counts toward the shared lockout, so
 * a lock ends the loop.  either: the default user's own current password is accepted as well as the admin one.
 * False = cancelled, locked or the helper unavailable (status posted where one applies); *cur holds the password. */
static bool ask_current(Framebuffer *fb, TouchInput *touch, bool either, char *cur) {
    const char *const av[] = { "auth-check", either ? "either" : NULL, NULL };
    char buf[PW_MAX + 4], out[64];
    const char *msg = NULL;     /* after a wrong one the dialog reopens with an empty field and says so in red */
    for (;;) {
        if (keyboard_enter_masked_msg(fb, touch, cp_gamepad(), either ? "CURRENT OR ADMIN PASSWORD" : "ADMIN PASSWORD", msg, cur, PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return false;
        snprintf(buf, sizeof buf, "%s\n", cur);
        PrivState s = priv_state(priv_run(av, NULL, 0, buf, out, sizeof out), priv_client_last_error());
        wipe(buf, sizeof buf);
        if (s == PRIV_OK) return true;
        if (s != PRIV_AUTH && s != PRIV_BAD_PASSWORD) { cp_status(priv_state_text(s), false); return false; }
        msg = "WRONG PASSWORD";
        wipe(cur, PW_MAX + 2);
    }
}

/* users-passwd <who>.  Order: the helper is asked first, with an empty frame that changes nothing, whether it needs
 * the current admin password; if it does, the current password is asked and checked at once (ask_current: auth-check, wrong = asked again) BEFORE the new password (twice) and travels with
 * the change.  First boot and admin mode need none.  The probe counts no failed try. */
static void set_password(Framebuffer *fb, TouchInput *touch, const char *who) {
    char a[PW_MAX + 2] = "", b[PW_MAX + 2] = "", cur[PW_MAX + 2] = "", buf[3 * PW_MAX + 8] = "", out[64];
    const char *const av[] = { "users-passwd", who, NULL };
    /* the default user's change also takes that user's own current password, unless it is still the image default: the helper refuses that as a credential, so only the admin one can pass */
    const bool user_pw = strcmp(who, "user") == 0 && !st.defpw;
    const char *const av_user[] = { "users-passwd", who, "either", NULL };
    PrivState s = priv_state(priv_run(av, NULL, 0, "", out, sizeof out), priv_client_last_error());
    bool need_cur = s == PRIV_AUTH;
    if (s == PRIV_LOCKED || s == PRIV_NO_HELPER || s == PRIV_NO_ADMIN) { cp_status(priv_state_text(s), false); return; }
    if (need_cur && !ask_current(fb, touch, user_pw, cur)) goto done;
    if (ask_new(fb, touch, a, b)) {
        if (need_cur) snprintf(buf, sizeof buf, "%s\n%s\n%s\n", cur, a, a);
        else snprintf(buf, sizeof buf, "%s\n%s\n", a, a);
        s = priv_state(priv_run(need_cur && user_pw ? av_user : av, NULL, 0, buf, out, sizeof out), priv_client_last_error());
        if (s == PRIV_AUTH) s = PRIV_BAD_PASSWORD;
        if (s == PRIV_OK) cp_status("PASSWORD CHANGED", true);
        else cp_status(priv_state_text(s), false);
    }
done:
    wipe(a, sizeof a); wipe(b, sizeof b); wipe(cur, sizeof cur); wipe(buf, sizeof buf);
}

static void users_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    Action a = queued;
    queued = ACT_NONE;
    if (a == ACT_ROOT_PW) set_password(fb, touch, "root");
    else if (a == ACT_USER_PW) set_password(fb, touch, "user");
    refresh_status();
    if (fb_mode && st.valid && !st.firstboot) cp_quit();   /* the choice took: the dialog is done */
    build_buttons();
}

static int users_focusables(UiRect *out, int max) {
    if (fb_mode) { int k = focus_add_button(out, 0, max, &admin_btn); return focus_add_button(out, k, max, &root_btn); }
    int n = focus_add_button(out, 0, max, &root_btn);
    n = focus_add_button(out, n, max, &user_btn);
    return focus_add_button(out, n, max, &admin_btn);
}

const CpPage cp_users_page = {
    .name           = "Users",
    .icon           = "cp_users",
    .load           = users_load,
    .layout         = users_layout,
    .enter          = users_enter,
    .draw           = users_draw,
    .input          = users_input,
    .run_fullscreen = users_run_fullscreen,
    .focusables     = users_focusables,
};
