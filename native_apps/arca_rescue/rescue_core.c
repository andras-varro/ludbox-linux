/* rescue_core.c - see rescue_core.h. */
#include "rescue_core.h"
#include <stdio.h>
#include <string.h>

int rescue_exit_for(RescueAction a, int ok)
{
    switch (a) {
    case RESCUE_RETRY:    return RESCUE_EXIT_RETRY;
    case RESCUE_REBOOT:   return ok ? RESCUE_EXIT_REBOOT : -1;
    case RESCUE_POWEROFF: return ok ? RESCUE_EXIT_POWEROFF : -1;
    case RESCUE_ROLLBACK: return ok ? RESCUE_EXIT_ROLLBACK : -1;
    default:              return -1;
    }
}

int rescue_tail(const char *raw, size_t n, int max_lines, char out[][RESCUE_LINE_MAX])
{
    if (!raw || max_lines <= 0) return 0;
    /* Walk back from the end over `max_lines` non-empty lines, then forward copying. */
    size_t start = n;
    int seen = 0;
    size_t end = n;
    while (end > 0 && seen < max_lines) {
        size_t e = end;
        while (e > 0 && (raw[e - 1] == '\n' || raw[e - 1] == '\r')) e--;
        if (e == 0) { end = 0; break; }
        size_t s = e;
        while (s > 0 && raw[s - 1] != '\n') s--;
        start = s;
        end = s;
        seen++;
    }
    if (seen == 0) return 0;
    int count = 0;
    size_t i = start;
    while (i < n && count < max_lines) {
        size_t s = i;
        while (i < n && raw[i] != '\n') i++;
        size_t e = i;
        if (i < n) i++;
        while (e > s && raw[e - 1] == '\r') e--;
        if (e == s) continue;
        char *o = out[count];
        size_t k = 0;
        for (size_t j = s; j < e && k < RESCUE_LINE_MAX - 1; j++) {
            unsigned char c = (unsigned char)raw[j];
            o[k++] = c == '\t' ? ' ' : (c < 0x20 || c >= 0x7f) ? '?' : (char)c;
        }
        o[k] = '\0';
        count++;
    }
    return count;
}

int rescue_shadow_field(const char *shadow, const char *user, char *field, size_t cap)
{
    size_t ul = strlen(user);
    const char *p = shadow;
    while (p && *p) {
        if (strncmp(p, user, ul) == 0 && p[ul] == ':') {
            const char *f = p + ul + 1;
            size_t len = strcspn(f, ":\n");
            if (len >= cap) return -1;
            memcpy(field, f, len);
            field[len] = '\0';
            return 0;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}

int rescue_field_locked(const char *field)
{
    return !field || !*field || field[0] == '!' || field[0] == '*';
}

int rescue_password_ok(const char *field, const char *password,
                       const char *(*crypt_fn)(const char *, const char *))
{
    if (rescue_field_locked(field) || !password || !crypt_fn) return 0;
    const char *h = crypt_fn(password, field);
    return h && strcmp(h, field) == 0;
}

int rescue_reset_launcher(const RescueOps *ops, const char *user, const char *stamp)
{
    struct passwd *pw = ops->lookup(user);
    if (!pw || !pw->pw_dir || pw->pw_dir[0] != '/') return RESCUE_RESET_NO_USER;
    char home[256];
    if (snprintf(home, sizeof home, "%s", pw->pw_dir) >= (int)sizeof home) return RESCUE_RESET_NO_USER;
    if (ops->drop(pw) != 0) return RESCUE_RESET_DROP_FAIL;
    /* From here on the kernel enforces the user's own access on every path. */
    char from[300], to[340];
    if (snprintf(from, sizeof from, "%s/.config/arca/launcher", home) >= (int)sizeof from) return RESCUE_RESET_FAIL;
    if (snprintf(to, sizeof to, "%s.bad-%s", from, stamp) >= (int)sizeof to) return RESCUE_RESET_FAIL;
    if (!ops->exists(from)) return RESCUE_RESET_NOTHING;
    return ops->rename_to(from, to) == 0 ? RESCUE_RESET_OK : RESCUE_RESET_FAIL;
}
