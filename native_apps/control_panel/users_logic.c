/* users_logic.c - see users_logic.h */
#include "users_logic.h"
#include <string.h>

bool users_parse_status(const char *s, UsersStatus *o) {
    memset(o, 0, sizeof *o);
    if (!s || !strstr(s, "root=") || !strstr(s, "user=") || !strstr(s, "admin=") || !strstr(s, "firstboot=")) return false;
    o->valid = true;
    o->root_set = strstr(s, "root=set") != NULL;
    o->user_set = strstr(s, "user=set") != NULL;
    o->admin = strstr(s, "admin=on") != NULL;
    o->firstboot = strstr(s, "firstboot=yes") != NULL;
    o->defpw = strstr(s, "defpw=yes") != NULL;
    return true;
}

const char *const *users_firstboot_argv(FirstBootChoice c) {
    static const char *const admin_on[] = { "admin-mode-set", "on", NULL };
    return c == FB_CHOICE_ADMIN_MODE ? admin_on : NULL;
}

bool users_firstboot_finished(const char *status_line) {
    UsersStatus st;
    return users_parse_status(status_line, &st) && !st.firstboot;
}

bool users_security_off(const UsersStatus *s) {
    return s && s->valid && !s->root_set;
}
