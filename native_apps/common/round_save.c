/* round_save — see round_save.h for the file format and the rules. */
#include "round_save.h"
#include "config.h"
#include "highscore.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>

#define RS_MAGIC "ARSV"
#define RS_GAME_MAX 16

static char g_dir[128];   /* empty until first use: HS_DATA_DIR is a call into arca_user.h */

static const char *rs_dir(void)
{
    if (!g_dir[0]) snprintf(g_dir, sizeof(g_dir), "%s", HS_DATA_DIR);
    return g_dir;
}

void round_save_set_dir(const char *dir)
{
    snprintf(g_dir, sizeof(g_dir), "%s", dir ? dir : HS_DATA_DIR);
}

int round_save_path(const char *game, int slot, char *out, size_t out_sz)
{
    if (!game || !game[0] || slot < 0 || slot > RS_SLOT_COUNT) return -1;
    if (strlen(game) >= RS_GAME_MAX) return -1;
    for (const char *p = game; *p; p++)
        if (*p == '/' || *p == '.' || *p == '\\') return -1;   /* a name, not a path */
    int n = slot == RS_SLOT_LAST
        ? snprintf(out, out_sz, "%s/%s.sav", rs_dir(), game)
        : snprintf(out, out_sz, "%s/%s.s%d", rs_dir(), game, slot);
    return (n > 0 && (size_t)n < out_sz) ? 0 : -1;
}

/* ── CRC32 ──────────────────────────────────────────────────────────────── */

static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

uint32_t round_save_crc32(const void *buf, size_t len)
{
    return crc_update(0, (const uint8_t *)buf, len);
}

/* ── Header, little-endian by hand ──────────────────────────────────────── */

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

typedef struct {
    char     game[RS_GAME_MAX];
    uint32_t version, layout_key, len, crc;
    char     summary[RS_SUMMARY_MAX];
} RsHeader;

static void header_pack(uint8_t *h, const char *game, uint32_t version, uint32_t layout_key,
                        const char *summary, uint32_t len, uint32_t crc)
{
    memset(h, 0, RS_HEADER_SIZE);
    memcpy(h, RS_MAGIC, 4);
    strncpy((char *)h + 4, game, RS_GAME_MAX - 1);
    put32(h + 20, version);
    put32(h + 24, layout_key);
    if (summary) strncpy((char *)h + 28, summary, RS_SUMMARY_MAX - 1);
    put32(h + 68, len);
    put32(h + 72, crc);
}

static bool header_unpack(const uint8_t *h, RsHeader *out)
{
    if (memcmp(h, RS_MAGIC, 4) != 0) return false;
    memcpy(out->game, h + 4, RS_GAME_MAX);
    out->game[RS_GAME_MAX - 1] = '\0';
    out->version = get32(h + 20);
    out->layout_key = get32(h + 24);
    memcpy(out->summary, h + 28, RS_SUMMARY_MAX);
    out->summary[RS_SUMMARY_MAX - 1] = '\0';
    out->len = get32(h + 68);
    out->crc = get32(h + 72);
    return true;
}

/* ── Files ──────────────────────────────────────────────────────────────── */

int round_save_write(const char *game, int slot, uint32_t version, uint32_t layout_key,
                     const char *summary, const void *buf, size_t len)
{
    char path[192], tmp[224];
    if (round_save_path(game, slot, path, sizeof(path)) < 0) return -1;
    if (len > RS_PAYLOAD_MAX || (len && !buf)) return -1;

    uint8_t h[RS_HEADER_SIZE];
    header_pack(h, game, version, layout_key, summary, (uint32_t)len, round_save_crc32(buf, len));

    FILE *f = file_write_atomic_open(path, tmp, sizeof(tmp));
    if (!f) return -1;
    if (fwrite(h, 1, sizeof(h), f) != sizeof(h) || (len && fwrite(buf, 1, len, f) != len)) {
        file_write_atomic_abort(f, tmp);
        return -1;
    }
    return file_write_atomic_commit(f, tmp, path) == 0 ? 0 : -1;
}

/* Open and validate everything except the layout key.  On RS_OK / OTHER_LAYOUT
 * *fp is the file positioned after the header (caller closes) or NULL when
 * want_file is false.  The CRC is checked here, so a probe never reports a
 * save that read would then refuse. */
