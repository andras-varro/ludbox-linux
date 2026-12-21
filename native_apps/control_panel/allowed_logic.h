/* allowed_logic.h - the ALLOWED checklist of a restricted profile, without any screen (host-testable): which apps the
 * list offers, which are ticked, and what a tick does on disk.
 *
 * Two kinds of row.  A system app (an /opt/arca/apps manifest) is allowed by naming its stem in the target's allowed
 * file.  A pin of the profile that manages the target (the one signed in) is offered as a copy: ticking it copies the
 * manifest, and the files it names inside the managing profile's folder, into the target's own pin directory, where
 * the launcher shows it as the target's own pin; unticking removes the copy.  Pin stems never go into the allowed file.
 * Nothing here touches the managing profile's files. */
#ifndef ALLOWED_LOGIC_H
#define ALLOWED_LOGIC_H
#include <stdbool.h>
#include <stddef.h>

#define ALLOWED_ITEMS_MAX 192

typedef struct {
    char stem[64];
    char name[64];
    bool pin;   /* a pin of the managing profile; else a system app */
    bool on;
} AllowedItem;

typedef struct {
    const char *target_id;     /* the restricted profile being edited */
    const char *sys_dir;       /* the shipped manifests */
    const char *mgr_pin_dir;   /* the managing profile's pin directory */
    const char *tgt_pin_dir;   /* the target's pin directory */
    const char *mgr_root;      /* the managing profile's folder: a manifest path inside it is a file to copy along */
    const char *tgt_root;      /* the target's folder: where such a file lands, at the same relative path */
    bool        has_touch;     /* this unit has a touchscreen: an app with requires=touch is offered only then, as on the home grid */
} AllowedCtx;

/* Fills out (at most max) with the system apps that are usable and not denied (profile_access.h), then the managing
 * profile's usable, non-denied pins, each group sorted by name ignoring case; on says whether it is ticked now.
 * Returns the count. */
int allowed_build(const AllowedCtx *c, AllowedItem *out, int max);

/* Ticks or unticks one row.  0 on success (also when there is nothing to do), -1 on a failure, which leaves no half
 * copy behind.  A pin that is already in the target is never overwritten by a tick. */
int allowed_apply(const AllowedCtx *c, const AllowedItem *it, bool on);

#endif
