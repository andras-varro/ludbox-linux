/*
 * modal_dialog_input_test.c — pad / keyboard on a ModalDialog, on the host.
 *
 * Reported from the panel 2026-10-08: no game's pause dialog could be driven
 * by the controller.  Each game read A and Start as "resume" and left the rest
 * to touch, so EXIT (and brick_breaker's RETIRE) were touch-only.
 * modal_dialog_input() is the one answer for every dialog: D-pad moves the
 * focus, A / Enter presses it, Start / Esc and Select / Backspace answer the
 * caller's `cancel`.
 *
 * Build (host gcc, from native_apps/): the link line is button_latch_test's —
 * see tests/run-all.sh.
 */

#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "../common/common.h"

static int pass, fail;
#define CHECK(cond, msg) do { if (cond) pass++; else { fail++; \
    printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

static InputState press(int id) {
    InputState in;
    memset(&in, 0, sizeof(in));
    if (id >= 0) in.buttons[id].pressed = true;
    return in;
}

static void open_dialog(ModalDialog *d, int n) {
    modal_dialog_init(d, "PAUSED", NULL, n);
    for (int i = 0; i < n; i++)
        modal_dialog_set_button(d, i, "B", COLOR_WHITE, COLOR_BLACK);
    modal_dialog_set_focus(d, 0);
    modal_dialog_show(d);
}

