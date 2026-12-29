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
/* Several discs of one game.  add_disc_key: `name` without its extension and without one disc marker ("(Disc 2)",
 * "[Disk 2 of 3]", " - Disc 2", "CD2", "_CD_2": the word disc/disk/cd, an optional space, '_' or '-', 1..2 digits,
 * an optional " of N"; the marker must start at a word boundary and end at a non-alphanumeric), emptied brackets and
 * trailing " -_" removed, case kept.  Returns the disc number, 0 when the name has no marker.
 * add_disc_groups: group[i] = index of the first member of i's group, else -1; disc[i] = its disc number.  A group
 * is 2 or more names with the same key (case-insensitive) and all different disc numbers (the same disc twice,
 * e.g. a .cue and its .bin, stays ungrouped).  Returns the number of groups.
 * add_disc_m3u: the member names of group g in disc order, one per line, into m3u; title = the shared key.  Returns
 * the member count, -1 when m3u is too small (never cut). */
int  add_disc_key(const char *name, char *out, size_t n);
int  add_disc_groups(const char *const *names, int n, int *group, int *disc);
int  add_disc_m3u(const char *const *names, const int *disc, int n, const int *group, int g,
                  char *m3u, size_t cap, char *title, size_t tn);
/* Bundle format of a system's multi-disc game (the one library entry over its discs): sys = system id (NULL for the
 * default), disc_exts = the disc extensions it applies to (NULL = any), ext = the entry's extension.
 * add_bundle_fmt: the format for a disc named disc_name on system s, NULL when the system has none (an .m3u when it
 * lists m3u and has no row; Amiga: .uae, floppies only, needs uae in exts).  add_bundle_write: the file text for group g
 * in disc order, dir = the system's absolute ROM folder; returns the disc count, -1 when out is too small.
 * Amiga: only the first four discs are named (four drives, no swapping).
 * add_uae_image_next: the next floppyN=<path> value of .uae text into out (1), 0 at the end; the picker hides those images. */
typedef struct { const char *sys, *disc_exts, *ext; int (*render)(const char *dir, const char *ordered, char *out, size_t cap); } AddBundleFmt;
const AddBundleFmt *add_bundle_fmt(const AddSys *s, const char *disc_name);
int  add_bundle_write(const AddBundleFmt *f, const char *dir, const char *const *names, const int *disc, int n,
                      const int *group, int g, char *out, size_t cap, char *title, size_t tn);
int  add_uae_image_next(const char **p, char *out, size_t n);
/* .m3u text: the next entry into out (1), 0 at the end.  A line is trimmed of blanks and CR; blank lines and
 * lines starting with '#' are skipped; *p advances. */
int  add_m3u_next(const char **p, char *out, size_t n);
/* 1 when a path read from an .m3u stays inside the folder: relative, no ".." component, not empty. */
int  add_rel_safe(const char *rel);
/* 1 when the system lists the extension (no dot, case-insensitive). */
int  add_sys_has_ext(const AddSys *s, const char *ext);
/* The per-game options file: the frontend reads "<content path>.opt".  Sources beside the item to add:
 * a = "<name>.opt", b = "<name without extension>.opt"; the target name of an added game is "<final name>.opt". */
void add_opt_sources(const char *name, char *a, size_t na, char *b, size_t nb);
void add_opt_target(const char *final_name, char *out, size_t n);
/* An archive unpacked into stg/dname: one wrapping folder level (an archive whose entries all sit in one top folder)
 * is removed, repeatedly.  When what is left is one file whose extension the system lists, it moves up to stg/ and
 * the folder goes (a zipped cartridge = the cartridge).  Top-level side files next to the one folder (.txt .nfo .url .htm
 * .html .diz .jpg .jpeg .png .gif .pdf, readme*) do not stop that: they are deleted.  Any other file keeps the level.
 * out = the path of the result.  Returns 1 file, 0 folder. */
int  add_settle_unpacked(const char *stg, const char *dname, const AddSys *s, char *out, size_t n);
/* 1 when both names carry a disc marker, differ in disc number and share the key (two discs of one game). */
int  add_disc_sibling(const char *name, const char *other);
/* Index in lib[0..n) of the first sibling disc of name with the same extension (case-insensitive), else -1. */
int  add_disc_find_sibling(const char *name, const char *const *lib, int n);
/* mem[0] = name, then every same-extension sibling disc in lib (never an .m3u), up to max.  Returns the count. */
int  add_disc_members(const char *name, const char *const *lib, int n, const char **mem, int max);
/* The next track file a .cue (gdi = 0: FILE "x" TYPE) or a .gdi (gdi = 1: the fifth field) names, quoted or not,
 * into out (1), 0 at the end.  add_ref_safe: 1 for a plain file name (no '/', '\\', not "." or ".."). */
int  add_ref_next(const char **p, int gdi, char *out, size_t n);
int  add_ref_safe(const char *name);
/* The descriptor a data file needs beside it (an .mdf wants its .mds, same stem, extension case kept): into out (1), 0 when name has none. */
int  add_sidecar_name(const char *name, char *out, size_t n);
#endif
