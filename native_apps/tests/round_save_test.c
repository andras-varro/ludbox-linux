/* round_save_test.c — the save file shared by every resumable game, on the host.
 *
 * Writes into a mkdtemp directory (round_save_set_dir), never /home/root.
 * Each "absent" case is made by damaging a real, valid file one way, so a
 * probe that skipped that one check would call the damaged file OK.
 *
 * Build and run: the row in tests/run-all.sh (round_save_test).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <signal.h>
#include <dirent.h>
#include "round_save.h"

static int count_entries(const char *dir) {
    int n = 0; DIR *d = opendir(dir); struct dirent *e;
    if (!d) return -1;
    while ((e = readdir(d))) n++;
    closedir(d); return n;
}

static int failures, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("  FAIL: %s\n", what); } \
                            else printf("  ok:   %s\n", what); } while (0)

#define VER 3
#define KEY 0xA5A50001u

static char dir[64];

static void path_of(int slot, char *p, size_t n) { round_save_path("snake", slot, p, n); }

/* Overwrite len bytes at off in the slot's file. */
static void poke(int slot, long off, const void *b, size_t len)
{
    char p[160]; path_of(slot, p, sizeof(p));
    FILE *f = fopen(p, "r+b");
    fseek(f, off, SEEK_SET); fwrite(b, 1, len, f); fclose(f);
}