int main(void) {
    ModalDialog d;
    InputState in;

    /* The reported symptom: EXIT (button 1) is reachable with the pad. */
    open_dialog(&d, 2);
    in = press(BTN_ID_RIGHT);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE, "a move answers nothing");
    CHECK(d.focus == 1 && d.active, "RIGHT moves the focus to EXIT");
    in = press(BTN_ID_JUMP);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN1, "A presses EXIT");
    CHECK(!d.active, "an answer hides the dialog");

    /* ACTION (Enter) presses too; focus 0 is RESUME. */
    open_dialog(&d, 2);
    in = press(BTN_ID_ACTION);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0, "Enter presses RESUME");

    /* Start / Esc and Select / Backspace answer `cancel`, whatever is focused. */
    open_dialog(&d, 2);
    modal_dialog_set_focus(&d, 1);
    in = press(BTN_ID_PAUSE);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0, "Start answers cancel, not the focus");
    open_dialog(&d, 2);
    modal_dialog_set_focus(&d, 1);
    in = press(BTN_ID_BACK);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0, "BACK answers cancel");

    /* Pad B latches RUN and CANCEL together; it backs out like Esc. */
    open_dialog(&d, 2);
    modal_dialog_set_focus(&d, 1);
    in = press(BTN_ID_CANCEL);
    in.buttons[BTN_ID_RUN].pressed = true;
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0 && !d.active,
          "pad B answers cancel, not the focus");

    /* Three stacked buttons (brick_breaker): DOWN steps, UP wraps. */
    open_dialog(&d, 3);
    in = press(BTN_ID_DOWN);
    modal_dialog_input(&d, &in, 0);
    CHECK(d.focus == 1, "DOWN reaches RETIRE");
    in = press(BTN_ID_UP); modal_dialog_input(&d, &in, 0);
    in = press(BTN_ID_UP); modal_dialog_input(&d, &in, 0);
    CHECK(d.focus == 2, "UP from the top wraps to EXIT");

    /* No focus set: the first call adopts button 0, so the frame shows. */
    modal_dialog_init(&d, "X", NULL, 2);
    modal_dialog_show(&d);
    in = press(-1);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE && d.focus == 0,
          "no focus adopts button 0 and answers nothing");

    /* Held is not pressed: a button still down from the press that opened the
     * dialog must not answer it. */
    open_dialog(&d, 2);
    memset(&in, 0, sizeof(in));
    in.buttons[BTN_ID_JUMP].held = true;
    in.buttons[BTN_ID_PAUSE].held = true;
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE && d.active,
          "held buttons answer nothing");

    /* An inactive dialog and an out-of-range cancel are refused. */
    open_dialog(&d, 2);
    modal_dialog_hide(&d);
    in = press(BTN_ID_JUMP);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE, "inactive dialog ignores input");
    open_dialog(&d, 2);
    in = press(BTN_ID_PAUSE);
    CHECK(modal_dialog_input(&d, &in, 5) == MODAL_ACTION_NONE && d.active,
          "out-of-range cancel answers nothing and keeps the dialog");
    CHECK(modal_dialog_input(&d, NULL, 0) == MODAL_ACTION_NONE, "NULL input is refused");

    /* A disabled button never answers: not by Enter on a stale focus, not as
     * the cancel index, and focus stepping survives all of them being disabled. */
    open_dialog(&d, 3);
    d.buttons[1].disabled = true;
    modal_dialog_set_focus(&d, 1);                       /* stale: focus on a disabled button */
    in = press(BTN_ID_JUMP);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE && d.active,
          "Enter on a disabled focused button answers nothing and keeps the dialog");
    in = press(BTN_ID_ACTION);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE && d.active,
          "ACTION on a disabled focused button answers nothing");
    in = press(BTN_ID_PAUSE);
    CHECK(modal_dialog_input(&d, &in, 1) == MODAL_ACTION_NONE && d.active,
          "a disabled cancel index does not fire");
    in = press(BTN_ID_BACK);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0 && !d.active,
          "an enabled cancel index still fires");

    open_dialog(&d, 3);
    for (int i = 0; i < 3; i++) d.buttons[i].disabled = true;
    modal_dialog_set_focus(&d, 1);
    modal_dialog_focus_step(&d, UI_DIR_DOWN);            /* must return, not spin */
    CHECK(d.focus == 1, "focus_step with every button disabled leaves focus unchanged (DOWN)");
    modal_dialog_focus_step(&d, UI_DIR_UP);
    CHECK(d.focus == 1, "focus_step with every button disabled leaves focus unchanged (UP)");
    in = press(BTN_ID_DOWN);
    CHECK(modal_dialog_input(&d, &in, 5) == MODAL_ACTION_NONE && d.focus >= 0 && d.focus < 3 && d.active,
          "pad DOWN with everything disabled answers nothing, focus stays in range");
    in = press(BTN_ID_JUMP);
    CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_NONE && d.active,
          "Enter with everything disabled answers nothing");
    open_dialog(&d, 3);
    d.buttons[0].disabled = d.buttons[1].disabled = true;
    modal_dialog_focus_step(&d, UI_DIR_DOWN);
    CHECK(d.focus == 2, "focus_step skips disabled buttons to the one enabled");

    /* Esc / pad B choose the button labelled CANCEL or NO, wherever it sits and
     * whatever index the caller passed (a three-button lock-screen dialog whose
     * CANCEL is index 2 was passed 3: out of range, dropped). */
    {
        const char *lab[3] = { "ENTER PIN", "ADMIN PASSWORD", "CANCEL" };
        modal_dialog_init(&d, "LOCK", NULL, 3);
        for (int i = 0; i < 3; i++) modal_dialog_set_button(&d, i, lab[i], COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        in = press(BTN_ID_BACK);
        CHECK(modal_dialog_input(&d, &in, 3) == MODAL_ACTION_BTN2 && !d.active,
              "Esc picks CANCEL although the caller index is out of range");
    }
    {
        /* retro picker, recent list: caller passes 3, which is CLEAR ALL there. */
        const char *lab[5] = { "FAVOURITE", "ADD TO HOME", "REMOVE", "CLEAR ALL", "Cancel" };
        modal_dialog_init(&d, "GAME", NULL, 5);
        for (int i = 0; i < 5; i++) modal_dialog_set_button(&d, i, lab[i], COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        in = press(BTN_ID_CANCEL);
        CHECK(modal_dialog_input(&d, &in, 3) == MODAL_ACTION_BTN4,
              "the CANCEL label (any case) beats a caller index that names a destructive button");
    }
    {
        modal_dialog_init(&d, "QUEUE", NULL, 2);
        modal_dialog_set_button(&d, 0, "YES", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_set_button(&d, 1, "no", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        in = press(BTN_ID_PAUSE);
        CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN1, "Esc picks NO");
    }
    {
        modal_dialog_init(&d, "NOTE", NULL, 1);
        modal_dialog_set_button(&d, 0, "OK", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        in = press(BTN_ID_BACK);
        CHECK(modal_dialog_input(&d, &in, 7) == MODAL_ACTION_BTN0 && !d.active,
              "a one-button OK dialog closes on Esc whatever the caller index");
    }
    {
        /* no CANCEL/NO label: the caller's index stands (pause dialog RESUME). */
        modal_dialog_init(&d, "PAUSED", NULL, 2);
        modal_dialog_set_button(&d, 0, "RESUME", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_set_button(&d, 1, "EXIT", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        in = press(BTN_ID_BACK);
        CHECK(modal_dialog_input(&d, &in, 0) == MODAL_ACTION_BTN0, "no CANCEL label: caller index stands");
        modal_dialog_init(&d, "X", NULL, 2);
        modal_dialog_set_button(&d, 0, "NOW", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_set_button(&d, 1, "LATER", COLOR_WHITE, COLOR_BLACK);
        modal_dialog_show(&d);
        CHECK(modal_dialog_input(&d, &in, 9) == MODAL_ACTION_NONE && d.active,
              "no label, bad index, two buttons: nothing");
    }

    printf("modal_dialog_input_test: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
