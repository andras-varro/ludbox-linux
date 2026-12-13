/* save_slots_test.c — slot picker rules on the host: row text, disabled rules,
 * focus, the overwrite confirm and the date format.  Uses the pure steps and
 * modal_dialog_layout; no framebuffer.  Saves go to a mkdtemp directory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "save_slots.h"
#include "game_pause.h"

static int failures, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("  FAIL: %s\n", what); } \
                            else printf("  ok:   %s\n", what); } while (0)
#define VER 1
#define KEY 77u

int main(void)
{
    char dir[64] = "/tmp/ss_test_XXXXXX";
    if (!mkdtemp(dir)) return 2;
    round_save_set_dir(dir);
    char s[96];
    struct tm tm = { .tm_mday = 5, .tm_mon = 11, .tm_hour = 9, .tm_min = 7 };
    save_slots_format_tm(&tm, s, sizeof(s));
    CHECK(!strcmp(s, "5 Dec 09:07"), "date is 'd Mon HH:MM'");
    RsInfo info = { .summary = "Level 4  12 340", .mtime = 0 };
    save_slots_row_text(1, RS_ABSENT, NULL, s, sizeof(s));
    CHECK(!strcmp(s, "Slot 1  empty"), "empty row text");
    save_slots_row_text(3, RS_OTHER_LAYOUT, &info, s, sizeof(s));
    CHECK(!strcmp(s, "Slot 3  other screen layout"), "other-layout row text");
    save_slots_row_text(2, RS_OK, &info, s, sizeof(s));
    CHECK(!strncmp(s, "Slot 2  Level 4  12 340  ", 25), "filled row: summary then date");
    CHECK(save_slots_row_disabled(SAVE_SLOTS_LOAD, RS_ABSENT) && !save_slots_row_disabled(SAVE_SLOTS_LOAD, RS_OK) &&
          save_slots_row_disabled(SAVE_SLOTS_LOAD, RS_OTHER_LAYOUT), "LOAD disables empty and other-layout rows");
    CHECK(!save_slots_row_disabled(SAVE_SLOTS_SAVE, RS_ABSENT) && !save_slots_row_disabled(SAVE_SLOTS_SAVE, RS_OK) &&
          !save_slots_row_disabled(SAVE_SLOTS_SAVE, RS_OTHER_LAYOUT), "SAVE disables no row (other-layout is overwritable)");
    bool d1[4] = { true, true, false, false }, d2[4] = { true, true, true, false };
    CHECK(save_slots_first_enabled(d1, 4) == 2 && save_slots_first_enabled(d2, 4) == 3, "first enabled row, else BACK");

    CHECK(!save_slots_any_loadable("snake", VER, KEY), "no slot: nothing loadable");
    uint8_t pay[4] = { 1, 2, 3, 4 };
    round_save_write("snake", 2, VER, KEY, "Score 9", pay, 4);
    round_save_write("snake", 3, VER, KEY + 1, "Score 5", pay, 4);
    CHECK(save_slots_any_loadable("snake", VER, KEY), "slot 2 loadable");

    SaveSlots ss;
    save_slots_init(&ss, SAVE_SLOTS_LOAD, "snake", VER, KEY);
    CHECK(ss.dlg.button_count == 4 && ss.dlg.button_width > 200, "four buttons, wide");
    CHECK(ss.dlg.buttons[0].disabled && !ss.dlg.buttons[1].disabled && ss.dlg.buttons[2].disabled &&
          !ss.dlg.buttons[3].disabled, "LOAD: empty and other-layout rows disabled, BACK enabled");
    CHECK(ss.dlg.focus == 1, "focus starts on the first enabled row");
    modal_dialog_focus_step(&ss.dlg, UI_DIR_DOWN);
    CHECK(ss.dlg.focus == 3, "DOWN skips the disabled row");
    modal_dialog_focus_step(&ss.dlg, UI_DIR_DOWN);
    CHECK(ss.dlg.focus == 1, "DOWN wraps past disabled row 0");
    modal_dialog_focus_step(&ss.dlg, UI_DIR_UP);
    CHECK(ss.dlg.focus == 3, "UP wraps back to BACK");
    CHECK(save_slots_pick(&ss, 0) == SAVE_SLOTS_NONE && save_slots_pick(&ss, 1) == 2, "a disabled row picks nothing; slot 2 loads");
    ModalDialogLayout lay;
    modal_dialog_layout(&ss.dlg, 800, 480, &lay);
    CHECK(lay.button[0].w == ss.dlg.button_width && lay.dialog.w >= lay.button[0].w, "picker lays out wide");

    save_slots_init(&ss, SAVE_SLOTS_SAVE, "snake", VER, KEY);
    CHECK(ss.dlg.focus == 0 && !ss.dlg.buttons[1].disabled && !ss.dlg.buttons[2].disabled, "SAVE: empty and other-layout rows enabled");
    CHECK(save_slots_pick(&ss, 0) == 1, "SAVE onto an empty slot returns it");
    save_slots_init(&ss, SAVE_SLOTS_SAVE, "snake", VER, KEY);
    CHECK(save_slots_pick(&ss, 1) == SAVE_SLOTS_NONE && ss.confirm.active && strstr(ss.confirm.message, "slot 2"),
          "SAVE onto a filled slot asks 'Overwrite slot 2?'");
    CHECK(save_slots_confirm(&ss, 1) == SAVE_SLOTS_NONE && ss.dlg.active && !ss.confirm.active, "CANCEL returns to the rows");
    save_slots_pick(&ss, 1);
    CHECK(save_slots_confirm(&ss, 0) == 2, "OVERWRITE returns the slot");
    CHECK(save_slots_pick(&ss, 3) == SAVE_SLOTS_BACK, "BACK");
    save_slots_init(&ss, SAVE_SLOTS_SAVE, "snake", VER, KEY);
    CHECK(save_slots_pick(&ss, 2) == SAVE_SLOTS_NONE && ss.confirm.active && strstr(ss.confirm.message, "slot 3"),
          "SAVE onto an other-layout slot asks 'Overwrite slot 3?'");
    CHECK(save_slots_confirm(&ss, 0) == 3, "... and OVERWRITE returns slot 3");

    /* A long summary is cut, never the date */
    RsInfo longi = { .mtime = 1700000000 };
    memset(longi.summary, 'A', sizeof(longi.summary) - 1);
    longi.summary[sizeof(longi.summary) - 1] = '\0';
    char when[24], want_tail[32];
    save_slots_format_time(longi.mtime, when, sizeof(when));
    snprintf(want_tail, sizeof(want_tail), "...  %s", when);
    save_slots_row_text(2, RS_OK, &longi, s, sizeof(s));
    CHECK(strlen(s) <= 44 && strlen(s) > strlen(when) &&
          !strcmp(s + strlen(s) - strlen(want_tail), want_tail) && !strncmp(s, "Slot 2  AAA", 11),
          "a 39-char summary is cut with '...' and the date survives, row <= 44 chars");
    save_slots_row_text(1, RS_OK, &info, s, sizeof(s));
    CHECK(!strncmp(s, "Slot 1  Level 4  12 340  ", 25) && !strstr(s, "..."), "a short summary is not cut");

    GamePause gp; game_pause_init(&gp, NULL);
    CHECK(gp.dlg.button_count == 4 && game_pause_result(MODAL_ACTION_BTN1) == GAME_PAUSE_SAVE &&
          game_pause_result(MODAL_ACTION_BTN2) == GAME_PAUSE_RETIRE && game_pause_result(MODAL_ACTION_BTN3) == GAME_PAUSE_EXIT &&
          game_pause_result(MODAL_ACTION_BTN0) == GAME_PAUSE_RESUME && game_pause_result(MODAL_ACTION_NONE) == GAME_PAUSE_NONE,
          "pause dialog: four buttons map to the result enum");

    char cmd[96]; snprintf(cmd, sizeof(cmd), "rm -rf %s", dir); if (system(cmd)) {}
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
