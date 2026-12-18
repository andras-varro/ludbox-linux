/*
 * modal_dialog_outside_test.c — the opt-in "a tap outside closes the dialog" flag of ModalDialog, on the host.
 *
 * The tile menu has no CANCEL button; a tap outside it closes it (B and Esc still do).  Every other dialog
 * keeps its CANCEL and ignores an outside tap: the flag is off after modal_dialog_init().
 * modal_dialog_tapped_outside() is the pure test the launcher asks on a touch release; a press inside
 * the dialog (a button or the margin around the buttons) is never "outside".
 *
 * Build line: tests/run-all.sh (the link line is modal_dialog_layout_test's).
 */
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "../common/common.h"

static int pass, fail;
#define CHECK(cond, msg) do { if (cond) pass++; else { fail++; \
    printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

#define FW 800
#define FH 480

int main(void) {
    ModalDialog d;
    modal_dialog_init(&d, "TILE", "", 3);
    for (int i = 0; i < 3; i++) modal_dialog_set_button(&d, i, "B", COLOR_WHITE, COLOR_BLACK);
    modal_dialog_show(&d);
    ModalDialogLayout lay;
    modal_dialog_layout(&d, FW, FH, &lay);
    int ix = lay.dialog.x + lay.dialog.w / 2, iy = lay.dialog.y + lay.dialog.h / 2;
    int bx = lay.button[1].x + lay.button[1].w / 2, by = lay.button[1].y + lay.button[1].h / 2;
    CHECK(lay.dialog.x > 4 && lay.dialog.y > 4, "the dialog leaves a margin to tap in");

    CHECK(!d.close_outside, "the flag is off after init");
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, 2, 2), "flag off: a tap outside does nothing (corner)");
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, lay.dialog.x - 3, iy), "flag off: a tap outside does nothing (left)");

    d.close_outside = true;
    CHECK(modal_dialog_tapped_outside(&d, FW, FH, 2, 2), "flag on: the corner closes");
    CHECK(modal_dialog_tapped_outside(&d, FW, FH, lay.dialog.x - 1, iy), "flag on: one pixel left of the dialog closes");
    CHECK(modal_dialog_tapped_outside(&d, FW, FH, lay.dialog.x + lay.dialog.w, iy), "flag on: just right of the dialog closes");
    CHECK(modal_dialog_tapped_outside(&d, FW, FH, ix, lay.dialog.y - 1), "flag on: just above closes");
    CHECK(modal_dialog_tapped_outside(&d, FW, FH, ix, lay.dialog.y + lay.dialog.h), "flag on: just below closes");
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, ix, iy), "flag on: inside the dialog is not outside");
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, lay.dialog.x, lay.dialog.y), "flag on: the dialog's own corner pixel is inside");
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, bx, by), "flag on: a button is inside");

    /* Inside still hits buttons: modal_dialog_update() is unchanged by the flag. */
    for (int i = 0; i < 3; i++) {
        d.buttons[i].x = lay.button[i].x; d.buttons[i].y = lay.button[i].y;
        d.buttons[i].width = lay.button[i].w; d.buttons[i].height = lay.button[i].h;
    }
    ModalDialogAction a = modal_dialog_update(&d, bx, by, true, 1000);
    if (a == MODAL_ACTION_NONE) a = modal_dialog_update(&d, bx, by, false, 1100);
    CHECK(a == MODAL_ACTION_BTN1, "flag on: a tap inside still presses button 1");

    modal_dialog_show(&d);
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, bx, by), "a button tap is not an outside tap");
    modal_dialog_hide(&d);
    CHECK(!modal_dialog_tapped_outside(&d, FW, FH, 2, 2), "a closed dialog has no outside");

    printf("modal_dialog_outside_test: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
