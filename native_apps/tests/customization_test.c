/*
 * customization_test — common/customization.c: the launcher title kept in
 * customization.conf, and the rewrite that must not damage the other lines.
 *
 * Reading: the launcher_title value decides when present and non-empty after
 * trimming; a missing file, a missing key, an empty or blank value, or a control
 * character falls back to product_name().  One pair of quotes and a trailing CR
 * are stripped; an over-long hand-written value is cut to CUSTOM_TITLE_MAX.
 * Writing: the setter trims, rejects control characters and an over-long value
 * (file untouched), an empty value removes the key, and every other line of the
 * file, unknown keys and comments included, survives byte for byte.
 *
 * Build/run from native_apps/:
 *   gcc -Wall -I common tests/customization_test.c common/customization.c common/product.c -o /tmp/t && /tmp/t
 */
#include "customization.h"
#include "product.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, total;
#define CHECK(c, ...) do { total++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static char dir[] = "/tmp/customization_test_XXXXXX";
static char path[256];

static void put(const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror("fopen"); exit(2); }
    fputs(content, f);
    fclose(f);
}

static const char *slurp(void) {
    static char buf[4096];
    FILE *f = fopen(path, "rb");
    size_t n = 0;
    if (f) { n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); }
    buf[n] = '\0';
    return f ? buf : NULL;
}

static void title_is(const char *what, const char *content, const char *want) {
    put(content);
    const char *got = customization_launcher_title_from(path);
    CHECK(strcmp(got, want) == 0, "%s: got \"%s\", want \"%s\"", what, got, want);
}

static void file_is(const char *what, const char *want) {
    const char *got = slurp();
    CHECK(got && strcmp(got, want) == 0, "%s: got \"%s\", want \"%s\"", what, got ? got : "(missing)", want);
}

