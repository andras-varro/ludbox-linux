/* idle_lock.c — the lock screen over a running app (idle_lock.h).
 *
 * It runs on the app's own thread, inside the fb_swap() or input poll that saw
 * the waking input, with its own touch and gamepad handles; the app's are left
 * alone and drained afterwards, so nothing tapped here reaches the app.
 */
#define _GNU_SOURCE
#include "idle_lock.h"
#include "common.h"
#include "focus_ring.h"
#include "hardware.h"
#include "icon_grid.h"
#include "lock_decide.h"
#include "pin_gate.h"
#include "pointer.h"
#include "arca_user.h"
#include "profile_pick.h"
#include "app_manifest.h"
#include "../control_panel/profiles_logic.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOCK_BG        RGB(16, 20, 28)
#define LOCK_TOUCH_DEV "/dev/input/touchscreen0"
#define LOCK_FRAME_US  16000

bool profile_switch_allowed(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                            const Profile *ap) {
    if (!ap || ap->kind != PROFILE_RESTRICTED) return true;
    char pin[PROFILE_PIN_MAX];
    ProfAuth need = profiles_resolve_auth(PROF_AUTH_PARENT, profiles_parent_pin_get(pin, sizeof pin) == 0, true);
    if (need == PROF_AUTH_NONE) return true;
    /* The caller's dialog acts on the press: the gate must not take that same
     * finger as its own first tap. */
    for (int i = 0; i < 300; i++) {          /* at most ~5 s: a stuck reading must not hang */
        touch_poll(touch);
        TouchState ts = touch_get_state(touch);
        if (!ts.pressed && !ts.held) break;
        usleep(LOCK_FRAME_US);
    }
    if (need == PROF_AUTH_ROOT) return pin_gate_admin_check(fb, touch, gm);
    return pin_gate_ask(fb, touch, gm, "PARENT PIN", PIN_WHO_PARENT, NULL) == PIN_GATE_OK;
}

/* The registry, the active profile in it (NULL: none) and its settings. */
static const Profile *lock_active(ProfileRegistry *reg, ProfileConf *conf) {
    memset(conf, 0, sizeof *conf);
    conf->lock_min = LOCK_MIN_DEFAULT;
    if (profiles_load(reg) != 0) { reg->count = 0; return NULL; }
    const char *id = arca_profile_id();
    const Profile *p = id ? profiles_find(reg, id) : NULL;
    if (p && profiles_conf_load(p->id, conf) != 0) {
        memset(conf, 0, sizeof *conf);
        conf->lock_min = LOCK_MIN_DEFAULT;
    }
    return p;
}

bool idle_lock_due(long long dark_ms) {
    ProfileRegistry reg;
    ProfileConf conf;
    const Profile *p = lock_active(&reg, &conf);
    return lock_decide(reg.count, p != NULL, conf.lock_min, dark_ms) == LOCK_SHOW;
}

LockView idle_lock_home_view(void) {
    ProfileRegistry reg;
    ProfileConf conf;
    const Profile *p = lock_active(&reg, &conf);
    return lock_home_view(p != NULL && p->kind == PROFILE_RESTRICTED);
}

/* The tile's name, upper-cased: the .app manifest whose exec= is this binary,
 * else the program name. */
static void lock_app_name(char *out, size_t cap) {
    char self[256];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    snprintf(out, cap, "%s", program_invocation_short_name);
    if (n > 0) {
        self[n] = '\0';
        DIR *d = opendir("/opt/arca/apps");
        struct dirent *e;
        while (d && (e = readdir(d)) != NULL) {
            size_t len = strlen(e->d_name);
            if (len < 5 || strcmp(e->d_name + len - 4, ".app") != 0) continue;
            char path[320];
            AppManifest m;
            snprintf(path, sizeof path, "/opt/arca/apps/%s", e->d_name);
            if (app_manifest_load(path, &m) == 0 && strcmp(m.exec_path, self) == 0) {
                snprintf(out, cap, "%s", m.name);
                break;
            }
        }
        if (d) closedir(d);
    }
    for (char *c = out; *c; c++) *c = (char)toupper((unsigned char)*c);
}