static RsStatus open_checked(const char *game, int slot, uint32_t version, uint32_t layout_key,
                             RsInfo *info, uint8_t *payload, size_t cap, bool want_payload)
{
    char path[192];
    if (round_save_path(game, slot, path, sizeof(path)) < 0) return RS_ABSENT;
    FILE *f = fopen(path, "rb");
    if (!f) return RS_ABSENT;

    RsStatus st = RS_ABSENT;
    uint8_t hb[RS_HEADER_SIZE];
    RsHeader h;
    struct stat sb;
    if (fread(hb, 1, sizeof(hb), f) == sizeof(hb) && header_unpack(hb, &h) &&
        strcmp(h.game, game) == 0 && h.version == version && h.len <= RS_PAYLOAD_MAX &&
        fstat(fileno(f), &sb) == 0 && (uint64_t)sb.st_size == (uint64_t)RS_HEADER_SIZE + h.len) {
        uint8_t local[RS_PAYLOAD_MAX];
        uint8_t *dst = want_payload ? payload : local;
        if (want_payload && h.len > cap) {
            fclose(f);
            return RS_ABSENT;
        }
        if (h.len == 0 || fread(dst, 1, h.len, f) == h.len) {
            if (round_save_crc32(dst, h.len) == h.crc) {
                st = h.layout_key == layout_key ? RS_OK : RS_OTHER_LAYOUT;
                if (info) {
                    memcpy(info->summary, h.summary, sizeof(info->summary));
                    info->mtime = sb.st_mtime;
                    info->len = h.len;
                }
            }
        }
    }
    fclose(f);
    return st;
}

RsStatus round_save_probe(const char *game, int slot, uint32_t version,
                          uint32_t layout_key, RsInfo *info)
{
    return open_checked(game, slot, version, layout_key, info, NULL, 0, false);
}

/* One log line per (game, slot) per process run: a game polling a bad save
 * every frame must not flood the log.  A small table; when it is full the
 * last entry is shared, which only ever suppresses a line. */
static bool log_first_time(const char *game, int slot)
{
    static struct { char game[RS_GAME_MAX]; unsigned mask; } seen[8];
    static int used;
    int i;
    for (i = 0; i < used; i++)
        if (strcmp(seen[i].game, game) == 0) break;
    if (i == used) {
        if (used < 8) used++;
        else i = 7;
        snprintf(seen[i].game, sizeof(seen[i].game), "%s", game);
        seen[i].mask = 0;
    }
    unsigned bit = 1u << (slot & 31);
    if (seen[i].mask & bit) return false;
    seen[i].mask |= bit;
    return true;
}

int round_save_read(const char *game, int slot, uint32_t version, uint32_t layout_key,
                    void *buf, size_t cap)
{
    RsInfo info;
    if (open_checked(game, slot, version, layout_key, &info, buf, cap, true) != RS_OK) {
        char path[192];
        if (round_save_path(game, slot, path, sizeof(path)) == 0 && access(path, F_OK) == 0 &&
            log_first_time(game, slot))
            fprintf(stderr, "round_save: %s unusable (check failed, other layout or too big)\n", path);
        return -1;
    }
    return (int)info.len;
}

int round_save_clear(const char *game, int slot)
{
    char path[192];
    if (round_save_path(game, slot, path, sizeof(path)) < 0) return -1;
    return (unlink(path) == 0 || errno == ENOENT) ? 0 : -1;
}

/* ── Cursor ─────────────────────────────────────────────────────────────── */

void rs_cursor_init(RsCursor *c, void *buf, size_t cap)
{
    c->p = (uint8_t *)buf; c->cap = cap; c->pos = 0; c->err = (buf == NULL && cap > 0);
}
bool   rs_ok(const RsCursor *c)  { return !c->err; }
size_t rs_pos(const RsCursor *c) { return c->pos; }

static uint8_t *take(RsCursor *c, size_t n)
{
    if (c->err || n > c->cap - c->pos) { c->err = true; return NULL; }
    uint8_t *p = c->p + c->pos;
    c->pos += n;
    return p;
}

void rs_put_u8(RsCursor *c, uint8_t v) { uint8_t *p = take(c, 1); if (p) p[0] = v; }
void rs_put_u16(RsCursor *c, uint16_t v)
{
    uint8_t *p = take(c, 2);
    if (p) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
}
void rs_put_u32(RsCursor *c, uint32_t v) { uint8_t *p = take(c, 4); if (p) put32(p, v); }
void rs_put_i32(RsCursor *c, int32_t v) { rs_put_u32(c, (uint32_t)v); }
void rs_put_float(RsCursor *c, float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);          /* IEEE 754 binary32 on every target we have */
    rs_put_u32(c, u);
}
void rs_put_bytes(RsCursor *c, const void *src, size_t n)
{
    uint8_t *p = take(c, n);
    if (p && n) memcpy(p, src, n);
}

uint8_t rs_get_u8(RsCursor *c) { uint8_t *p = take(c, 1); return p ? p[0] : 0; }
uint16_t rs_get_u16(RsCursor *c)
{
    uint8_t *p = take(c, 2);
    return p ? (uint16_t)(p[0] | p[1] << 8) : 0;
}
uint32_t rs_get_u32(RsCursor *c) { uint8_t *p = take(c, 4); return p ? get32(p) : 0; }
int32_t rs_get_i32(RsCursor *c) { return (int32_t)rs_get_u32(c); }
float rs_get_float(RsCursor *c)
{
    uint32_t u = rs_get_u32(c);
    float v;
    memcpy(&v, &u, 4);
    return v;
}
void rs_get_bytes(RsCursor *c, void *dst, size_t n)
{
    uint8_t *p = take(c, n);
    if (p && n) memcpy(dst, p, n); else if (n) memset(dst, 0, n);
}
