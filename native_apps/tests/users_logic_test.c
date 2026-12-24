/* users_logic_test.c - the Users page's status parse and the first-boot dialog's choices. */
#include "../control_panel/users_logic.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    UsersStatus s;
    CHECK(users_parse_status("root=locked user=locked admin=off firstboot=yes keys=no ukeys=no\n", &s) && s.valid && s.firstboot && !s.root_set && !s.user_set && !s.admin, "L1 fresh image");
    CHECK(users_parse_status("root=set user=set admin=on firstboot=no keys=yes ukeys=yes\n", &s) && s.root_set && s.user_set && s.admin && !s.firstboot, "L2 chosen");
    CHECK(!users_parse_status("root=set user=set admin=on\n", &s) && !s.valid, "L3 incomplete line is invalid");
    CHECK(!users_parse_status(NULL, &s) && !users_parse_status("", &s), "L4 NULL and empty");
    const char *const *a = users_firstboot_argv(FB_CHOICE_ADMIN_MODE);
    CHECK(a && !strcmp(a[0], "admin-mode-set") && !strcmp(a[1], "on") && !a[2], "L5 admin button runs admin-mode-set on");
    CHECK(users_firstboot_argv(FB_CHOICE_ROOT_PASSWORD) == NULL, "L6 password choice is a flow, no argv");
    CHECK(users_firstboot_finished("root=set user=locked admin=off firstboot=no keys=no ukeys=no\n"), "L7 firstboot=no finishes");
    CHECK(!users_firstboot_finished("root=locked user=locked admin=off firstboot=yes keys=no ukeys=no\n"), "L8 firstboot=yes does not");
    CHECK(!users_firstboot_finished("garbage") && !users_firstboot_finished(NULL), "L9 an unreadable answer does not finish");
    CHECK(users_parse_status("root=locked user=locked admin=off firstboot=yes keys=no ukeys=no\n", &s) && users_security_off(&s), "L10 fresh image: security off");
    CHECK(users_parse_status("root=locked user=locked admin=on firstboot=no keys=no ukeys=no\n", &s) && users_security_off(&s), "L11 admin mode, no root password: security off");
    CHECK(users_parse_status("root=set user=locked admin=off firstboot=no keys=no ukeys=no\n", &s) && !users_security_off(&s), "L12 root password set: security on");
    CHECK(users_parse_status("root=set user=locked admin=on firstboot=no keys=no ukeys=no\n", &s) && !users_security_off(&s), "L13 root password set and admin mode: still not off");
    CHECK(!users_security_off(NULL), "L14 NULL is not off");
    { UsersStatus bad; users_parse_status("garbage", &bad); CHECK(!users_security_off(&bad), "L15 an unreadable status claims nothing"); }
    CHECK(users_parse_status("root=set user=set admin=off firstboot=no defpw=yes keys=no ukeys=no\n", &s) && s.defpw, "L16 defpw=yes");
    CHECK(users_parse_status("root=set user=set admin=off firstboot=no defpw=no keys=no ukeys=no\n", &s) && !s.defpw && users_parse_status("root=set user=set admin=off firstboot=no\n", &s) && !s.defpw, "L17 defpw=no or absent");
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("users_logic_test: all passed\n");
    return 0;
}
