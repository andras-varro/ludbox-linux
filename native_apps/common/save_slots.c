/* save_slots — see save_slots.h. */
#include "save_slots.h"
#include <stdio.h>
#include <string.h>

#define SLOT_BUTTON_W 560           /* a row: "Slot 1  Level 4  12 340  12 Dec 14:03" */
#define SLOT_BACK     RS_SLOT_COUNT /* index of the BACK button */
#define SLOT_ROW_CHARS 44           /* characters that fit SLOT_BUTTON_W at 12 px; wider rows are cut at draw */

void save_slots_format_tm(const struct tm *tm, char *out, size_t n)
{
    static const char *const mon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int m = tm->tm_mon;
    if (m < 0 || m > 11) m = 0;
    snprintf(out, n, "%d %s %02d:%02d", tm->tm_mday, mon[m], tm->tm_hour, tm->tm_min);
}

void save_slots_format_time(time_t t, char *out, size_t n)
{
    struct tm tm;
    if (n) out[0] = '\0';
    if (t == 0 || localtime_r(&t, &tm) == NULL) return;
    save_slots_format_tm(&tm, out, n);
}

void save_slots_row_text(int slot, RsStatus st, const RsInfo *info, char *out, size_t n)
{
    if (st == RS_OTHER_LAYOUT) {
        snprintf(out, n, "Slot %d  other screen layout", slot);
    } else if (st == RS_OK && info) {
        char when[24];
        save_slots_format_time(info->mtime, when, sizeof(when));
        /* The date always survives: the summary is what gets cut ("..."), to
         * the characters left in SLOT_ROW_CHARS after "Slot N  " and the date. */
        char head[16];
        int hl = snprintf(head, sizeof(head), "Slot %d  ", slot);
        int dl = (int)strlen(when) + 2;
        int room = SLOT_ROW_CHARS - hl - dl;
        char sum[RS_SUMMARY_MAX];
        snprintf(sum, sizeof(sum), "%s", info->summary);
        if (room < 4) room = 4;
        if ((int)strlen(sum) > room) {
            sum[room - 3] = '\0';
            strcat(sum, "...");
        }
        snprintf(out, n, "%s%s  %s", head, sum, when);
    } else {
        snprintf(out, n, "Slot %d  empty", slot);
    }
}

bool save_slots_row_disabled(SaveSlotsMode mode, RsStatus st)
{
    /* SAVE overwrites an other-layout slot (through the same confirm); LOAD cannot read it. */
    return mode == SAVE_SLOTS_LOAD && st != RS_OK;
}

int save_slots_first_enabled(const bool *disabled, int count)
{
    for (int i = 0; i < count - 1; i++)
        if (!disabled[i]) return i;
    return count > 0 ? count - 1 : 0;
}

bool save_slots_any_loadable(const char *game, uint32_t version, uint32_t layout_key)
{
    for (int s = RS_SLOT_FIRST; s < RS_SLOT_FIRST + RS_SLOT_COUNT; s++)
        if (round_save_probe(game, s, version, layout_key, NULL) == RS_OK) return true;
    return false;
}

void save_slots_init(SaveSlots *ss, SaveSlotsMode mode, const char *game,
                     uint32_t version, uint32_t layout_key)
{
    memset(ss, 0, sizeof(*ss));
    ss->mode = mode;
    modal_dialog_init(&ss->dlg, mode == SAVE_SLOTS_SAVE ? "Save game" : "Load game", NULL,
                      RS_SLOT_COUNT + 1);
    ss->dlg.button_width = SLOT_BUTTON_W;

    bool disabled[RS_SLOT_COUNT + 1] = { false };
    for (int i = 0; i < RS_SLOT_COUNT; i++) {
        RsInfo info;
        char text[96];
        memset(&info, 0, sizeof(info));
        ss->status[i] = round_save_probe(game, RS_SLOT_FIRST + i, version, layout_key, &info);
        save_slots_row_text(RS_SLOT_FIRST + i, ss->status[i], &info, text, sizeof(text));
        modal_dialog_set_button(&ss->dlg, i, text, BTN_COLOR_SECONDARY, COLOR_WHITE);
        disabled[i] = save_slots_row_disabled(mode, ss->status[i]);
        ss->dlg.buttons[i].disabled = disabled[i];
    }
    modal_dialog_set_button(&ss->dlg, SLOT_BACK, "BACK", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_focus(&ss->dlg, save_slots_first_enabled(disabled, RS_SLOT_COUNT + 1));
    modal_dialog_show(&ss->dlg);
}

bool save_slots_active(const SaveSlots *ss)
{
    return ss->dlg.active || ss->confirm.active;
}

int save_slots_pick(SaveSlots *ss, int button)
{
    if (button == SLOT_BACK) { ss->dlg.active = false; return SAVE_SLOTS_BACK; }
    if (button < 0 || button >= RS_SLOT_COUNT || ss->dlg.buttons[button].disabled)
        return SAVE_SLOTS_NONE;
    int slot = RS_SLOT_FIRST + button;
    if (ss->mode == SAVE_SLOTS_SAVE && ss->status[button] != RS_ABSENT) {
        char msg[24];
        snprintf(msg, sizeof(msg), "Overwrite slot %d?", slot);
        modal_dialog_init_confirm(&ss->confirm, "Save game", msg,
                                  "OVERWRITE", BTN_COLOR_DANGER, "CANCEL", BTN_COLOR_SECONDARY);
        modal_dialog_set_focus(&ss->confirm, 1);       /* the safe answer */
        modal_dialog_show(&ss->confirm);
        ss->dlg.active = false;
        ss->pending = slot;
        return SAVE_SLOTS_NONE;
    }
    ss->dlg.active = false;
    return slot;
}

int save_slots_confirm(SaveSlots *ss, int button)
{
    int slot = ss->pending;
    ss->pending = 0;
    ss->confirm.active = false;
    if (button == 0 && slot) return slot;
    modal_dialog_show(&ss->dlg);                       /* cancelled: back to the rows */
    return SAVE_SLOTS_NONE;
}

int save_slots_update(SaveSlots *ss, const InputState *in, int tx, int ty,
                      bool touching, uint32_t now_ms)
{
    if (ss->confirm.active) {
        ModalDialogAction a = modal_dialog_update(&ss->confirm, tx, ty, touching, now_ms);
        if (a == MODAL_ACTION_NONE) a = modal_dialog_input(&ss->confirm, in, 1);
        return a == MODAL_ACTION_NONE ? SAVE_SLOTS_NONE : save_slots_confirm(ss, (int)a);
    }
    if (!ss->dlg.active) return SAVE_SLOTS_NONE;
    ModalDialogAction a = modal_dialog_update(&ss->dlg, tx, ty, touching, now_ms);
    if (a == MODAL_ACTION_NONE) a = modal_dialog_input(&ss->dlg, in, SLOT_BACK);
    return a == MODAL_ACTION_NONE ? SAVE_SLOTS_NONE : save_slots_pick(ss, (int)a);
}

void save_slots_draw(SaveSlots *ss, Framebuffer *fb)
{
    if (ss->confirm.active) modal_dialog_draw(&ss->confirm, fb);
    else modal_dialog_draw(&ss->dlg, fb);
}
