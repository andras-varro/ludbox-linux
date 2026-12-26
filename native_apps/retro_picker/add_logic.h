/* Retro "ADD": the decisions behind adding a game to the user's library, apart from any screen.
 *
 * Title key (add_title_key): the name with its extension removed (the last dot, only when the suffix is 1..5
 * letters or digits), lower-cased, every (...) and [...] group removed (region, dump and version tags such as
 * "(E)", "[!]", "(v1.2)" go with them), then every character that is not a letter or digit removed.  A bare
 * "_v1.2" is not special: it stays part of the key.  "Game (E) [!].dsk" and "game.tap" both give "game".
 * Same key = same title (no similarity search).
 * Identical = same size and same content (64-bit FNV-1a); a folder is identical when both hold the same
 * relative names with the same sizes and contents. */
#ifndef ADD_LOGIC_H
#define ADD_LOGIC_H
#include <stddef.h>

typedef struct { char id[32], name[48], exts[96], roms[256]; } AddSys;   /* exts: comma list, no dot */

typedef enum { ADD_GO, ADD_ASK_SAME_TITLE, ADD_SKIP_IDENTICAL } AddDecision;

void add_title_key(const char *name, char *out, size_t n);
/* Index of the first system whose exts list the extension of `name` (case-insensitive), else -1. */
int  add_guess_system(const AddSys *s, int n, const char *name);
/* names[i] = an entry of the target folder, identical[i] = 1 when its content equals the new item.
 * Identical wins; else the first entry with the same title key is *clash. */
AddDecision add_decide(const char *key, const char *const *names, const int *identical, int n, int *clash);
/* 1 same, 0 different, -1 unreadable.  Files or two folders. */
int  add_path_same(const char *a, const char *b);
/* A name for KEEP BOTH when `name` is already in `taken`: "game (2).dsk", then (3)...; a folder keeps its whole
 * name ("dir (2)"); unchanged when free.  Pure: the caller supplies the existing names. */
void add_unique_name(const char *name, int is_dir, const char *const *taken, int n, char *out, size_t cap);
/* The system chooser (retro_add.c): the X sits on the row under the cursor and nowhere else.  A guess only sets
 * where the cursor starts: add_chooser_start gives that row (0 when there is no guess), add_chooser_marked says
 * whether row i carries the X for the current cursor. */
int add_chooser_start(int pre, int n);
int add_chooser_marked(int i, int cursor);
#endif
