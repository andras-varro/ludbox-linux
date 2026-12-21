/* profiles_logic.c - see profiles_logic.h */
#include "profiles_logic.h"
#include "../common/profiles.h"
#include <stdio.h>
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

ProfAuth profiles_parent_auth(bool parent_pin_set, bool root_set, bool restricted_exists) {
    (void)root_set;
    if (parent_pin_set) return PROF_AUTH_PARENT_PIN;
    return restricted_exists ? PROF_AUTH_ROOT : PROF_AUTH_NONE;
}

ProfAuth profiles_resolve_auth(ProfAuth need, bool parent_pin_set, bool restricted_exists) {
    if (need != PROF_AUTH_PARENT) return need;
    return profiles_parent_auth(parent_pin_set, true, restricted_exists);
}

ProfAuth profiles_parent_pin_change_auth(bool parent_pin_set) {
    return parent_pin_set ? PROF_AUTH_PARENT_PIN : PROF_AUTH_ROOT;
}
ProfAuth profiles_parent_pin_reset_auth(void) { return PROF_AUTH_ROOT; }
ProfAuth profiles_own_pin_auth(bool own_pin_set) { return own_pin_set ? PROF_AUTH_PROFILE_PIN : PROF_AUTH_NONE; }

ProfAuth profiles_pin_edit_auth(bool target_is_own, bool target_pin_set) {
    return target_is_own ? profiles_own_pin_auth(target_pin_set) : PROF_AUTH_PARENT;
}

int profiles_unprotected(const ProfileRegistry *reg, const bool *has_pin, int *idx, int max) {
    bool restricted = false;
    int n = 0;
    for (int i = 0; i < reg->count; i++) if (reg->p[i].kind == PROFILE_RESTRICTED) restricted = true;
    if (!restricted) return 0;
    for (int i = 0; i < reg->count && n < max; i++)
        if (reg->p[i].kind == PROFILE_NORMAL && !has_pin[i]) idx[n++] = i;
    return n;
}

/* The text of the first k names after the prefix, with the "+N MORE" tail when k < n. */
static void unprotected_join(const ProfileRegistry *reg, const int *idx, int n, int k, char *out, size_t cap) {
    size_t len = (size_t)snprintf(out, cap, "NO PIN: ");
    for (int i = 0; i < k && len < cap; i++)
        len += (size_t)snprintf(out + len, cap - len, "%s%s", i ? ", " : "", reg->p[idx[i]].name);
    if (k < n && len < cap) snprintf(out + len, cap - len, " +%d MORE", n - k);
}

void profiles_unprotected_text(const ProfileRegistry *reg, const int *idx, int n, int max_chars, char *out, size_t cap) {
    if (cap == 0) return;
    out[0] = 0;
    if (n <= 0) return;
    for (int k = n; k >= 1; k--) {
        char buf[256];
        unprotected_join(reg, idx, n, k, buf, sizeof buf);
        if ((int)strlen(buf) <= max_chars || k == 1) {
            snprintf(out, cap, "%.*s", max_chars < 0 ? 0 : max_chars, buf);
            return;
        }
    }
}

bool profiles_add_note_needed(int count) {
    return count <= 0;
}

ProfilesHints profiles_hints(bool helper_ok, bool root_set, bool admin_mode) {
    ProfilesHints h = { false, false, false, false };
    if (!helper_ok) { h.helper_missing = true; return h; }
    h.no_root = !root_set;
    h.add_delete = root_set;
    h.admin_warn = admin_mode;
    return h;
}