int main(void) {
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(path, sizeof(path), "%s/customization.conf", dir);
    const char *def = product_name();
    char longv[80];

    /* Reading */
    unlink(path);
    CHECK(strcmp(customization_launcher_title_from(path), def) == 0, "missing file gives the product name");
    CHECK(strcmp(customization_launcher_title_from(NULL), def) == 0, "NULL path gives the product name");
    CHECK(!customization_title_is_set_in(path), "missing file is not a custom title");
    title_is("empty file",       "", def);
    title_is("other key only",   "light_mode=1\n", def);
    title_is("empty value",      "launcher_title=\n", def);
    title_is("blank value",      "launcher_title=   \t \n", def);
    title_is("empty quotes",     "launcher_title=\"\"\n", def);
    title_is("blank in quotes",  "launcher_title=\"   \"\n", def);
    title_is("value",            "launcher_title=My Box\n", "My Box");
    title_is("no trailing nl",   "launcher_title=My Box", "My Box");
    title_is("CRLF",             "launcher_title=My Box\r\n", "My Box");
    title_is("double quoted",    "launcher_title=\"My Box\"\n", "My Box");
    title_is("single quoted",    "launcher_title='My Box'\n", "My Box");
    title_is("quoted + CR",      "launcher_title=\"My Box\"\r\n", "My Box");
    title_is("inner blanks kept","launcher_title=A  B\n", "A  B");
    title_is("padded",           "launcher_title=  Pad \t\n", "Pad");
    title_is("mismatched quotes","launcher_title=\"Odd'\n", "\"Odd'");
    title_is("after other keys", "a=1\nlauncher_title=Late\nb=2\n", "Late");
    title_is("first line wins",  "launcher_title=One\nlauncher_title=Two\n", "One");
    title_is("first empty wins", "launcher_title=\nlauncher_title=Two\n", def);
    title_is("prefix key",       "launcher_title_x=No\n", def);
    title_is("longer key",       "xlauncher_title=No\n", def);
    title_is("commented",        "#launcher_title=No\n", def);
    title_is("indented key",     " launcher_title=No\n", def);
    title_is("control char",     "launcher_title=A\001B\n", def);
    CHECK(customization_title_is_set_in(path) == 0, "control char value is not a custom title");
    put("launcher_title=Hello\n");
    CHECK(customization_title_is_set_in(path) == 1, "set title is reported set");

    /* Too long on read: cut, never overrun, never mistaken for empty. */
    memset(longv, 'x', 60); longv[60] = '\0';
    {
        char c[160];
        snprintf(c, sizeof(c), "launcher_title=%s\n", longv);
        put(c);
        const char *got = customization_launcher_title_from(path);
        CHECK(strlen(got) == CUSTOM_TITLE_MAX && got[0] == 'x', "long value cut to %d, got %zu", CUSTOM_TITLE_MAX, strlen(got));
    }
    /* Exactly the limit passes whole. */
    {
        char c[160], v[CUSTOM_TITLE_MAX + 1];
        memset(v, 'y', CUSTOM_TITLE_MAX); v[CUSTOM_TITLE_MAX] = '\0';
        snprintf(c, sizeof(c), "launcher_title=%s\n", v);
        title_is("exactly the limit", c, v);
    }
    /* Never longer than the buffer even when the default is: product_name() is at most 63. */
    CHECK(strlen(customization_launcher_title_from(path)) <= CUSTOM_TITLE_MAX, "result never exceeds the limit");

    /* Reader does not cache: change the file, ask again. */
    put("launcher_title=First\n");
    CHECK(strcmp(customization_launcher_title_from(path), "First") == 0, "first read");
    put("launcher_title=Second\n");
    CHECK(strcmp(customization_launcher_title_from(path), "Second") == 0, "second read sees the new file");
    unlink(path);
    CHECK(strcmp(customization_launcher_title_from(path), def) == 0, "a removed file reads as default again");

    /* Writing: creates the file, and the parent directory. */
    {
        char deep[300];
        snprintf(deep, sizeof(deep), "%s/data/customization.conf", dir);
        CHECK(customization_set_title_in(deep, "Fresh") == CUSTOM_OK, "set creates the parent directory");
        CHECK(strcmp(customization_launcher_title_from(deep), "Fresh") == 0, "set in a new directory reads back");
        unlink(deep);
        snprintf(deep, sizeof(deep), "%s/data", dir);
        rmdir(deep);
    }
    unlink(path);
    CHECK(customization_set_title_in(path, "  Spaced Out \r\n") == CUSTOM_OK, "set trims and succeeds");
    file_is("set into a missing file", "launcher_title=Spaced Out\n");

    /* Rewriting keeps everything it does not own. */
    put("# colours\nmode=dark\nlauncher_title=Old\nicons=big\n");
    CHECK(customization_set_title_in(path, "New") == CUSTOM_OK, "replace");
    file_is("replace in place, order kept", "# colours\nmode=dark\nlauncher_title=New\nicons=big\n");
    put("mode=dark\nicons=big");
    CHECK(customization_set_title_in(path, "Added") == CUSTOM_OK, "append");
    file_is("append after an unterminated last line", "mode=dark\nicons=big\nlauncher_title=Added\n");
    put("a=1\nlauncher_title=One\nb=2\nlauncher_title=Two\nc=3\n");
    CHECK(customization_set_title_in(path, "Only") == CUSTOM_OK, "replace with repeats");
    file_is("repeats collapse to one", "a=1\nlauncher_title=Only\nb=2\nc=3\n");
    put("a=1\n\n# note\n  odd  =  spaced \nlauncher_titlex=keep\nb=2\n");
    CHECK(customization_set_title_in(path, "T") == CUSTOM_OK, "append beside odd lines");
    file_is("odd lines survive", "a=1\n\n# note\n  odd  =  spaced \nlauncher_titlex=keep\nb=2\nlauncher_title=T\n");

    /* Reset removes only launcher_title. */
    put("mode=dark\nlauncher_title=Gone\nicons=big\nlauncher_titlex=keep\n");
    CHECK(customization_clear_title_in(path) == CUSTOM_OK, "clear");
    file_is("clear removes only the title", "mode=dark\nicons=big\nlauncher_titlex=keep\n");
    CHECK(strcmp(customization_launcher_title_from(path), def) == 0, "after clear the default shows");
    CHECK(customization_clear_title_in(path) == CUSTOM_OK, "clear when absent is fine");
    file_is("clear when absent changes nothing", "mode=dark\nicons=big\nlauncher_titlex=keep\n");
    unlink(path);
    CHECK(customization_clear_title_in(path) == CUSTOM_OK, "clear with no file is fine");

    /* An empty or blank value is a reset. */
    put("mode=dark\nlauncher_title=Was\n");
    CHECK(customization_set_title_in(path, "   ") == CUSTOM_OK, "blank set");
    file_is("blank value removes the key", "mode=dark\n");
    CHECK(customization_set_title_in(path, NULL) == CUSTOM_OK, "NULL set");

    /* Rejections leave the file alone. */
    put("mode=dark\nlauncher_title=Keep\n");
    CHECK(customization_set_title_in(path, "A\001B") == CUSTOM_ERR_CHARS, "control character rejected");
    CHECK(customization_set_title_in(path, "A\tB") == CUSTOM_ERR_CHARS, "inner tab rejected");
    CHECK(customization_set_title_in(path, "A\nB") == CUSTOM_ERR_CHARS, "inner newline rejected");
    CHECK(customization_set_title_in(path, "A\x7f") == CUSTOM_ERR_CHARS, "DEL rejected");
    CHECK(customization_set_title_in(path, longv) == CUSTOM_ERR_LONG, "too long rejected");
    {
        char v[CUSTOM_TITLE_MAX + 2];
        memset(v, 'z', CUSTOM_TITLE_MAX + 1); v[CUSTOM_TITLE_MAX + 1] = '\0';
        CHECK(customization_set_title_in(path, v) == CUSTOM_ERR_LONG, "limit + 1 rejected");
        v[CUSTOM_TITLE_MAX] = '\0';
        CHECK(customization_set_title_in(path, v) == CUSTOM_OK, "exactly the limit accepted");
        CHECK(strlen(customization_launcher_title_from(path)) == CUSTOM_TITLE_MAX, "limit-length title reads back whole");
    }
    put("mode=dark\nlauncher_title=Keep\n");
    customization_set_title_in(path, "A\001B");
    file_is("rejected set left the file", "mode=dark\nlauncher_title=Keep\n");
    CHECK(customization_set_title_in("/nonexistent_dir_x/y/customization.conf", "T") == CUSTOM_ERR_IO, "unwritable path fails");
    CHECK(customization_write_key_in(path, "bad key", "v") == CUSTOM_ERR_CHARS, "key with a blank rejected");
    CHECK(customization_write_key_in(path, "a=b", "v") == CUSTOM_ERR_CHARS, "key with '=' rejected");
    CHECK(customization_write_key_in(path, "", "v") == CUSTOM_ERR_CHARS, "empty key rejected");

    /* The general writer, for later keys. */
    put("launcher_title=Mine\n");
    CHECK(customization_write_key_in(path, "mode", "dark") == CUSTOM_OK, "other key set");
    file_is("other key appended, title kept", "launcher_title=Mine\nmode=dark\n");
    CHECK(customization_write_key_in(path, "mode", NULL) == CUSTOM_OK, "other key removed");
    file_is("other key removed, title kept", "launcher_title=Mine\n");

    /* No temp file is left behind. */
    {
        char cmd[400];
        snprintf(cmd, sizeof(cmd), "ls %s | grep -c tmp > /dev/null", dir);
        CHECK(system(cmd) != 0, "no .tmp file left in the directory");
    }

    /* The default is the product name, and the real path's reader is never NULL/empty. */
    CHECK(customization_launcher_title() && *customization_launcher_title(), "customization_launcher_title() non-empty");

    unlink(path);
    rmdir(dir);
    printf("customization_test: %d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