/* Read and drop everything queued on the evdev nodes the app holds open: the
 * lock screen read the same events through its own handles. */
static void lock_drain_app_input(void) {
    DIR *d = opendir("/proc/self/fd");
    if (!d) return;
    int dfd = dirfd(d);
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        int fd = atoi(e->d_name);
        if (e->d_name[0] < '0' || e->d_name[0] > '9' || fd == dfd) continue;
        char lnk[64], target[128];
        snprintf(lnk, sizeof lnk, "/proc/self/fd/%d", fd);
        ssize_t n = readlink(lnk, target, sizeof target - 1);
        if (n <= 0) continue;
        target[n] = '\0';
        if (strncmp(target, "/dev/input/", 11) != 0) continue;
        int fl = fcntl(fd, F_GETFL);
        if (fl < 0) continue;
        if (!(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        char buf[1024];
        while (read(fd, buf, sizeof buf) > 0) {}
        if (!(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl);
    }
    closedir(d);
}

typedef struct {
    Framebuffer *fb;
    TouchInput touch;
    GamepadManager gm;
    InputState in;
    TouchState ts;
    Pointer ptr;     /* the mouse: this screen is not the home, so it keeps its own arrow */
} LockIo;

static void lock_poll(LockIo *io) {
    touch_poll(&io->touch);
    io->ts = touch_get_state(&io->touch);
    gamepad_poll(&io->gm, &io->in, io->ts.x, io->ts.y, io->ts.pressed);
    gamepad_tick(&io->gm, get_time_ms());
}

/* The mouse for one interactive frame: a click becomes this frame's touch (pointer.h), so the widgets below take it
 * as a tap.  Called after lock_poll in the two loops that wait for an answer, not in lock_wait_lift. */
static void lock_mouse(LockIo *io) {
    const ButtonState *k = io->in.buttons;
    bool nav = k[BTN_ID_UP].pressed || k[BTN_ID_DOWN].pressed || k[BTN_ID_LEFT].pressed ||
               k[BTN_ID_RIGHT].pressed || k[BTN_ID_JUMP].pressed || k[BTN_ID_ACTION].pressed ||
               k[BTN_ID_BACK].pressed || k[BTN_ID_PAUSE].pressed;
    pointer_update(&io->ptr, &io->in, io->ts.pressed, nav, &io->ts);
}

/* Every frame here ends in a full fb_swap, which wipes the arrow from the panel: draw it again after it. */
static void lock_arrow(LockIo *io) {
    pointer_invalidate(&io->ptr);
    pointer_paint(&io->ptr, io->fb);
}

static void lock_wait_lift(LockIo *io) {
    for (int i = 0; i < 300; i++) {          /* at most ~5 s: a stuck reading must not hang the app */
        lock_poll(io);
        if (!io->ts.pressed && !io->ts.held) return;
        usleep(LOCK_FRAME_US);
    }
}

/* SWITCH PROFILE CLOSES <app>: the shared dialog over the lock screen.  true = switch. */
static bool lock_confirm_switch(LockIo *io, const char *app) {
    char msg[96];
    /* At the home screen the launcher is the thing being left: no "closes <app>". */
    if (strcmp(program_invocation_short_name, "app_launcher") == 0)
        snprintf(msg, sizeof msg, "LEAVE THIS PROFILE");
    else
        snprintf(msg, sizeof msg, "SWITCH PROFILE CLOSES %s", app);
    ModalDialog dlg;
    modal_dialog_init_confirm(&dlg, "SWITCH PROFILE?", msg, "SWITCH", BTN_COLOR_PRIMARY,
                              "CANCEL", RGB(100, 100, 100));
    modal_dialog_set_focus(&dlg, 1);          /* the safe default */
    modal_dialog_show(&dlg);
    lock_wait_lift(io);
    int ans = MODAL_ACTION_NONE;
    while (ans == MODAL_ACTION_NONE && modal_dialog_is_active(&dlg)) {
        modal_dialog_draw(&dlg, io->fb);
        fb_swap(io->fb);
        lock_arrow(io);
        lock_poll(io);
        lock_mouse(io);
        ans = modal_dialog_input(&dlg, &io->in, 1);
        if (ans == MODAL_ACTION_NONE)
            ans = modal_dialog_update(&dlg, io->ts.x, io->ts.y, io->ts.pressed || io->ts.held, get_time_ms());
        usleep(LOCK_FRAME_US);
    }
    /* The dialog acts on the press: the next screen (the parent gate) must not
     * take the same finger as its own first tap. */
    lock_wait_lift(io);
    return ans == 0;
}

void idle_lock_run(Framebuffer *fb, long long dark_ms) {
    ProfileRegistry reg;
    ProfileConf conf;
    const Profile *p = lock_active(&reg, &conf);
    if (lock_decide(reg.count, p != NULL, conf.lock_min, dark_ms) != LOCK_SHOW) return;

    /* The app's frame, both halves, and its draw offset (screen shake). */
    uint32_t *front = fb->buffer ? malloc(fb->screen_size) : NULL;
    uint32_t *back = fb->back_buffer ? malloc(fb->back_buffer_size) : NULL;
    if ((fb->buffer && !front) || (fb->back_buffer && !back)) { free(front); free(back); return; }
    if (front) memcpy(front, fb->buffer, fb->screen_size);
    if (back) memcpy(back, fb->back_buffer, fb->back_buffer_size);
    int off_x = fb->draw_offset_x, off_y = fb->draw_offset_y;
    fb->draw_offset_x = fb->draw_offset_y = 0;

    LockIo io;
    memset(&io, 0, sizeof io);
    io.fb = fb;
    touch_init(&io.touch, LOCK_TOUCH_DEV);   /* none: the pad and keyboard still work */
    touch_set_screen_size(&io.touch, (int)fb->width, (int)fb->height);
    pointer_init(&io.ptr);   /* after touch_init: SCREEN_SAFE_* */
    gamepad_init(&io.gm);

    char app[64] = "";
    char name[PROFILE_NAME_MAX + 1];
    snprintf(name, sizeof name, "%s", p->name);
    char pid[8];
    snprintf(pid, sizeof pid, "%s", p->id);
    ProfileKind kind = p->kind;
    bool has_pin = conf.pin[0] != '\0';
    bool can_switch = profile_pick_switch_offered(&reg);
    char icon_path[64];
    snprintf(icon_path, sizeof icon_path, "/opt/arca/icons/profile_%02d.ppm", p->avatar);
    uint32_t *icon = icon_grid_load_icon(icon_path);

    /* The picker's tile, one of it, above a row of buttons. */
    const int W = (int)fb->width, H = (int)fb->height;
    IconGrid g;
    icon_grid_layout_block(&g, fb, 54, "lock", GRID_VIEW_NORMAL, 1, 1, 1);
    int bw = 240, bh = 64, gap = 24;
    int nb = can_switch ? 2 : 1;
    int row_w = nb * bw + (nb - 1) * gap;
    int by = H - bh - 40;
    int tx = (W - g.tile_w) / 2, ty = (by - g.tile_h) / 2;
    if (ty < 54) ty = 54;
    Button btn[2];
    button_init_full(&btn[0], (W - row_w) / 2, by, bw, bh, has_pin ? "UNLOCK" : "CONTINUE",
                     BTN_COLOR_PRIMARY, COLOR_WHITE, BTN_COLOR_PRIMARY, 2);
    if (can_switch)
        button_init_full(&btn[1], (W - row_w) / 2 + bw + gap, by, bw, bh, "SWITCH PROFILE",
                         RGB(60, 90, 160), COLOR_WHITE, RGB(60, 90, 160), 2);

    int focus = 0, down_on = -2;   /* -2: no press began here; -1: off the buttons */
    bool redraw = true, done = false;
    lock_wait_lift(&io);            /* the waking finger */
    while (!done) {
        if (redraw) {
            fb_clear(fb, LOCK_BG);
            icon_grid_draw_tile(fb, &g, tx, ty, name, icon, icon_grid_letter_color(name), false);
            if (!has_pin)
                text_draw_centered(fb, W / 2, by - 24, "TAP TO CONTINUE", COLOR_WHITE, 2);
            for (int i = 0; i < nb; i++) {
                button_draw(fb, &btn[i]);
                if (i == focus) {
                    UiRect r = button_rect(&btn[i]);
                    ui_focus_ring(fb, r.x, r.y, r.w, r.h, 8, true);
                }
            }
            fb_swap(fb);
            redraw = false;
        } else {
            fb_swap(fb);   /* keeps blanking and the wake repaint going */
        }
        lock_arrow(&io);
        usleep(LOCK_FRAME_US);
        lock_poll(&io);
        lock_mouse(&io);
        const ButtonState *b = io.in.buttons;
        int act = -1;
        if (io.ts.pressed && down_on == -2) {
            down_on = -1;
            for (int i = 0; i < nb; i++) if (button_is_touched(&btn[i], io.ts.x, io.ts.y)) down_on = i;
        }
        if (io.ts.released && down_on != -2) {
            int up_on = -1;
            for (int i = 0; i < nb; i++) if (button_is_touched(&btn[i], io.ts.x, io.ts.y)) up_on = i;
            if (up_on == down_on) act = up_on < 0 ? (has_pin ? -1 : 0) : up_on;
            down_on = -2;
        }
        if (btn_step(&b[BTN_ID_LEFT]) || btn_step(&b[BTN_ID_UP]) ||
            btn_step(&b[BTN_ID_RIGHT]) || btn_step(&b[BTN_ID_DOWN])) {
            if (nb > 1) { focus = 1 - focus; redraw = true; }
        }
        if (b[BTN_ID_ACTION].pressed || b[BTN_ID_JUMP].pressed) act = focus;

        if (act == 0) {
            if (!has_pin || pin_gate_ask(fb, &io.touch, &io.gm, name, PIN_WHO_PROFILE, pid) == PIN_GATE_OK)
                done = true;
            else { lock_wait_lift(&io); redraw = true; }
        } else if (act == 1) {
            if (!app[0]) lock_app_name(app, sizeof app);
            Profile cur = { 0 };
            snprintf(cur.id, sizeof cur.id, "%s", pid);
            cur.kind = kind;
            if (lock_confirm_switch(&io, app) && profile_switch_allowed(fb, &io.touch, &io.gm, &cur)) {
                /* Leave exactly as the launcher's SWITCH PROFILE does: clear the
                 * active profile; the launcher sees it when this process ends. */
                profile_runtime_write(ARCA_PROFILE_RUNTIME_FILE, NULL);
                free(icon);
                gamepad_close(&io.gm);
                touch_close(&io.touch);
                if (front) memcpy(fb->buffer, front, fb->screen_size);
                if (back) memcpy(fb->back_buffer, back, fb->back_buffer_size);
                exit(0);
            }
            lock_wait_lift(&io);
            redraw = true;
        }
    }

    lock_wait_lift(&io);
    free(icon);
    gamepad_close(&io.gm);
    touch_close(&io.touch);
    lock_drain_app_input();
    hw_blank_take_wake();      /* a wake during the lock is the lock's, not a new one */
    hw_input_epoch_bump();
    if (front) memcpy(fb->buffer, front, fb->screen_size);
    if (back) memcpy(fb->back_buffer, back, fb->back_buffer_size);
    fb->draw_offset_x = off_x;
    fb->draw_offset_y = off_y;
    free(front);
    free(back);
}
