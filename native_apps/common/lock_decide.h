/* lock_decide.h — the idle lock's pure decision, and the lock-delay choices.
 *
 * With profiles, a panel that stayed dark at least the active profile's lock
 * delay locks on the input that wakes it: the launcher shows the profile
 * picker (a restricted profile: the lock screen, lock_home_view), any other app a
 * lock screen over its frozen frame.  hardware.c
 * measures how long the panel was dark; this says only whether that locks.
 * Header-only and static inline like blank_decide.h, so the files ScummVM and
 * vnc_client compile gain no object.  Pure: no clock, no file;
 * tests/lock_decide_test.c drives it.
 */
#ifndef LOCK_DECIDE_H
#define LOCK_DECIDE_H

#include <stdbool.h>

typedef enum {
    LOCK_NONE,      /* carry on: the waking input was only a wake */
    LOCK_SHOW       /* lock: picker in the launcher, lock screen elsewhere */
} LockAction;

/* Lock delay in minutes, profile.conf key lock_min.  LOCK_MIN_OFF never locks,
 * 0 locks on every wake from dark, anything else needs that long in the dark. */
#define LOCK_MIN_OFF      (-1)
#define LOCK_MIN_DEFAULT  5

/* The choices the Control Panel cycles through, in order. */
static const int lock_min_choices[] = { LOCK_MIN_OFF, 0, 5, 15, 30 };
#define LOCK_MIN_NCHOICES ((int)(sizeof(lock_min_choices) / sizeof(lock_min_choices[0])))

/* Is v one of the offered choices? */
static inline bool lock_min_valid(int v) {
    for (int i = 0; i < LOCK_MIN_NCHOICES; i++)
        if (lock_min_choices[i] == v) return true;
    return false;
}

/* The next choice after v (dir > 0) or before it (dir < 0), wrapping; a value
 * that is not a choice starts again from the default. */
static inline int lock_min_cycle(int v, int dir) {
    int i = 0;
    while (i < LOCK_MIN_NCHOICES && lock_min_choices[i] != v) i++;
    if (i == LOCK_MIN_NCHOICES) return LOCK_MIN_DEFAULT;
    i += dir < 0 ? LOCK_MIN_NCHOICES - 1 : 1;
    while (i >= LOCK_MIN_NCHOICES) i -= LOCK_MIN_NCHOICES;   /* no divide: Cortex-A8 */
    return lock_min_choices[i];
}

/* The row label for a delay: "OFF", "IMMEDIATELY", "5 MIN", ... */
static inline const char *lock_min_label(int v) {
    switch (v) {
    case LOCK_MIN_OFF: return "OFF";
    case 0:            return "IMMEDIATELY";
    case 5:            return "5 MIN";
    case 15:           return "15 MIN";
    case 30:           return "30 MIN";
    default:           return "?";
    }
}

/* profiles: how many profiles the registry holds.  active: the active profile
 * was found.  lock_min: its delay (LOCK_MIN_OFF, 0 or minutes).  dark_ms: how
 * long the panel was dark before the waking input, < 0 when no input woke it. */
static inline LockAction lock_decide(int profiles, bool active, int lock_min,
                                     long long dark_ms) {
    if (profiles < 1 || !active || dark_ms < 0 || lock_min < 0)
        return LOCK_NONE;
    return dark_ms >= (long long)lock_min * 60000LL ? LOCK_SHOW : LOCK_NONE;
}

/* What the launcher's home screen shows for a lock.  A restricted profile must not meet the plain picker: its tiles
 * hand the device to any profile with no gate, so the child could pick the parent.  It gets the lock screen
 * instead, where SWITCH PROFILE asks the parent.  A normal profile leaves freely and keeps the picker. */
typedef enum { LOCK_VIEW_PICKER, LOCK_VIEW_SCREEN } LockView;

static inline LockView lock_home_view(bool active_restricted) {
    return active_restricted ? LOCK_VIEW_SCREEN : LOCK_VIEW_PICKER;
}

#endif
