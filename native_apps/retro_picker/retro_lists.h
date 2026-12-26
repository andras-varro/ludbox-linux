/*
 * retro_lists — the picker's Favourites and Recent lists, as data with no
 * screen in it (host test: tests/retro_lists_test.c).
 *
 * A game is named by its system id and its content path (the path the picker
 * hands to retro; "-" for a system's no-content entry such as BASIC).  On disk
 * a list is one game per line, "<system id><TAB><path>", in list order; a line
 * without a TAB, or with an empty field, is skipped.  rl_save writes a temporary
 * file and renames it over the list, so a power cut leaves the old or the new list.
 */
#ifndef RETRO_LISTS_H
#define RETRO_LISTS_H

#define RL_SYS_MAX  32
#define RL_FILE_MAX 600
#define RL_RECENT_MAX 20     /* Recent keeps the newest this many */

typedef struct { char sys[RL_SYS_MAX]; char file[RL_FILE_MAX]; } RlEntry;
typedef struct { RlEntry *e; int n, cap; } RlList;

void rl_free(RlList *l);
/* Replaces *l with the file's entries; a missing file is an empty list.  Returns the count. */
int  rl_load(RlList *l, const char *path);
/* 0 on success, -1 when the file could not be written. */
int  rl_save(const RlList *l, const char *path);
/* Index of the game, or -1. */
int  rl_find(const RlList *l, const char *sys, const char *file);
void rl_remove(RlList *l, int i);
/* Empties the list and keeps its storage. */
void rl_clear(RlList *l);
/* Favourites: removes the game if listed, else appends it.  Returns 1 when it is now listed, 0 when not, -1 on no memory. */
int  rl_toggle(RlList *l, const char *sys, const char *file);
/* Recent: moves (or inserts) the game to the front and drops entries past max.  0, or -1 on no memory. */
int  rl_push_front(RlList *l, const char *sys, const char *file, int max);

/* Hidden games (a list per profile, same file format as Favourites): a game shows in a normal view when it is
 * not on the hidden list, and in the Hidden view (hidden_view != 0) when it is.  Returns 1 to show it. */
int  rl_visible(const RlList *hidden, const char *sys, const char *file, int hidden_view);

/* The picker's search: 1 when the title contains the query as a substring,
 * ignoring ASCII case; an empty (or NULL) query matches every title. */
int  rl_title_match(const char *title, const char *query);

#endif
