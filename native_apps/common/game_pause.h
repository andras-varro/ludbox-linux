/*
 * game_pause — the pause dialog every game with a keepable round shares.
 *
 * A thin subclass of ModalDialog: it embeds one, sets the four buttons, and
 * maps the answer.  Drawing, touch, pad/keyboard focus and layout are the
 * ModalDialog's own; use gp->dlg with modal_dialog_show / _draw / _update /
 * _input (cancel = GAME_PAUSE_CANCEL_BTN, so Start/Esc/B answers RESUME) and
 * hand the action to game_pause_result():
 *
 *   GamePause gp;  game_pause_init(&gp, NULL);
 *   modal_dialog_show(&gp.dlg);
 *   ...
 *   a = modal_dialog_update(&gp.dlg, tx, ty, touching, now);
 *   if (a == MODAL_ACTION_NONE) a = modal_dialog_input(&gp.dlg, &in, GAME_PAUSE_CANCEL_BTN);
 *   switch (game_pause_result(a)) { case GAME_PAUSE_SAVE: ... }
 */
#ifndef GAME_PAUSE_H
#define GAME_PAUSE_H

#include "common.h"

typedef enum {
    GAME_PAUSE_NONE = -1,
    GAME_PAUSE_RESUME,
    GAME_PAUSE_SAVE,
    GAME_PAUSE_RETIRE,
    GAME_PAUSE_EXIT
} GamePauseResult;

#define GAME_PAUSE_CANCEL_BTN 0   /* RESUME: the safe answer for Start / Esc / B */

typedef struct {
    ModalDialog dlg;              /* first member, so (ModalDialog *)gp is valid */
} GamePause;

/* message may be NULL, or one line such as "Saved to slot 1". */
void game_pause_init(GamePause *gp, const char *message);
GamePauseResult game_pause_result(ModalDialogAction action);

#endif /* GAME_PAUSE_H */
