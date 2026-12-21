/* profile_pick.h: the launcher's "who is playing" decision, the picker's focus movement and the runtime file's
 * writer, as pure logic with no framebuffer (host-tested by tests/profile_pick_test.c).
 *
 * The decision: with fewer than two profiles there is nothing to choose.  With a registry, the active profile is
 * $ARCA_PROFILE, else the first line of the tmpfs runtime file (arca_user.h's rule, arca_profile_pick); if that id
 * is in the registry the launcher goes straight to its home, otherwise it asks.  Exactly one profile is activated
 * without a screen, because its data lives under profiles/<id>/ and the account paths no longer hold it. */
#ifndef ARCA_PROFILE_PICK_H
#define ARCA_PROFILE_PICK_H
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "arca_user.h"
#include "profiles.h"

#define PROFILE_PICK_COLS 4
#define PROFILE_PICK_ROWS 3

typedef enum {
    PROFILE_PICK_NONE = 0,   /* no registry: the launcher is what it always was */
    PROFILE_PICK_SHOW = 1,   /* two or more profiles and no valid active one: the picker */
    PROFILE_PICK_AUTO = 2    /* one profile, not yet active: activate it silently (*auto_id) */
} ProfilePickMode;

/* reg NULL means no registry.  env_value is getenv("ARCA_PROFILE"), runtime_line the runtime file's first line (either
 * may be NULL).  A set but invalid or unknown id never falls through to the file: it asks. */
static inline ProfilePickMode profile_pick_decide(const ProfileRegistry *reg, const char *env_value,
                                                  const char *runtime_line, const char **auto_id)
{
    if (auto_id) *auto_id = NULL;
    if (!reg || reg->count < 1) return PROFILE_PICK_NONE;
    const char *id = arca_profile_pick(env_value, runtime_line);
    if (id && profiles_find(reg, id)) return PROFILE_PICK_NONE;
    if (reg->count == 1) {
        if (auto_id) *auto_id = reg->p[0].id;
        return PROFILE_PICK_AUTO;
    }
    return PROFILE_PICK_SHOW;
}

/* The power dialog offers SWITCH PROFILE only when there is someone to switch to. */
static inline int profile_pick_switch_offered(const ProfileRegistry *reg) { return reg && reg->count >= 2; }

/* Focus: sel = tile, shown = ring drawn.  The first key only reveals the ring.  dir: 0 up, 1 down, 2 left, 3 right.
 * Left/Right step through reading order and wrap; Up/Down move a row and stop at an edge or an empty slot. */
typedef struct { int sel; int shown; } ProfilePickFocus;

static inline void profile_pick_step(ProfilePickFocus *f, int count, int dir)
{
    if (count < 1) return;
    if (!f->shown) { f->shown = 1; if (f->sel < 0 || f->sel >= count) f->sel = 0; return; }
    int s = f->sel;
    switch (dir) {
    case 0: if (s - PROFILE_PICK_COLS >= 0) s -= PROFILE_PICK_COLS; break;
    case 1: if (s + PROFILE_PICK_COLS < count) s += PROFILE_PICK_COLS; break;
    case 2: s = (s + count - 1) % count; break;
    case 3: s = (s + 1) % count; break;
    }
    f->sel = s;
}

/* The tile Enter acts on: -1 while the ring is hidden (the first Enter, like the home grid, only shows it). */
static inline int profile_pick_enter(const ProfilePickFocus *f, int count)
{
    return (f->shown && f->sel >= 0 && f->sel < count) ? f->sel : -1;
}


/* Write the id to the runtime file: temp file in the same directory, mode 0644 (every process of the account reads
 * it), rename over the target.  NULL id removes the file.  0 on success. */
static inline int profile_runtime_write(const char *path, const char *id)
{
    if (!id) return (unlink(path) == 0 || access(path, F_OK) != 0) ? 0 : -1;
    if (!arca_profile_valid(id)) return -1;
    char tmp[256];
    if (snprintf(tmp, sizeof tmp, "%s.%ld", path, (long)getpid()) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int ok = fprintf(f, "%s\n", id) > 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok || chmod(tmp, 0644) != 0 || rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}
#endif
