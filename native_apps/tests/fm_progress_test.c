/* Host regression for archive-unpack progress (file_manager/fm_core.c: fm_archive_list_bytes, fm_tree_stats, fm_progress_pct).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/fm_progress_test tests/fm_progress_test.c file_manager/fm_core.c
 *
 * Fixtures are the real output of `unzip -l`, GNU/BusyBox `tar -tvf` and `bsdtar -tvf` (captured 2026-12-30).
 *   1 zip listing sums the lengths, footer and header ignored   2 GNU/BusyBox tar sums, folder and link lines add nothing
 *   3 bsdtar listing (size is the 5th token)                    4 sizes above 4 GiB do not wrap
 *   5 percent: monotonic, 99 until finished, 100 at the end     6 unknown total gives -1, then holds the last value
 *   7 fm_tree_stats counts files and bytes of a real folder */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "file_manager/fm_core.h"

static int fails, runs;
#define CHECK(c, ...) do { runs++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char ZIP[] =
    "Archive:  t.zip\n  Length      Date    Time    Name\n---------  ---------- -----   ----\n"
    "        5  2026-12-30 23:43   a\n        0  2026-12-30 23:43   d/\n     5000  2026-12-30 23:43   d/b\n"
    "---------                     -------\n     5005                     3 files\n";
static const char GNU[] =
    "-rw-r--r-- arcauser/arcauser         5 2026-12-30 23:43:53 a\n"
    "drwxr-xr-x arcauser/arcauser         0 2026-12-30 23:43:53 d/\n"
    "-rw-r--r-- arcauser/arcauser      5000 2026-12-30 23:43:53 d/b\n"
    "lrwxrwxrwx arcauser/arcauser         0 2026-12-30 23:44:36 ln -> a\n";
static const char BSD[] =
    "-rw-r--r--  0 arcauser arcauser    5 Dec 30 23:43 a\n"
    "drwxr-xr-x  0 arcauser arcauser    0 Dec 30 23:43 d/\n"
    "-rw-r--r--  0 arcauser arcauser 5000 Dec 30 23:43 d/b\n"
    "lrwxrwxrwx  0 arcauser arcauser    0 Dec 30 23:44 ln -> a\n";
static const char BIG[] =
    "-rw-r--r-- u/g 3000000000 2026-12-30 23:43:53 track03.bin\n"
    "-rw-r--r-- u/g 3000000000 2026-12-30 23:43:53 track04.bin\n";

int main(void) {
    int n;
    CHECK(fm_archive_list_bytes(FM_ARC_ZIP, ZIP, &n) == 5005 && n == 2, "zip: %lld entries %d", fm_archive_list_bytes(FM_ARC_ZIP, ZIP, &n), n);
    CHECK(fm_archive_list_bytes(FM_ARC_TAR, GNU, &n) == 5005 && n == 3, "gnu tar: entries %d", n);
    CHECK(fm_archive_list_bytes(FM_ARC_TGZ, GNU, NULL) == 5005, "tgz with NULL entries");
    CHECK(fm_archive_list_bytes(FM_ARC_BSD, BSD, &n) == 5005 && n == 3, "bsdtar: entries %d", n);
    CHECK(fm_archive_list_bytes(FM_ARC_TAR, BIG, &n) == 6000000000LL && n == 2, "big sum");
    CHECK(fm_archive_list_bytes(FM_ARC_TAR, "", &n) == 0 && n == 0, "empty listing");

    CHECK(fm_progress_pct(0, 1000, 0, false) == 0, "start is 0");
    CHECK(fm_progress_pct(500, 1000, 0, false) == 50, "half");
    CHECK(fm_progress_pct(1000, 1000, 0, false) == 99, "all written but not finished stays 99");
    CHECK(fm_progress_pct(5000, 1000, 0, false) == 99, "over total is clamped");
    CHECK(fm_progress_pct(10, 1000, 50, false) == 50, "never backwards");
    CHECK(fm_progress_pct(10, 1000, 0, true) == 100, "finished is 100");
    CHECK(fm_progress_pct(0, 0, 0, true) == 100, "finished with unknown total is 100");
    CHECK(fm_progress_pct(5, 0, 0, false) == -1, "unknown total is -1");
    CHECK(fm_progress_pct(5, 0, 40, false) == 40, "unknown total keeps the last value");
    CHECK(fm_progress_pct(-5, 1000, 0, false) == 0, "negative done is 0");
    CHECK(fm_progress_pct(6000000000LL, 6000000001LL, 0, false) == 99, "big sizes do not overflow");
    FmJob j; memset(&j, 0, sizeof j);
    j.files_total = 4; j.files_done = 1; j.in_fd = 3; j.cur_total = 100; j.cur_done = 50;
    CHECK(fm_job_pct(&j, 0, false) == 37, "job: 1.5 of 4 files is 37, got %d", fm_job_pct(&j, 0, false));
    j.in_fd = -1; j.files_total = -1;
    CHECK(fm_job_pct(&j, 0, false) == -1 && fm_job_pct(&j, 0, true) == 100, "job: no total is -1, finished 100");

    char dir[] = "/tmp/fm_progress_XXXXXX";
    if (!mkdtemp(dir)) { printf("mkdtemp failed\n"); return 2; }
    char p[300], q[300];
    snprintf(p, sizeof p, "%s/d", dir); mkdir(p, 0755);
    snprintf(q, sizeof q, "%s/a", dir);  FILE *f = fopen(q, "w"); fputs("hello", f); fclose(f);
    snprintf(q, sizeof q, "%s/d/b", dir); f = fopen(q, "w"); for (int i = 0; i < 5000; i++) fputc('x', f); fclose(f);
    int files = 0; long long bytes = 0;
    CHECK(fm_tree_stats(dir, &files, &bytes) && files == 2 && bytes == 5005, "tree stats: %d files %lld bytes", files, bytes);
    CHECK(!fm_tree_stats("/nonexistent-f221", &files, &bytes), "missing path fails");
    snprintf(q, sizeof q, "rm -rf %s", dir); if (system(q)) {}

    printf("%d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
