/* Host regression for retro_picker/log_rotate.c, the rule that keeps the previous game run's last.log.
 *
 *   cd native_apps && gcc -Wall -Wextra -I retro_picker -o build/retro_log_rotate_test \
 *       tests/retro_log_rotate_test.c retro_picker/log_rotate.c && ./build/retro_log_rotate_test
 *
 *   A  an existing last.log is renamed to last.log.1 and last.log is gone
 *   B  an old last.log.1 is replaced by the newer last.log
 *   C  no last.log: no error, nothing is created
 */
#include "log_rotate.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

/* Returns 1 when the file holds exactly `text`, else 0. */
static int file_is(const char *path, const char *text)
{
    char buf[64] = {0};
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    return n == strlen(text) && memcmp(buf, text, n) == 0;
}

static int exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

int main(void)
{
    char dir[] = "/tmp/retro_log_rotate_XXXXXX";
    if (!mkdtemp(dir)) { printf("FAIL: mkdtemp\n"); return 1; }

    char log[300], old[300];
    snprintf(log, sizeof log, "%s/last.log", dir);
    snprintf(old, sizeof old, "%s/last.log.1", dir);

    /* A: a failed run's log is kept as last.log.1 */
    write_file(log, "A\n");
    log_rotate(log);
    check(file_is(old, "A\n"), "A: last.log.1 holds the previous run's log");
    check(!exists(log), "A: last.log is gone after rotation");

    /* B: an older last.log.1 is replaced */
    write_file(log, "B\n");
    write_file(old, "OLD\n");
    log_rotate(log);
    check(file_is(old, "B\n"), "B: last.log.1 is replaced by the newer log");
    check(!exists(log), "B: last.log is gone after replacing");

    /* C: no last.log at all is not an error and creates nothing */
    errno = 0;
    int rc = log_rotate(log);
    check(rc == 0, "C: rotating with no last.log returns 0");
    check(!exists(log), "C: no last.log is created");

    unlink(old);
    rmdir(dir);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
