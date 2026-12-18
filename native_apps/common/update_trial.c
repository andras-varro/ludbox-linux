/* update_trial.c — see update_trial.h. */
#include "common/update_trial.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define TRIAL_DEFAULT_DIR "/opt/arca/update-trial"
static char trial_dir[256] = TRIAL_DEFAULT_DIR;

static const struct { const char *word; UpdateTrialState state; } words[] = {
    { "installing",    TRIAL_INSTALLING },
    { "pending",       TRIAL_PENDING },
    { "trial-passed",  TRIAL_PASSED },
    { "kept",          TRIAL_KEPT },
    { "reverted",      TRIAL_REVERTED },
    { "revert-failed", TRIAL_REVERT_FAILED },
};

static bool is_trim(char c) { return c == '\n' || c == '\r' || c == ' ' || c == '\t'; }

UpdateTrialState update_trial_parse(const char *text) {
    if (!text) return TRIAL_NONE;
    size_t len = strlen(text);
    while (len > 0 && is_trim(text[len - 1])) len--;
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (strlen(words[i].word) == len && strncmp(text, words[i].word, len) == 0)
            return words[i].state;
    return TRIAL_NONE;
}

int update_trial_read_line(const char *path, char *buf, size_t n) {
    if (n == 0) return -1;
    buf[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, (int)n, f)) buf[0] = '\0';
    fclose(f);
    size_t len = strlen(buf);
    while (len > 0 && is_trim(buf[len - 1])) buf[--len] = '\0';
    return (int)len;
}

void update_trial_set_dir(const char *dir) {
    snprintf(trial_dir, sizeof trial_dir, "%s", dir ? dir : TRIAL_DEFAULT_DIR);
}

static void trial_path(char *out, size_t n, const char *name) {
    snprintf(out, n, "%s/%s", trial_dir, name);
}

UpdateTrialState update_trial_read(void) {
    char path[300], line[64];
    trial_path(path, sizeof path, "state");
    if (update_trial_read_line(path, line, sizeof line) < 0) return TRIAL_NONE;
    return update_trial_parse(line);
}

bool update_trial_read_notice(char *buf, size_t n) {
    char path[300];
    trial_path(path, sizeof path, "revert-notice");
    return update_trial_read_line(path, buf, n) > 0;
}

bool update_trial_remove_notice(void) {
    char path[300];
    trial_path(path, sizeof path, "revert-notice");
    return unlink(path) == 0 || access(path, F_OK) != 0;
}

bool update_trial_banner_wanted(UpdateTrialState s) { return s == TRIAL_PASSED; }
bool update_trial_keep_wanted(UpdateTrialState s)   { return s == TRIAL_PASSED; }

void update_trial_wrap(char *s, int cols) {
    if (!s || cols < 1) return;
    char *line = s, *last_sp = NULL;
    for (char *p = s; *p; p++) {
        if (*p == '\n') { line = p + 1; last_sp = NULL; continue; }
        if (*p == ' ') last_sp = p;
        if (p - line >= cols && last_sp) { *last_sp = '\n'; line = last_sp + 1; last_sp = NULL; }
    }
}

bool update_keep_bootloader_pending(const char *status_text) {
    if (!status_text) return false;
    static const char want[] = "bootloader=pending";
    const size_t wn = sizeof want - 1;
    for (const char *p = status_text; *p; ) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
        if (n == wn && strncmp(p, want, wn) == 0) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

const char *update_keep_command(bool pending, UpdateBlChoice choice) {
    if (!pending) return "/usr/sbin/arca-update keep";
    if (choice == BLC_YES) return "/usr/sbin/arca-update keep --bootloader=yes";
    if (choice == BLC_NO)  return "/usr/sbin/arca-update keep --bootloader=no";
    return NULL;
}

UpdateKeepAction update_keep_outcome(int exit_code) {
    if (exit_code == 0) return KEEP_REBOOT;
    if (exit_code == 12) return KEEP_REBOOT_WARN;
    return KEEP_FAILED;
}

int update_keep_priv_argv(bool pending, UpdateBlChoice choice, const char *av[6]) {
    int n = 0;
    av[n++] = "arca_priv";   /* argv[0]; the caller execs ARCA_PRIV_PATH */
    av[n++] = "update";
    av[n++] = "keep";
    if (pending) {
        if (choice == BLC_YES)      av[n++] = "--bootloader=yes";
        else if (choice == BLC_NO)  av[n++] = "--bootloader=no";
        else                        return -1;   /* cancelled: nothing kept */
    }
    av[n] = NULL;
    return n;
}
