/* Host test for common/term_mode.h.
 * Build: gcc -Wall -Wextra -I common -o /tmp/term_mode_test tests/term_mode_test.c */
#include <stdio.h>
#include <string.h>
#include "../common/term_mode.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    char b[64];
    term_pick_shell("/bin/ash", b, sizeof b);  CHECK(!strcmp(b, "/bin/ash"));
    term_pick_shell("", b, sizeof b);          CHECK(!strcmp(b, "/bin/sh"));
    term_pick_shell(NULL, b, sizeof b);        CHECK(!strcmp(b, "/bin/sh"));
    term_pick_shell("sh", b, sizeof b);        CHECK(!strcmp(b, "/bin/sh"));
    term_pick_home("/home/u", "/x", b, sizeof b);  CHECK(!strcmp(b, "/home/u"));
    term_pick_home("", "/x", b, sizeof b);         CHECK(!strcmp(b, "/x"));
    term_pick_home(NULL, NULL, b, sizeof b);       CHECK(!strcmp(b, "/"));
    term_pick_home("rel", "rel2", b, sizeof b);    CHECK(!strcmp(b, "/"));
    term_login_argv0("/bin/ash", b, sizeof b);     CHECK(!strcmp(b, "-ash"));
    term_login_argv0("sh", b, sizeof b);           CHECK(!strcmp(b, "-sh"));
    CHECK(term_admin_mode("root=set user=set admin=on firstboot=no\n") == 1);
    CHECK(term_admin_mode("root=set user=set admin=off firstboot=no\n") == 0);
    CHECK(term_admin_mode("admin=on") == 1);
    CHECK(term_admin_mode("root=set\n") == -1);
    CHECK(term_admin_mode("xadmin=on\n") == -1);
    CHECK(term_admin_mode("admin=maybe\n") == -1);
    CHECK(term_admin_mode(NULL) == -1);
    CHECK(term_root_retry(2, 0) == 1);
    CHECK(term_root_retry(2, 1) == 0);
    CHECK(term_root_retry(0, 0) == 0);
    CHECK(term_root_retry(1, 0) == 0);
    CHECK(term_choice_move(0, 1) == 1 && term_choice_move(1, 1) == 0);
    CHECK(term_choice_move(0, -1) == 1 && term_choice_move(1, -1) == 0);
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("term_mode_test: all passed\n");
    return 0;
}
