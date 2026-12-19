/* Host test for common/term_mode.h.
 * Build: gcc -Wall -Wextra -I common -o /tmp/term_mode_test tests/term_mode_test.c */
#include <stdio.h>
#include <string.h>
#include "../common/term_mode.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    char b[64];
    term_pick_home("/home/u", "/x", b, sizeof b);  CHECK(!strcmp(b, "/home/u"));
    term_pick_home("", "/x", b, sizeof b);         CHECK(!strcmp(b, "/x"));
    term_pick_home(NULL, NULL, b, sizeof b);       CHECK(!strcmp(b, "/"));
    term_pick_home("rel", "rel2", b, sizeof b);    CHECK(!strcmp(b, "/"));
    CHECK(term_admin_mode("root=set user=set admin=on firstboot=no\n") == 1);
    CHECK(term_admin_mode("root=set user=set admin=off firstboot=no\n") == 0);
    CHECK(term_admin_mode("admin=on") == 1);
    CHECK(term_admin_mode("root=set\n") == -1);
    CHECK(term_admin_mode("xadmin=on\n") == -1);
    CHECK(term_admin_mode("admin=maybe\n") == -1);
    CHECK(term_admin_mode(NULL) == -1);
    /* name shape: the same rule the helper's terminal-login verb enforces */
    CHECK(term_name_ok("arca") && term_name_ok("_a-b9") && term_name_ok("a1234567890123456789012345678901"));
    CHECK(!term_name_ok("") && !term_name_ok(NULL) && !term_name_ok("-f") && !term_name_ok("-froot"));
    CHECK(!term_name_ok("Arca") && !term_name_ok("1abc") && !term_name_ok("a12345678901234567890123456789012"));
    CHECK(!term_name_ok("a b") && !term_name_ok("a/b") && !term_name_ok("a;id"));
    /* which verb: root + admin on is the passwordless one, everything else goes through login */
    CHECK(term_login_verb("root", 1) == TERM_VERB_ROOT);
    CHECK(term_login_verb("root", 0) == TERM_VERB_LOGIN);
    CHECK(term_login_verb("root", -1) == TERM_VERB_LOGIN);
    CHECK(term_login_verb("arca", 1) == TERM_VERB_LOGIN);
    CHECK(term_login_verb("arca", 0) == TERM_VERB_LOGIN);
    CHECK(term_login_verb("rootx", 1) == TERM_VERB_LOGIN);
    CHECK(term_login_verb("-f", 1) == TERM_VERB_BAD);
    CHECK(term_login_verb("", 1) == TERM_VERB_BAD);
    CHECK(term_login_verb("Root", 1) == TERM_VERB_BAD);
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("term_mode_test: all passed\n");
    return 0;
}
