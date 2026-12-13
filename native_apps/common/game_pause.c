/* game_pause — see game_pause.h. */
#include "game_pause.h"

void game_pause_init(GamePause *gp, const char *message)
{
    modal_dialog_init(&gp->dlg, "PAUSED", message, 4);
    modal_dialog_set_button(&gp->dlg, GAME_PAUSE_RESUME, "RESUME", BTN_COLOR_PRIMARY, COLOR_WHITE);
    modal_dialog_set_button(&gp->dlg, GAME_PAUSE_SAVE, "SAVE", BTN_COLOR_SECONDARY, COLOR_WHITE);
    modal_dialog_set_button(&gp->dlg, GAME_PAUSE_RETIRE, "RETIRE", BTN_COLOR_WARNING, COLOR_WHITE);
    modal_dialog_set_button(&gp->dlg, GAME_PAUSE_EXIT, "EXIT", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_focus(&gp->dlg, GAME_PAUSE_RESUME);
}

GamePauseResult game_pause_result(ModalDialogAction action)
{
    switch (action) {
    case MODAL_ACTION_BTN0: return GAME_PAUSE_RESUME;
    case MODAL_ACTION_BTN1: return GAME_PAUSE_SAVE;
    case MODAL_ACTION_BTN2: return GAME_PAUSE_RETIRE;
    case MODAL_ACTION_BTN3: return GAME_PAUSE_EXIT;
    default:                return GAME_PAUSE_NONE;
    }
}
