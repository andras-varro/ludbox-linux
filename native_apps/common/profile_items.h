/* profile_items.h: the one list of per-person (profile-owned) paths, relative to the account home.
 * Migration, delete, backup and the host tests all read this list.  A profile holds each of them at
 * <home>/profiles/<id>/<rel>; the account keeps the shared rest (high scores, ROMs, cores, BIOS, Wine,
 * pictures, logs, system settings).  Header-only. */
#ifndef ARCA_PROFILE_ITEMS_H
#define ARCA_PROFILE_ITEMS_H

typedef struct {
    const char *rel;    /* home-relative path of a file or a directory (a directory covers everything under it) */
    int seed_copy;      /* 1: a new profile gets a COPY of the account's file (the account keeps the master); 0: the data moves */
} ProfileItem;

static const ProfileItem PROFILE_ITEMS[] = {
    { ".config/arca/launcher",         0 },   /* tile pins (apps/), hidden list, tile order, control-panel tile list */
    { "data/customization.conf",       0 },   /* looks and launcher title */
    { ".config/arca/ludfin",           0 },   /* Ludfin sign-in; Ludkino reads it too (JV_REUSE_LOGIN_PATH); the frame session */
    { "data/ludfin",                   0 },   /* Ludfin settings, queue, art cache */
    { ".config/arca/ludkino",          0 },   /* Ludkino sign-in */
    { "data/ludkino",                  0 },   /* Ludkino settings, last-played record, art cache */
    { ".config/arca/vnc_client.conf",  0 },   /* VNC server list and password */
    { "data/retro/favourites",         0 },
    { "data/retro/recent",             0 },
    { "data/retro/last-view",          0 },
    { "data/retro/saves",              0 },
    { "data/retro/states",             0 },
    { "data/retro/options",            0 },
    { "data/retro/retro.cfg",          0 },
    { "data/scummvm-saves",            0 },
};
#define PROFILE_ITEM_COUNT ((int)(sizeof PROFILE_ITEMS / sizeof PROFILE_ITEMS[0]))

#endif
