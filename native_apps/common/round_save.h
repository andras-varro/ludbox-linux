/*
 * round_save — one file per saved round, shared by every game that can pause
 * and resume.
 *
 *   <dir>/<game>.sav          the last game (written on pause, deleted on resume)
 *   <dir>/<game>.s1 .. .s3    slots the player chose
 *
 * <dir> is HS_DATA_DIR (p3, survives provision.sh).  File = a fixed header
 * (below) + the payload the game packed itself with the RsCursor helpers: fixed
 * width little-endian fields, never a struct dump, so a compiler or ABI change
 * cannot reinterpret an old file.
 *
 * Header, all little-endian, RS_HEADER_SIZE bytes:
 *   0  magic "ARSV"     4  game name (NUL padded, 16)   20  game's format version
 *   24 layout key       28 summary text (NUL padded, 40)
 *   68 payload length   72 CRC32 of the payload
 *
 * The version is the game's: change it whenever the payload layout changes and
 * every old save reads as absent instead of being misloaded.  The layout key is
 * the game's too (e.g. a hash of the screen size): a save from another screen
 * layout is reported as RS_OTHER_LAYOUT so the picker can say so, not hidden.
 *
 * A file that fails any check (magic, game, version, length, CRC) is ABSENT.
 * Writes go through file_write_atomic_*, so a power cut leaves the old file or
 * the new one, never half of one.
 *
 * Host tests point the directory elsewhere with round_save_set_dir().
 */
#ifndef ROUND_SAVE_H
#define ROUND_SAVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define RS_SLOT_LAST   0          /* <game>.sav */
#define RS_SLOT_FIRST  1          /* <game>.s1 */
#define RS_SLOT_COUNT  3          /* slots 1..3 */

#define RS_SUMMARY_MAX 40         /* including the NUL; longer text is cut.  Keep summaries short (~20 chars): the picker row shows "Slot N  <summary>  <date>" and cuts the summary, never the date */
#define RS_HEADER_SIZE 76
#define RS_PAYLOAD_MAX 16384      /* a larger payload is refused on write, absent on read */

typedef enum {
    RS_ABSENT,                    /* missing, or failed a check */
    RS_OK,                        /* valid and loadable */
    RS_OTHER_LAYOUT               /* valid, saved under a different layout key */
} RsStatus;

typedef struct {
    char     summary[RS_SUMMARY_MAX];
    time_t   mtime;               /* the file's time: the unit's clock when saved */
    uint32_t len;                 /* payload bytes */
} RsInfo;

/* Directory the files live in; NULL restores HS_DATA_DIR. */
void round_save_set_dir(const char *dir);

/* The file's path into out; 0, or -1 for a bad game name or slot (0..3). */
int round_save_path(const char *game, int slot, char *out, size_t out_sz);

/* Write slot (0 = last game, 1..3).  0 on success, -1 on any failure (the
 * previous file is then untouched).  summary may be NULL. */
int round_save_write(const char *game, int slot, uint32_t version, uint32_t layout_key,
                     const char *summary, const void *buf, size_t len);

/* Read the payload into buf (cap bytes).  The payload length, or -1 when the
 * file is absent, fails a check, is under another layout key, or does not fit. */
int round_save_read(const char *game, int slot, uint32_t version, uint32_t layout_key,
                    void *buf, size_t cap);

/* What a slot holds, for a picker.  info may be NULL.  Fills summary and mtime
 * for RS_OK and RS_OTHER_LAYOUT. */
RsStatus round_save_probe(const char *game, int slot, uint32_t version,
                          uint32_t layout_key, RsInfo *info);

/* Delete a slot's file.  0 when it is gone afterwards (including never there). */
int round_save_clear(const char *game, int slot);

/* CRC32 (IEEE, reflected, as zlib's crc32). */
uint32_t round_save_crc32(const void *buf, size_t len);

/* ── Packing helpers ──────────────────────────────────────────────────────
 * One cursor over a byte buffer, for both directions.  Bounds are checked:
 * running off the end sets .err (sticky), writes nothing more and reads zeros,
 * so a game packs a whole state and tests rs_ok() once.
 *
 *   uint8_t buf[64];
 *   RsCursor c; rs_cursor_init(&c, buf, sizeof buf);
 *   rs_put_u32(&c, score); rs_put_float(&c, x);
 *   if (!rs_ok(&c)) return;
 *   round_save_write("snake", 0, VER, key, "Score 12", buf, rs_pos(&c));
 *
 *   RsCursor r; rs_cursor_init(&r, buf, len);
 *   score = rs_get_u32(&r); x = rs_get_float(&r);
 *   if (!rs_ok(&r) || rs_pos(&r) != len) reject();
 */
typedef struct {
    uint8_t *p;
    size_t   cap;
    size_t   pos;
    bool     err;
} RsCursor;

void   rs_cursor_init(RsCursor *c, void *buf, size_t cap);
bool   rs_ok(const RsCursor *c);
size_t rs_pos(const RsCursor *c);

void rs_put_u8(RsCursor *c, uint8_t v);
void rs_put_u16(RsCursor *c, uint16_t v);
void rs_put_u32(RsCursor *c, uint32_t v);
void rs_put_i32(RsCursor *c, int32_t v);
void rs_put_float(RsCursor *c, float v);
void rs_put_bytes(RsCursor *c, const void *src, size_t n);

uint8_t  rs_get_u8(RsCursor *c);
uint16_t rs_get_u16(RsCursor *c);
uint32_t rs_get_u32(RsCursor *c);
int32_t  rs_get_i32(RsCursor *c);
float    rs_get_float(RsCursor *c);
void     rs_get_bytes(RsCursor *c, void *dst, size_t n);

#endif /* ROUND_SAVE_H */
