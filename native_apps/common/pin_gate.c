/* pin_gate.c - see pin_gate.h */
#include "pin_gate.h"
#include "common.h"
#include "keyboard.h"
#include "pin_hash.h"
#include "pin_lock.h"
#include "pointer.h"
#include "priv_client.h"
#include "priv_ui.h"
#include "profiles.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ADMIN_PW_MAX 64

static void wipe(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

void pin_gate_wrong_text(int tries_left, char *out, unsigned cap)
{
    snprintf(out, cap, "WRONG PIN - %d %s LEFT", tries_left, tries_left == 1 ? "TRY" : "TRIES");
}

/* A full-screen line for ms milliseconds; the frame service keeps running (LEDs, hot-plug) meanwhile. */
static void gate_message(Framebuffer *fb, const char *text, uint32_t color, int ms)
{
    fb_clear(fb, COLOR_BLACK);
    text_draw_centered(fb, fb->width / 2, fb->height / 2, text, color, 3);
    fb_swap(fb);
    uint32_t t0 = get_time_ms();
    while (get_time_ms() - t0 < (uint32_t)ms) { ui_frame_service(); usleep(10000); }
}

bool pin_gate_admin_check_keep(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, char *keep, size_t keep_cap)
{
    char pw[ADMIN_PW_MAX + 2] = "", buf[ADMIN_PW_MAX + 4], out[64];
    const char *const av[] = { "auth-check", NULL };
    bool ok = false;
    if (keep && keep_cap) keep[0] = '\0';
    if (keyboard_enter_masked(fb, touch, gm, "ADMIN PASSWORD", pw, ADMIN_PW_MAX, KB_LAYOUT_FULL) == KB_RESULT_OK) {
        gate_message(fb, "CHECKING...", COLOR_WHITE, 0);      /* the helper call blocks; show why first */
        snprintf(buf, sizeof buf, "%s\n", pw);
        PrivState s = priv_state(priv_run(av, NULL, 0, buf, out, sizeof out), priv_client_last_error());
        if (s == PRIV_OK) {
            ok = true;
            if (keep && keep_cap > strlen(buf)) snprintf(keep, keep_cap, "%s", buf);
        }
        else if (s == PRIV_AUTH || s == PRIV_BAD_PASSWORD) gate_message(fb, "WRONG PASSWORD", COLOR_RED, 1500);
        else gate_message(fb, priv_state_text(s), COLOR_RED, 1500);
    }
    wipe(pw, sizeof pw); wipe(buf, sizeof buf);
    return ok;
}

bool pin_gate_admin_check(Framebuffer *fb, TouchInput *touch, GamepadManager *gm)
{
    return pin_gate_admin_check_keep(fb, touch, gm, NULL, 0);
}

/* One dialog run to an answer: the button index, or -1 for cancel.  on_tick (may be NULL) runs each frame and
 * returns 1 to end the dialog early with -2. */
static int run_dialog(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, ModalDialog *dlg, int (*on_tick)(ModalDialog *))
{
    int answer = -1;
    Pointer ptr;                 /* the mouse: this dialog is a full-screen run of its own, so it keeps its own arrow */
    pointer_init(&ptr);
    modal_dialog_show(dlg);
    while (modal_dialog_is_active(dlg)) {
        ui_frame_service();
        touch_poll(touch);
        TouchState ts = touch_get_state(touch);
        uint32_t now = get_time_ms();
        InputState in;
        memset(&in, 0, sizeof in);
        if (gm) {
            gamepad_tick(gm, now); gamepad_poll(gm, &in, 0, 0, false);
            const ButtonState *k = in.buttons;
            bool nav = k[BTN_ID_UP].pressed || k[BTN_ID_DOWN].pressed || k[BTN_ID_LEFT].pressed ||
                       k[BTN_ID_RIGHT].pressed || k[BTN_ID_JUMP].pressed || k[BTN_ID_ACTION].pressed ||
                       k[BTN_ID_BACK].pressed || k[BTN_ID_PAUSE].pressed;
            pointer_update(&ptr, &in, ts.pressed, nav, &ts);   /* a click becomes this frame's touch */
        }
        ModalDialogAction a = modal_dialog_update(dlg, ts.x, ts.y, ts.held, now);
        if (a == MODAL_ACTION_NONE && gm) a = modal_dialog_input(dlg, &in, MODAL_ACTION_BTN2 + 1);
        if (a != MODAL_ACTION_NONE) { answer = a > MODAL_ACTION_BTN2 ? -1 : (int)a; break; }
        if (on_tick && on_tick(dlg)) { modal_dialog_hide(dlg); return -2; }
        fb_clear(fb, COLOR_BLACK);
        modal_dialog_draw(dlg, fb);
        fb_swap(fb);
        pointer_invalidate(&ptr);   /* the full frame lacks the arrow */
        pointer_paint(&ptr, fb);
        usleep(20000);
    }
    return answer;
}

typedef struct { PinLock lock; long until; } Wait;
static Wait g_wait;

static int wait_tick(ModalDialog *dlg)
{
    long left = pin_lock_remaining(&g_wait.lock, (long)time(NULL));
    if (left <= 0) return 1;
    snprintf(dlg->message, sizeof dlg->message, "WAIT %ld SECONDS", left);
    return 0;
}

static void persist(PinWho who, const char *id, const PinLock *l)
{
    if (who == PIN_WHO_PARENT) { profiles_parent_lock_save(l->fails, l->locked_until); return; }
    ProfileConf c;
    if (profiles_conf_load(id, &c) != 0) return;
    c.pin_fails = l->fails; c.pin_locked_until = l->locked_until;
    profiles_conf_save(id, &c);
}

PinGateResult pin_gate_ask(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *title, PinWho who,
                           const char *profile_id)
{
    char stored[PROFILE_PIN_MAX] = "";
    PinLock lock = { 0, 0 };
    if (who == PIN_WHO_PARENT) {
        if (profiles_parent_pin_get(stored, sizeof stored) != 0) return PIN_GATE_FAILED;
        if (profiles_parent_lock_load(&lock.fails, &lock.locked_until) != 0) return PIN_GATE_FAILED;
    } else {
        ProfileConf c;
        if (!profile_id || profiles_conf_load(profile_id, &c) != 0 || !c.pin[0]) return PIN_GATE_FAILED;
        snprintf(stored, sizeof stored, "%s", c.pin);
        lock.fails = c.pin_fails; lock.locked_until = c.pin_locked_until;
    }
    pin_lock_normalize(&lock, (long)time(NULL));

    for (;;) {
        long now = (long)time(NULL);
        ModalDialog dlg;
        if (pin_lock_blocked(&lock, now)) {
            modal_dialog_init(&dlg, "TOO MANY TRIES", "", 2);
            modal_dialog_set_button(&dlg, 0, "ADMIN LOGIN", COLOR_BLUE, COLOR_WHITE);
            modal_dialog_set_button(&dlg, 1, "CANCEL", COLOR_GRAY, COLOR_WHITE);
            modal_dialog_set_focus(&dlg, 1);
            g_wait.lock = lock;
            wait_tick(&dlg);
            int a = run_dialog(fb, touch, gm, &dlg, wait_tick);
            if (a == -2) continue;                                  /* the wait is over: ask for the PIN again */
            if (a == 0 && pin_gate_admin_check(fb, touch, gm)) { pin_lock_clear(&lock); persist(who, profile_id, &lock); return PIN_GATE_OK; }
            if (a == 0) continue;
            return PIN_GATE_LOCKED;
        }
        modal_dialog_init(&dlg, title, "ENTER YOUR PIN", 3);
        modal_dialog_set_button(&dlg, 0, "ENTER PIN", COLOR_GREEN, COLOR_BLACK);
        modal_dialog_set_button(&dlg, 1, "ADMIN PASSWORD", COLOR_BLUE, COLOR_WHITE);
        modal_dialog_set_button(&dlg, 2, "CANCEL", COLOR_GRAY, COLOR_WHITE);
        modal_dialog_set_focus(&dlg, 0);
        int a = run_dialog(fb, touch, gm, &dlg, NULL);
        if (a == 1) {
            if (pin_gate_admin_check(fb, touch, gm)) { pin_lock_clear(&lock); persist(who, profile_id, &lock); return PIN_GATE_OK; }
            continue;
        }
        if (a != 0) return PIN_GATE_CANCEL;

        char pin[PIN_MAX_LEN + 2] = "";
        int kr = keyboard_enter_masked(fb, touch, gm, title, pin, PIN_MAX_LEN, KB_LAYOUT_PIN);
        if (kr != KB_RESULT_OK) { wipe(pin, sizeof pin); continue; }
        int good = pin_verify(pin, stored);
        wipe(pin, sizeof pin);
        now = (long)time(NULL);
        if (good) {
            pin_lock_clear(&lock);
            persist(who, profile_id, &lock);
            return PIN_GATE_OK;
        }
        pin_lock_record_failure(&lock, now);
        persist(who, profile_id, &lock);
        if (pin_lock_blocked(&lock, now)) {
            char locked[48];
            snprintf(locked, sizeof locked, "TOO MANY TRIES - WAIT %d SECONDS", PIN_LOCK_SECONDS);
            gate_message(fb, locked, COLOR_RED, 1500);
            return PIN_GATE_LOCKED;
        }
        char msg[48];
        pin_gate_wrong_text(pin_lock_tries_left(&lock), msg, sizeof msg);
        gate_message(fb, msg, COLOR_RED, 1500);
    }
}
