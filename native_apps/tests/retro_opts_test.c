/* Host-side regression for retro/retro_opts.h: the per-game options table, value cycling and the
 * .opt line rewrite.  Cases: lookup by core (Flycast has rows, another core none), cycling both
 * ways with wrap and an unlisted current value, rewrite of an existing key in both file forms,
 * other lines and comments kept byte for byte, duplicates collapsed, a missing key appended, a file
 * without a final newline, an empty file, a too-small output refused.
 *
 * Build (WSL): gcc -Wall -Wextra -fsanitize=address,undefined -I retro tests/retro_opts_test.c -o /tmp/retro_opts_test && /tmp/retro_opts_test */
#include "retro_opts.h"
#include <stdio.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void rw(const char *in, const char *k, const char *v, const char *want)
{
    char out[512];
    size_t n = retro_opt_rewrite(in, strlen(in), k, v, out, sizeof out);
    CHECK(n == strlen(want) && !strcmp(out, want), "rewrite(\"%s\",%s=%s) gave \"%s\" want \"%s\"", in, k, v, out, want);
}

int main(void)
{
    char b[48];
    const struct retro_opt_row *r = retro_opt_nth("flycast", 0);
    CHECK(retro_opt_count("flycast") == 3, "flycast rows %d", retro_opt_count("flycast"));
    CHECK(retro_opt_count("snes9x") == 0 && !retro_opt_nth("snes9x", 0), "other core has rows");
    CHECK(r && !strcmp(r->key, "reicast_frame_skipping"), "row 0 key");
    CHECK(!retro_opt_nth("flycast", 3), "row 3 exists");
    CHECK(retro_opt_count("dosbox_pure") == 5, "dosbox_pure rows %d", retro_opt_count("dosbox_pure"));
    CHECK(!retro_opt_nth("dosbox_pure", 5), "dosbox_pure row 5 exists");
    { const struct retro_opt_row *d0 = retro_opt_nth("dosbox_pure", 0);
      CHECK(d0 && !strcmp(d0->key, "dosbox_pure_cycles") && !d0->restart, "dosbox row 0 key/restart");
      CHECK(!strcmp(retro_opt_cycle(d0, "auto", 1, b, sizeof b), "max"), "cycles auto -> max");
      CHECK(!strcmp(retro_opt_cycle(d0, "auto", -1, b, sizeof b), "77000"), "cycles auto back wraps to 77000");
      const struct retro_opt_row *d2 = retro_opt_nth("dosbox_pure", 2);
      CHECK(d2 && !strcmp(d2->key, "dosbox_pure_memory_size") && d2->restart, "dosbox memory row restart");
      CHECK(!strcmp(retro_opt_cycle(d2, "16", 1, b, sizeof b), "32"), "memory 16 -> 32"); }
    CHECK(retro_opt_count("ppsspp") == 5, "ppsspp rows %d", retro_opt_count("ppsspp"));
    CHECK(!retro_opt_nth("ppsspp", 5), "ppsspp row 5 exists");
    { const struct retro_opt_row *p0 = retro_opt_nth("ppsspp", 0), *p3 = retro_opt_nth("ppsspp", 3);
      CHECK(p0 && !strcmp(p0->key, "ppsspp_internal_resolution"), "ppsspp row 0 key");
      CHECK(!strcmp(retro_opt_cycle(p0, "960x544", 1, b, sizeof b), "1440x816"), "ppsspp 2x -> 3x");
      CHECK(p3 && !strcmp(p3->key, "ppsspp_cpu_core") && p3->restart, "ppsspp cpu core row restart");
      CHECK(!strcmp(retro_opt_cycle(p3, "JIT", 1, b, sizeof b), "IR JIT"), "JIT -> IR JIT (value with a space)");
      CHECK(!strcmp(retro_opt_cycle(p3, "Interpreter", 1, b, sizeof b), "JIT"), "Interpreter wraps to JIT");
      CHECK(!strcmp(retro_opt_cycle(retro_opt_nth("ppsspp", 1), "8", 1, b, sizeof b), "disabled"), "ppsspp frameskip 8 wraps"); }
    rw("ppsspp_cpu_core=JIT\n", "ppsspp_cpu_core", "IR JIT", "ppsspp_cpu_core=IR JIT\n");

    CHECK(!strcmp(retro_opt_cycle(r, "disabled", 1, b, sizeof b), "1"), "disabled -> 1");
    CHECK(!strcmp(retro_opt_cycle(r, "6", 1, b, sizeof b), "disabled"), "6 wraps to disabled");
    CHECK(!strcmp(retro_opt_cycle(r, "disabled", -1, b, sizeof b), "6"), "disabled back wraps to 6");
    CHECK(!strcmp(retro_opt_cycle(r, "3", -1, b, sizeof b), "2"), "3 back -> 2");
    CHECK(!strcmp(retro_opt_cycle(r, "7", 1, b, sizeof b), "disabled"), "unlisted -> first");
    CHECK(!strcmp(retro_opt_cycle(r, NULL, -1, b, sizeof b), "disabled"), "NULL -> first");
    CHECK(!strcmp(retro_opt_cycle(r, "1", 1, b, 2), "2"), "tiny buffer");

    rw("", "k", "1", "k=1\n");
    rw("a=b\n", "k", "1", "a=b\nk=1\n");
    rw("a=b", "k", "1", "a=b\nk=1\n");
    rw("# note\nk=disabled\na=b\n", "k", "2", "# note\nk=2\na=b\n");
    rw("k = \"3\"\n", "k", "4", "k=4\n");
    rw("k=1\na=b\nk=2\n", "k", "5", "k=5\na=b\n");
    rw("kk=1\nk2=2\n", "k", "6", "kk=1\nk2=2\nk=6\n");
    rw("  k=1\n", "k", "7", "k=7\n");
    { char small[8]; CHECK(retro_opt_rewrite("a=b\n", 4, "key", "value", small, sizeof small) == 0, "small output accepted"); }

    printf("%s: %d checks, %d failures\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
