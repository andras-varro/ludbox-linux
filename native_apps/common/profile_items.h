/* profile_items.h: the one list of per-person (profile-owned) paths, relative to the account home.
 * Migration, delete, backup and the host tests all read this list.  A profile holds each of them at
 * <home>/profiles/<id>/<rel>; the account keeps the shared rest (high scores, ROMs, cores, BIOS, Wine,
 * pictures, logs, system settings).  Header-only. */
#ifndef ARCA_PROFILE_ITEMS_H
#define ARCA_PROFILE_ITEMS_H

typedef struct {
    const char *rel;    /* home-relative path of a file or a directory (a directory covers everything under it) */
} ProfileItem;

static const ProfileItem PROFILE_ITEMS[] = {
    { ".config/arca/launcher" },   /* tile pins (apps/), hidden list, tile order, control-panel tile list */
    { "data/customization.conf" },   /* looks and launcher title */
    { ".config/arca/ludfin" },   /* Ludfin sign-in; Ludkino reads it too (JV_REUSE_LOGIN_PATH); the frame session */
    { "data/ludfin" },   /* Ludfin settings, queue, art cache */
    { ".config/arca/ludkino" },   /* Ludkino sign-in */
    { "data/ludkino" },   /* Ludkino settings, last-played record, art cache */
    { ".config/arca/vnc_client.conf" },   /* VNC server list and password */
    { "data/retro/favourites" },
    { "data/retro/recent" },
    { "data/retro/last-view" },
    { "data/retro/saves" },
    { "data/retro/states" },
    { "data/retro/options" },
    { "data/retro/retro.cfg" },
    { "data/scummvm-saves" },
};
#define PROFILE_ITEM_COUNT ((int)(sizeof PROFILE_ITEMS / sizeof PROFILE_ITEMS[0]))

#endif
