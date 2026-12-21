/* profiles_logic.c - see profiles_logic.h */
#include "profiles_logic.h"
#include "../common/profiles.h"
#include <string.h>

ProfAuth profiles_edit_auth(ProfEdit what, bool target_is_own) {
    if (what == PROF_EDIT_KIND) return PROF_AUTH_PARENT;
    return target_is_own ? PROF_AUTH_NONE : PROF_AUTH_PARENT;
}

ProfAuth profiles_add_auth(void) { return PROF_AUTH_ROOT; }
ProfAuth profiles_delete_auth(void) { return PROF_AUTH_ROOT; }

int profiles_delete_check(int count, const char *target_id, const char *active_id) {
    if (!target_id || !*target_id) return PROFILES_E_NOT_FOUND;
    if (active_id && strcmp(target_id, active_id) == 0) return PROFILES_E_ACTIVE;
    if (count <= 1) return PROFILES_E_LAST;
    return 0;
}

int profiles_add_check(int count) { return count >= PROFILES_MAX ? PROFILES_E_FULL : 0; }

bool profiles_admin_ops_enabled(bool root_set) { return root_set; }
