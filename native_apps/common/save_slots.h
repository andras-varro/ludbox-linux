/*
 * save_slots — the slot picker for SAVE and LOAD, three rows and BACK.
 *
 * A second thin ModalDialog subclass (see game_pause.h): the rows are buttons
 * of one wide column (ModalDialog.button_width), the rest is the ModalDialog's.
 *
 *   Slot 1  Level 4  12 340  12 Dec 14:03
 *   Slot 2  empty
 *   Slot 3  other screen layout            (LOAD: disabled; SAVE: overwritable)
 *   BACK
 *
 * LOAD disables empty and other-layout rows (SAVE overwrites an other-layout slot
 * after the confirm).  Focus starts on the first enabled row and
 * skips disabled ones.  SAVE onto a filled slot first asks "Overwrite slot N?".
 *
 *   save_slots_init(&ss, SAVE_SLOTS_SAVE, "tetris", VER, key);
 *   r = save_slots_update(&ss, &in, tx, ty, touching, now);   // each frame while active
 *   r == SAVE_SLOTS_BACK -> closed;  r >= 1 -> the slot to write or load (closed)
 *   save_slots_draw(&ss, fb);
 *
 * Row text and the disabled rules are pure functions (host-tested).
 */
#ifndef SAVE_SLOTS_H
#define SAVE_SLOTS_H

#include <stdbool.h>
#include <time.h>
#include "common.h"
#include "round_save.h"

#define SAVE_SLOTS_NONE  (-1)     /* nothing decided yet */
#define SAVE_SLOTS_BACK  0        /* then 1..3 = the slot chosen */

typedef enum { SAVE_SLOTS_SAVE, SAVE_SLOTS_LOAD } SaveSlotsMode;

typedef struct {
    ModalDialog dlg;              /* Slot 1..3 + BACK */
    ModalDialog confirm;          /* "Overwrite slot N?" */
    SaveSlotsMode mode;
    RsStatus status[RS_SLOT_COUNT];
    int pending;                  /* slot awaiting the overwrite answer, 0 = none */
} SaveSlots;

/* "12 Dec 14:03" from broken-down time; pure, no locale.  n >= 14 is enough. */
void save_slots_format_tm(const struct tm *tm, char *out, size_t n);
/* The same from a time_t in local time ("" for 0). */
void save_slots_format_time(time_t t, char *out, size_t n);

/* "Slot N  <summary>  <date>", "Slot N  empty" or "Slot N  other screen layout". */
void save_slots_row_text(int slot, RsStatus st, const RsInfo *info, char *out, size_t n);
/* LOAD: only RS_OK rows are enabled; SAVE: every row. */
bool save_slots_row_disabled(SaveSlotsMode mode, RsStatus st);
/* Index of the first enabled button among count (disabled[i] set = skip); the
 * last one (BACK) is always enabled, so the answer is at most count - 1. */
int  save_slots_first_enabled(const bool *disabled, int count);
/* True when any slot of the game holds a loadable save (start menu LOAD entry). */
bool save_slots_any_loadable(const char *game, uint32_t version, uint32_t layout_key);

void save_slots_init(SaveSlots *ss, SaveSlotsMode mode, const char *game,
                     uint32_t version, uint32_t layout_key);
bool save_slots_active(const SaveSlots *ss);
/* Pure step: a picker button index (0..2 = slots, 3 = BACK) -> result; opens
 * the overwrite confirm instead (NONE) when SAVE hits a filled slot. */
int  save_slots_pick(SaveSlots *ss, int button);
/* Pure step: the confirm's answer (0 = overwrite, 1 = cancel). */
int  save_slots_confirm(SaveSlots *ss, int button);
int  save_slots_update(SaveSlots *ss, const InputState *in, int tx, int ty,
                       bool touching, uint32_t now_ms);
void save_slots_draw(SaveSlots *ss, Framebuffer *fb);

#endif /* SAVE_SLOTS_H */