static void fresh(int slot)
{
    static const uint8_t pay[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    round_save_write("snake", slot, VER, KEY, "Score 12", pay, sizeof(pay));
}

int main(void)
{
    snprintf(dir, sizeof(dir), "/tmp/rs_test_XXXXXX");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    round_save_set_dir(dir);
    RsInfo info;
    char p[160];

    printf("1. paths\n");
    round_save_path("snake", 0, p, sizeof(p));
    CHECK(strstr(p, "/snake.sav") && !strncmp(p, dir, strlen(dir)), "slot 0 is <dir>/snake.sav");
    round_save_path("snake", 2, p, sizeof(p));
    CHECK(strlen(p) > 9 && !strcmp(p + strlen(p) - 9, "/snake.s2"), "slot 2 is <dir>/snake.s2");
    CHECK(round_save_path("snake", 4, p, sizeof(p)) < 0 && round_save_path("snake", -1, p, sizeof(p)) < 0,
          "slots outside 0..3 are refused");
    CHECK(round_save_path("../x", 1, p, sizeof(p)) < 0, "a game name with a path is refused");

    printf("2. round trip\n");
    uint8_t pay[300], back[300];
    for (int i = 0; i < 300; i++) pay[i] = (uint8_t)(i * 7);
    CHECK(round_save_write("snake", 1, VER, KEY, "Level 4  12 340", pay, sizeof(pay)) == 0, "write ok");
    CHECK(round_save_read("snake", 1, VER, KEY, back, sizeof(back)) == 300 && !memcmp(pay, back, 300),
          "read returns the same 300 bytes");
    memset(&info, 0, sizeof(info));
    CHECK(round_save_probe("snake", 1, VER, KEY, &info) == RS_OK, "probe says OK");
    CHECK(!strcmp(info.summary, "Level 4  12 340") && info.len == 300 && info.mtime > 1000000000,
          "probe returns summary, length and a real mtime");
    CHECK(round_save_read("snake", 1, VER, KEY, back, 100) < 0, "a buffer too small is refused");
    CHECK(round_save_write("snake", 2, VER, KEY, NULL, NULL, 0) == 0 &&
          round_save_read("snake", 2, VER, KEY, back, sizeof(back)) == 0, "an empty payload round trips");
    CHECK(round_save_write("snake", 1, VER, KEY, "x", pay, RS_PAYLOAD_MAX + 1) < 0, "an oversize payload is refused");

    printf("3. absent: missing, magic, version, game, truncated, CRC\n");
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "missing file");
    fresh(3); poke(3, 0, "XXXX", 4);
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "wrong magic");
    fresh(3);
    CHECK(round_save_probe("snake", 3, VER + 1, KEY, NULL) == RS_ABSENT, "wrong version");
    CHECK(round_save_probe("tetris", 3, VER, KEY, NULL) == RS_ABSENT, "another game's name");
    fresh(3); poke(3, 4, "snakX", 5);
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "the game name in the header differs");
    fresh(3); path_of(3, p, sizeof(p)); truncate(p, RS_HEADER_SIZE + 4);
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "truncated payload");
    fresh(3); truncate(p, 20);
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "truncated header");
    fresh(3); poke(3, RS_HEADER_SIZE + 5, "\x99", 1);
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "one payload byte flipped (bad CRC)");
    CHECK(round_save_read("snake", 3, VER, KEY, back, sizeof(back)) < 0, "read refuses it too");
    fresh(3); { FILE *f = fopen(p, "ab"); fputc(0, f); fclose(f); }
    CHECK(round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT, "trailing garbage");

    printf("4. layout key and clear\n");
    fresh(3);
    CHECK(round_save_probe("snake", 3, VER, KEY + 1, &info) == RS_OTHER_LAYOUT && !strcmp(info.summary, "Score 12"),
          "another layout key: OTHER_LAYOUT, summary still readable");
    CHECK(round_save_read("snake", 3, VER, KEY + 1, back, sizeof(back)) < 0, "... and it is not loadable");
    CHECK(round_save_clear("snake", 3) == 0 && round_save_probe("snake", 3, VER, KEY, NULL) == RS_ABSENT &&
          access(p, F_OK) != 0, "clear removes the file");
    CHECK(round_save_clear("snake", 3) == 0, "clearing a missing file is fine");

    printf("5. atomic write leaves the old file on failure\n");
    fresh(1);
    CHECK(round_save_write("snake", 1, VER, KEY, "x", pay, RS_PAYLOAD_MAX + 1) < 0 &&
          round_save_probe("snake", 1, VER, KEY, &info) == RS_OK && !strcmp(info.summary, "Score 12"),
          "a refused (oversize) write keeps the previous save");
    {   /* A write that fails AFTER file_write_atomic_open: the file size limit is 1
         * byte (SIGXFSZ ignored), so the open succeeds and the flush at commit
         * fails with EFBIG (a chmod would not stop root). */
        char lnk[200], dir[200];
        path_of(1, lnk, sizeof(lnk));
        snprintf(dir, sizeof(dir), "%s", lnk);
        char *sl = strrchr(dir, '/'); if (sl) *sl = '\0';
        int before = count_entries(dir);
        struct rlimit old, lim = { 1, 1 };
        signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &old);
        CHECK(setrlimit(RLIMIT_FSIZE, &lim) == 0, "setup: file size limit of 1 byte");
        CHECK(round_save_write("snake", 1, VER, KEY, "New", pay, 100) < 0,
              "a write that fails after the open reports failure");
        setrlimit(RLIMIT_FSIZE, &old);
        CHECK(count_entries(dir) == before, "no temp file is left behind");
        memset(&info, 0, sizeof(info));
        CHECK(round_save_probe("snake", 1, VER, KEY, &info) == RS_OK && !strcmp(info.summary, "Score 12") &&
              info.len == 10, "the old save is intact (summary and length)");
    }

    printf("6. cursor\n");
    uint8_t b[32]; RsCursor c;
    rs_cursor_init(&c, b, sizeof(b));
    rs_put_u8(&c, 0xAB); rs_put_u16(&c, 0x1234); rs_put_u32(&c, 0xDEADBEEF);
    rs_put_i32(&c, -5); rs_put_float(&c, 1.5f);
    CHECK(rs_ok(&c) && rs_pos(&c) == 15, "packs 15 bytes");
    CHECK(b[1] == 0x34 && b[2] == 0x12 && b[3] == 0xEF && b[6] == 0xDE, "little-endian on the wire");
    RsCursor r; rs_cursor_init(&r, b, rs_pos(&c));
    CHECK(rs_get_u8(&r) == 0xAB && rs_get_u16(&r) == 0x1234 && rs_get_u32(&r) == 0xDEADBEEFu &&
          rs_get_i32(&r) == -5 && rs_get_float(&r) == 1.5f && rs_ok(&r) && rs_pos(&r) == 15,
          "unpacks every type back");
    (void)rs_get_u8(&r);
    CHECK(!rs_ok(&r), "reading past the end sets the error");
    RsCursor w; rs_cursor_init(&w, b, 3);
    rs_put_u32(&w, 1);
    CHECK(!rs_ok(&w) && rs_pos(&w) == 0, "writing past the end sets the error and writes nothing");
    rs_put_u8(&w, 1);
    CHECK(!rs_ok(&w), "the error is sticky");
    CHECK(round_save_crc32("123456789", 9) == 0xCBF43926u, "CRC32 matches the standard check value");

    char cmd[96]; snprintf(cmd, sizeof(cmd), "rm -rf %s", dir); if (system(cmd)) {}
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
