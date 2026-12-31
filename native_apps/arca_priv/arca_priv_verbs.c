/* arca_priv_verbs.c - see arca_priv_verbs.h.  Pure: no I/O, no allocation. */
#include "arca_priv_verbs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* wine-launch stems: w-<id> or one of these; all go to the one root-owned entry script <lab>/launch.sh. */
static const char *const WINE_FIXED[] = { "install", "uninstall", "files", "refresh", "add" };

#define IS_ALNUM(c) (((c) >= 'a' && (c) <= 'z') || ((c) >= 'A' && (c) <= 'Z') || ((c) >= '0' && (c) <= '9'))

int priv_stem_ok(const char *s) {
    size_t n = 0;
    if (!s || !*s || s[0] == '-') return 0;
    for (; s[n]; n++)
        if (!(IS_ALNUM(s[n]) || s[n] == '_' || s[n] == '-') || n >= 64) return 0;
    return 1;
}

/* every char of s in [lo..hi]-length and satisfying set ("" chars allowed besides alnum) */
static int word_ok(const char *s, size_t min, size_t max, const char *extra, int allow_digits_letters) {
    size_t n = s ? strlen(s) : 0;
    if (!s || n < min || n > max) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((allow_digits_letters && IS_ALNUM(s[i])) || strchr(extra, s[i]))) return 0;
    return 1;
}

int priv_from_ok(const char *s) {
    if (!s || strncmp(s, "/media/usb", 10) != 0 || strlen(s) > 200) return 0;
    const char *p = s + 10;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') p++;
    while (*p) {
        if (*p++ != '/') return 0;
        const char *c = p;
        while (IS_ALNUM(*p) || *p == '.' || *p == '_' || *p == '-') p++;
        if (p == c || (p - c == 1 && c[0] == '.') || (p - c == 2 && c[0] == '.' && c[1] == '.')) return 0;
    }
    return 1;
}

int priv_wine_exe_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n < 6 || n > 280 || s[0] != '/' || strcasecmp(s + n - 4, ".exe") != 0) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    for (const char *c = s; c; c = strchr(c + 1, '/')) {   /* each component: not empty, ".", ".." */
        size_t l = strcspn(c + 1, "/");
        if (l == 0 || (l == 1 && c[1] == '.') || (l == 2 && c[1] == '.' && c[2] == '.')) return 0;
    }
    return 1;
}

int priv_wine_dir_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n < 2 || n > 280 || s[0] != '/') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    for (const char *c = s; c; c = strchr(c + 1, '/')) {   /* each component: not empty, ".", ".." */
        size_t l = strcspn(c + 1, "/");
        if (c[1] == '\0') break;                            /* one trailing slash */
        if (l == 0 || (l == 1 && c[1] == '.') || (l == 2 && c[1] == '.' && c[2] == '.')) return 0;
    }
    return 1;
}

/* file-write: the whole path is judged lexically here; the helper then walks it without following a link. */
int priv_file_write_path_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    static const char *const deny[] = { "/proc", "/sys", "/dev" };
    if (n < 2 || n >= PRIV_PATH_LEN || s[0] != '/' || s[n - 1] == '/') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    for (const char *c = s; c; c = strchr(c + 1, '/')) {   /* each component: not empty, ".", ".." */
        size_t l = strcspn(c + 1, "/");
        if (c[1] == '\0') break;
        if (l == 0 || (l == 1 && c[1] == '.') || (l == 2 && c[1] == '.' && c[2] == '.')) return 0;
    }
    for (size_t i = 0; i < sizeof deny / sizeof *deny; i++) {
        size_t l = strlen(deny[i]);
        if (strncmp(s, deny[i], l) == 0 && (s[l] == '/' || s[l] == '\0')) return 0;
    }
    return 1;
}

/* A bottle name, the same rule arca-winlab applies: 1..32 of letters, digits, space, _ and -, no leading dash or space, no trailing space. */
int priv_bottle_name_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n < 1 || n > 32 || s[0] == '-' || s[0] == ' ' || s[n - 1] == ' ') return 0;
    for (size_t i = 0; i < n; i++) if (!(IS_ALNUM(s[i]) || s[i] == ' ' || s[i] == '_' || s[i] == '-')) return 0;
    return 1;
}

int priv_wine_name_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n < 1 || n > 64 || s[0] == '-' || s[0] == '.') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f || s[i] == '/') return 0;
    return 1;
}

int priv_cd_image_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n < 6 || n > 280 || s[0] != '/') return 0;
    const char *x = s + n - 4;
    if (strcasecmp(x, ".iso") != 0 && strcasecmp(x, ".udf") != 0 && strcasecmp(x, ".bin") != 0) return 0;
    if (x[-1] == '/') return 0;   /* ".iso" with no stem */
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    for (const char *c = s; c; c = strchr(c + 1, '/')) {
        size_t l = strcspn(c + 1, "/");
        if (l == 0 || (l == 1 && c[1] == '.') || (l == 2 && c[1] == '.' && c[2] == '.')) return 0;
    }
    return 1;
}

static const struct { const char *key, *enums, *charset; size_t min, max; } SETTINGS[] = {
    { "wifi", "on|off", NULL, 0, 0 }, { "screen_mirror", "on|off", NULL, 0, 0 },
    { "screen_mirror_control", "on|off", NULL, 0, 0 }, { "remote_tap", "on|off", NULL, 0, 0 },
    { "bt_keepalive", "on|off", NULL, 0, 0 },
    { "ssh_mode", "off|key|password", NULL, 0, 0 }, { "ssh_root_login", "no|prohibit-password|yes", NULL, 0, 0 },
    { "usb_modules", NULL, "_ -", 0, 128 }, { "update_source", NULL, "._/-", 1, 64 },
    { "update_channel", "stable|beta", NULL, 0, 0 }, { "display_fit", "fit|fill", NULL, 0, 0 },
    { "display_mode", NULL, "", 1, 11 }, { "display_output", NULL, "-", 1, 15 },
};

static int enum_has(const char *list, const char *v) {
    size_t n = strlen(v);
    for (const char *p = list; *p;) {
        const char *e = strchr(p, '|');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && strncmp(p, v, n) == 0) return 1;
        p += l + (e ? 1 : 0);
    }
    return 0;
}

int priv_setting_ok(const char *key, const char *value) {
    if (!key || !value) return 0;
    for (size_t i = 0; i < sizeof SETTINGS / sizeof SETTINGS[0]; i++) {
        if (strcmp(key, SETTINGS[i].key) != 0) continue;
        if (SETTINGS[i].enums) return enum_has(SETTINGS[i].enums, value);
        if (strcmp(key, "usb_modules") == 0) {   /* [a-z0-9_ -]: lower case only */
            size_t n = strlen(value);
            for (size_t k = 0; k < n; k++)
                if (!((value[k] >= 'a' && value[k] <= 'z') || (value[k] >= '0' && value[k] <= '9') || strchr(SETTINGS[i].charset, value[k]))) return 0;
            return n <= SETTINGS[i].max;
        }
        return word_ok(value, SETTINGS[i].min, SETTINGS[i].max, SETTINGS[i].charset, 1);
    }
    return 0;
}

static int digits_ok(const char *s, size_t max) { return word_ok(s, 1, max, "", 0) || 0; }
static int num_ok(const char *s, size_t max) {
    size_t n = s ? strlen(s) : 0;
    if (!n || n > max) return 0;
    for (size_t i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

int priv_wpa_cmd_ok(const char *cmd) {
    static const char *const BARE[] = { "PING", "STATUS", "SCAN", "SCAN_RESULTS", "LIST_NETWORKS", "ADD_NETWORK",
        "DISCONNECT", "RECONNECT", "SAVE_CONFIG" };
    static const char *const IDV[] = { "REMOVE_NETWORK", "ENABLE_NETWORK", "SELECT_NETWORK" };
    static const char *const VARS[] = { "ssid", "psk", "key_mgmt", "scan_ssid", "priority", "proto", "identity", "password", "ieee80211w" };
    (void)digits_ok;
    if (!cmd || strlen(cmd) > 512) return 0;
    for (const char *c = cmd; *c; c++) if ((unsigned char)*c < 0x20 || *c == 0x7f) return 0;
    for (size_t i = 0; i < sizeof BARE / sizeof *BARE; i++) if (strcmp(cmd, BARE[i]) == 0) return 1;
    for (size_t i = 0; i < sizeof IDV / sizeof *IDV; i++) {
        size_t l = strlen(IDV[i]);
        if (strncmp(cmd, IDV[i], l) == 0 && cmd[l] == ' ' && (num_ok(cmd + l + 1, 4) || (i == 1 && strcmp(cmd + l + 1, "all") == 0))) return 1;
    }
    if (strncmp(cmd, "SET_NETWORK ", 12) == 0) {
        const char *p = cmd + 12, *sp = strchr(p, ' ');
        if (!sp || sp - p < 1 || sp - p > 4) return 0;
        for (const char *d = p; d < sp; d++) if (*d < '0' || *d > '9') return 0;
        const char *var = sp + 1, *vs = strchr(var, ' ');
        if (!vs || vs[1] == '\0') return 0;
        for (size_t i = 0; i < sizeof VARS / sizeof *VARS; i++)
            if (strlen(VARS[i]) == (size_t)(vs - var) && strncmp(var, VARS[i], (size_t)(vs - var)) == 0) return 1;
    }
    return 0;
}

static int refuse(PrivPlan *out) {
    memset(out, 0, sizeof *out);
    out->kind = PRIV_REFUSE;
    return -1;
}

static int set_exec(PrivPlan *out, PrivClass cls, const char *path, const char *w1, const char *w2) {
    if (snprintf(out->path, sizeof out->path, "%s", path) >= (int)sizeof out->path) return refuse(out);
    out->kind = PRIV_EXEC;
    out->cls = cls;
    out->argv[0] = out->path;
    out->argv[1] = w1;
    out->argv[2] = w2;
    return 0;
}

/* Fixed-exec verbs: `verb [sub]`, no further words. */
static const struct { const char *verb, *sub; PrivClass cls; const char *path, *w1, *w2; } EXECS[] = {
    { "power", "reboot", PRIV_OPEN, "/sbin/reboot", NULL, NULL },
    { "power", "off", PRIV_OPEN, "/sbin/poweroff", NULL, NULL },
    { "update", "status", PRIV_OPEN, "/usr/sbin/arca-update", "status", NULL },
    { "update", "check", PRIV_OPEN, "/usr/sbin/arca-update", "check", NULL },
    { "update", "preflight", PRIV_OPEN, "/usr/sbin/arca-update", "preflight", NULL },
    { "update", "cancel", PRIV_OPEN, "/usr/sbin/arca-update", "cancel", NULL },
    { "update", "revert", PRIV_ADMIN, "/usr/sbin/arca-update", "revert", NULL },
    { "wine-status", NULL, PRIV_OPEN, "/usr/sbin/arca-update", "component", "status" },
    { "wine-cancel", NULL, PRIV_OPEN, "/usr/sbin/arca-update", "component", "cancel" },
    { "wifi-up", NULL, PRIV_OPEN, "/etc/init.d/wifi", "start", NULL },
    { "wifi-down", NULL, PRIV_OPEN, "/etc/init.d/wifi", "stop", NULL },
    { "wifi-country", NULL, PRIV_OPEN, "/etc/init.d/wifi", "country", NULL },
    { "bt-up", NULL, PRIV_OPEN, "/etc/init.d/bluetooth", "start", NULL },
    { "bt-down", NULL, PRIV_OPEN, "/etc/init.d/bluetooth", "stop", NULL },
    { "usb-mount", NULL, PRIV_OPEN, "/usr/sbin/arca-storage", "mount", NULL },
};

/* arca-update component verbs take more words than the table row holds: filled by the callers. */
static int plan_wine(const char *verb, int argc, char *const argv[], PrivPlan *out) {
    int install = strcmp(verb, "wine-install") == 0;
    if (set_exec(out, PRIV_ADMIN, "/usr/sbin/arca-update", "component", "start") != 0) return -1;
    if (install) {
        out->argv[3] = "install";
        out->argv[4] = "winlab";
        if (argc == 4 && strcmp(argv[2], "--from") == 0 && priv_from_ok(argv[3])) { out->argv[5] = "--from"; out->argv[6] = argv[3]; return 0; }
        return argc == 2 ? 0 : refuse(out);
    }
    if (argc != 2) return refuse(out);
    out->argv[3] = strcmp(verb, "wine-reset") == 0 ? "reset" : "remove";
    out->argv[4] = "winlab";
    return 0;
}

static int plan_apply(int argc, char *const argv[], PrivPlan *out) {
    /* update apply <yes|no|none> [--no-rollback] [--from DIR] */
    if (argc < 4 || !(strcmp(argv[3], "yes") == 0 || strcmp(argv[3], "no") == 0 || strcmp(argv[3], "none") == 0)) return refuse(out);
    if (set_exec(out, PRIV_ADMIN, "/usr/sbin/arca-update", "start", "--backup-done") != 0) return -1;
    out->kind = PRIV_UPDATE_APPLY;
    out->a[0] = argv[3];
    int n = 3, seen_nr = 0, seen_from = 0;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--no-rollback") == 0 && !seen_nr) { out->argv[n++] = "--no-rollback"; seen_nr = 1; }
        else if (strcmp(argv[i], "--from") == 0 && !seen_from && i + 1 < argc && priv_from_ok(argv[i + 1])) {
            out->argv[n++] = "--from"; out->argv[n++] = argv[i + 1]; i++; seen_from = 1;
        } else return refuse(out);
    }
    return 0;
}

int priv_plan(int argc, char *const argv[], PrivPlan *out) {
    memset(out, 0, sizeof *out);
    if (argc < 2 || argc > 16 || !argv || !argv[1]) return refuse(out);
    int wexec = strcmp(argv[1], "wine-exec") == 0;
    for (int i = 1; i < argc; i++) if (!argv[i] || strlen(argv[i]) > (wexec && i == 3 ? PRIV_WINE_CMD_LEN : 300)) return refuse(out);
    const char *verb = argv[1];

    for (size_t i = 0; i < sizeof EXECS / sizeof EXECS[0]; i++) {
        if (strcmp(verb, EXECS[i].verb) != 0) continue;
        if (EXECS[i].sub ? (argc != 3 || strcmp(argv[2], EXECS[i].sub) != 0) : argc != 2) continue;
        if (set_exec(out, EXECS[i].cls, EXECS[i].path, EXECS[i].w1, EXECS[i].w2) != 0) return -1;
        if (strncmp(verb, "wine-", 5) == 0) out->argv[3] = "winlab";
        return 0;
    }
    if (strcmp(verb, "wine-install") == 0 || strcmp(verb, "wine-uninstall") == 0 || strcmp(verb, "wine-reset") == 0)
        return plan_wine(verb, argc, argv, out);
    if (strcmp(verb, "console-graphics") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_CONSOLE_GRAPHICS;
        return 0;
    }
    if (strcmp(verb, "update") == 0 && argc >= 3) {
        if (strcmp(argv[2], "keep") == 0 && argc == 3) {
            if (set_exec(out, PRIV_OPEN, "/usr/sbin/arca-update", "keep", NULL) != 0) return -1;
            out->kind = PRIV_UPDATE_KEEP;
            return 0;
        }
        if (strcmp(argv[2], "notice-ack") == 0 && argc == 3) {
            out->kind = PRIV_UPDATE_NOTICE_ACK; out->cls = PRIV_OPEN;
            return 0;
        }
        if (strcmp(argv[2], "apply") == 0) return plan_apply(argc, argv, out);
        return refuse(out);
    }
    if (strcmp(verb, "wine-launch") == 0) {
        if (argc != 3 || !priv_stem_ok(argv[2])) return refuse(out);
        int wine = strncmp(argv[2], "w-", 2) == 0 && argv[2][2] != '\0';
        for (size_t i = 0; !wine && i < sizeof WINE_FIXED / sizeof *WINE_FIXED; i++) wine = strcmp(argv[2], WINE_FIXED[i]) == 0;
        char p[PRIV_PATH_LEN];
        if (!wine || snprintf(p, sizeof p, "%s/launch.sh", ARCA_WINE_LAB) >= (int)sizeof p) return refuse(out);
        if (set_exec(out, PRIV_LAUNCH_CLASS, p, argv[2], NULL) != 0) return -1;
        out->kind = PRIV_LAUNCH;
        return 0;
    }
    if (strcmp(verb, "wine-remove") == 0) {   /* <w-stem>: delete the added program behind a Wine Cellar tile (launch.sh remove, which checks the stem again) */
        char p[PRIV_PATH_LEN];
        if (argc != 3 || !priv_stem_ok(argv[2]) || strncmp(argv[2], "w-", 2) != 0 || argv[2][2] == '\0' || snprintf(p, sizeof p, "%s/launch.sh", ARCA_WINE_LAB) >= (int)sizeof p) return refuse(out);
        if (set_exec(out, PRIV_LAUNCH_CLASS, p, "remove", argv[2]) != 0) return -1;
        out->kind = PRIV_LAUNCH;
        return 0;
    }
    if (strcmp(verb, "wine-exec") == 0) {   /* <rootdir> <command>: the helper checks the caller is root and the dir */
        if (argc != 4 || argv[2][0] != '/' || strstr(argv[2], "/..") || !argv[3][0]) return refuse(out);
        out->kind = PRIV_WINE_EXEC; out->cls = PRIV_ROOT_ONLY; out->a[0] = argv[2]; out->a[1] = argv[3];
        return 0;
    }
    if (strcmp(verb, "wine-bottle") == 0) {   /* list | switch|new|delete <name> | copy <from> <name> | import </media/usbN/..> <name> */
        const char *op = argc >= 3 ? argv[2] : "";
        int ok = (strcmp(op, "list") == 0 && argc == 3)
              || ((strcmp(op, "switch") == 0 || strcmp(op, "new") == 0 || strcmp(op, "delete") == 0) && argc == 4 && priv_bottle_name_ok(argv[3]))
              || (strcmp(op, "copy") == 0 && argc == 5 && priv_bottle_name_ok(argv[3]) && priv_bottle_name_ok(argv[4]))
              || (strcmp(op, "import") == 0 && argc == 5 && priv_from_ok(argv[3]) && priv_bottle_name_ok(argv[4]));
        if (!ok || set_exec(out, strcmp(op, "delete") == 0 ? PRIV_ADMIN : PRIV_OPEN, "/usr/sbin/arca-winlab", "bottle", op) != 0) return refuse(out);
        out->kind = PRIV_WINE_BOTTLE;
        for (int i = 3; i < argc; i++) out->argv[i] = argv[i];
        return 0;
    }
    if (strcmp(verb, "wine-add") == 0 && argc == 4 && strcmp(argv[2], "ls") == 0) {   /* ls <dir>: the entries of a folder, read as the wine account */
        if (!priv_wine_dir_ok(argv[3]) || set_exec(out, PRIV_OPEN, ARCA_WINE_LAB "/winadd.sh", "ls", NULL) != 0) return refuse(out);
        out->argv[2] = argv[3];
        out->kind = PRIV_WINE_ADD; out->a[0] = argv[3]; out->a[1] = "ls";
        return 0;
    }
    if (strcmp(verb, "wine-add") == 0) {   /* size|add [--file-only] <exe> [<name>] */
        if (argc < 4 || !(strcmp(argv[2], "size") == 0 || strcmp(argv[2], "add") == 0)) return refuse(out);
        int i = 3 + (strcmp(argv[3], "--file-only") == 0);
        if (i >= argc || !priv_wine_exe_ok(argv[i]) || argc > i + 2 || (argc == i + 2 && !priv_wine_name_ok(argv[i + 1]))) return refuse(out);
        if (set_exec(out, PRIV_OPEN, ARCA_WINE_LAB "/winadd.sh", argv[2], NULL) != 0) return refuse(out);
        for (int k = 3; k < argc; k++) out->argv[k - 1] = argv[k];
        out->kind = PRIV_WINE_ADD; out->a[0] = argv[i];
        return 0;
    }
    if (strcmp(verb, "wifi-ctl") == 0 || strcmp(verb, "wifi-events") == 0) {
        int events = strcmp(verb, "wifi-events") == 0;
        const char *i = argc == 3 ? argv[2] : "";
        size_t n = strlen(i);
        if (argc != 3 || n < 1 || n > 15 || !(i[0] >= 'a' && i[0] <= 'z')) return refuse(out);
        for (size_t k = 0; k < n; k++) if (!((i[k] >= 'a' && i[k] <= 'z') || (i[k] >= '0' && i[k] <= '9'))) return refuse(out);
        out->kind = events ? PRIV_WIFI_EVENTS : PRIV_WIFI_CTL; out->cls = PRIV_OPEN; out->needs_stdin = !events; out->a[0] = i;
        return 0;
    }
    if (strcmp(verb, "auth-check") == 0) {   /* [either]: "either" also accepts the default user's own current password (never the image default) */
        int either = argc == 3 && strcmp(argv[2], "either") == 0;
        if (argc != 2 && !either) return refuse(out);
        out->kind = PRIV_AUTH_CHECK; out->cls = PRIV_ADMIN; out->a[1] = either ? "either" : NULL;
        return 0;
    }
    if (strcmp(verb, "users-status") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_USERS_STATUS; out->cls = PRIV_OPEN;
        return 0;
    }
    if (strcmp(verb, "kill-foreground") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_KILL_FOREGROUND; out->cls = PRIV_OPEN;
        return 0;
    }
    if (strcmp(verb, "led") == 0) {
        if (argc != 3 || !num_ok(argv[2], 3) || atoi(argv[2]) > 100) return refuse(out);
        out->kind = PRIV_LED; out->cls = PRIV_OPEN; out->a[0] = argv[2];
        return 0;
    }
    if (strcmp(verb, "cd-mount") == 0) {
        if (argc != 3 || !priv_cd_image_ok(argv[2])) return refuse(out);
        out->kind = PRIV_CD_MOUNT; out->cls = PRIV_OPEN; out->a[0] = argv[2];
        return 0;
    }
    if (strcmp(verb, "file-write") == 0) {   /* the write-back of a sudoedit-style edit: the caller's copy replaces one existing root-owned file */
        if (argc != 3 || !priv_file_write_path_ok(argv[2])) return refuse(out);
        out->kind = PRIV_FILE_WRITE; out->cls = PRIV_ADMIN; out->needs_stdin = 1; out->a[0] = argv[2];
        return 0;
    }
    if (strcmp(verb, "cd-umount") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_CD_UMOUNT; out->cls = PRIV_OPEN;
        return 0;
    }
    if (strcmp(verb, "usb-eject") == 0) {
        const char *m = argc == 3 ? argv[2] : "/media/usb0";
        if (argc > 3 || strncmp(m, "/media/usb", 10) != 0 || !num_ok(m + 10, 3)) return refuse(out);
        return set_exec(out, PRIV_OPEN, "/usr/sbin/arca-storage", "eject", argc == 3 ? argv[2] : NULL);
    }
    if (strcmp(verb, "setting-set") == 0) {
        if (argc != 4 || !priv_setting_ok(argv[2], argv[3])) return refuse(out);
        /* bt_keepalive is a comfort switch for a Bluetooth speaker (on|off only): no admin password, like the other
         * Audio page settings, which live in the user file. */
        out->kind = PRIV_SETTING_SET; out->cls = strcmp(argv[2], "bt_keepalive") == 0 ? PRIV_OPEN : PRIV_ADMIN;
        out->a[0] = argv[2]; out->a[1] = argv[3];
        return 0;
    }
    if (strcmp(verb, "remote-tap-enable") == 0) {
        if (argc != 3 || !priv_setting_ok("remote_tap", argv[2])) return refuse(out);
        out->kind = PRIV_SETTING_SET; out->cls = PRIV_DEBUG; out->a[0] = "remote_tap"; out->a[1] = argv[2];
        return 0;
    }
    if (strcmp(verb, "mirror-enable") == 0) {
        if (argc != 3 || !(strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0 || strcmp(argv[2], "restart") == 0)) return refuse(out);
        return set_exec(out, PRIV_DEBUG, "/etc/init.d/screen-mirror", strcmp(argv[2], "on") == 0 ? "start" : strcmp(argv[2], "off") == 0 ? "stop" : "restart", NULL);
    }
    if (strcmp(verb, "users-passwd") == 0) {   /* root|user, and for user an optional "either": the current password may be the default user's own */
        int either = argc == 4 && strcmp(argv[2], "user") == 0 && strcmp(argv[3], "either") == 0;
        if (!either && (argc != 3 || !(strcmp(argv[2], "root") == 0 || strcmp(argv[2], "user") == 0))) return refuse(out);
        out->kind = PRIV_USERS_PASSWD; out->cls = PRIV_ADMIN; out->a[0] = argv[2]; out->a[1] = either ? "either" : NULL;
        return 0;
    }
    if (strcmp(verb, "admin-mode-set") == 0) {
        if (argc != 3 || !(strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) return refuse(out);
        out->kind = PRIV_ADMIN_MODE_SET; out->cls = PRIV_ADMIN; out->a[0] = argv[2];
        return 0;
    }
    if (strcmp(verb, "hostname-set") == 0) {
        if (argc != 3 || !word_ok(argv[2], 1, 63, "-", 0) ) {
            /* lower-case letters and digits only (alnum helper allows upper case) */
            if (argc != 3) return refuse(out);
        }
        const char *h = argv[2];
        size_t n = strlen(h);
        if (n < 1 || n > 63 || h[0] == '-') return refuse(out);
        for (size_t k = 0; k < n; k++) if (!((h[k] >= 'a' && h[k] <= 'z') || (h[k] >= '0' && h[k] <= '9') || h[k] == '-')) return refuse(out);
        return set_exec(out, PRIV_ADMIN, "/usr/sbin/set-hostname", h, NULL);
    }
    if (strcmp(verb, "ssh-apply") == 0) {
        if (argc != 4 || !(strcmp(argv[2], "off") == 0 || strcmp(argv[2], "key") == 0 || strcmp(argv[2], "password") == 0 || strcmp(argv[2], "keep") == 0)) return refuse(out);
        if (!(strcmp(argv[3], "prohibit-password") == 0 || strcmp(argv[3], "yes") == 0 || strcmp(argv[3], "keep") == 0)) return refuse(out);
        out->kind = PRIV_SSH_APPLY; out->cls = PRIV_ADMIN; out->a[0] = argv[2]; out->a[1] = argv[3];
        return 0;
    }
    if (strcmp(verb, "ssh-key-add") == 0 || strcmp(verb, "ssh-key-clear") == 0) {
        int add = strcmp(verb, "ssh-key-add") == 0;
        if (argc != 2) return refuse(out);
        out->kind = add ? PRIV_SSH_KEY_ADD : PRIV_SSH_KEY_CLEAR; out->cls = PRIV_ADMIN; out->needs_stdin = add;
        return 0;
    }
    if (strcmp(verb, "time-set") == 0) {   /* one argument "YYYY-MM-DD HH:MM[:SS]", digits fixed by position */
        const char *s = argc == 3 ? argv[2] : "";
        size_t n = strlen(s);
        static const char *const SH_16 = "dddd-dd-dd dd:dd", *const SH_19 = "dddd-dd-dd dd:dd:dd";
        const char *shape = n == 16 ? SH_16 : n == 19 ? SH_19 : NULL;
        if (!shape) return refuse(out);
        for (size_t k = 0; k < n; k++) if (shape[k] == 'd' ? !(s[k] >= '0' && s[k] <= '9') : s[k] != shape[k]) return refuse(out);
        out->kind = PRIV_TIME_SET; out->cls = PRIV_OPEN; out->a[0] = s;
        return 0;
    }
    if (strcmp(verb, "timezone-set") == 0) {   /* components of [A-Za-z0-9_+-], no empty one, no leading '-' or '.', at most 4 */
        const char *z = argc == 3 ? argv[2] : "";
        size_t n = strlen(z), comps = 1, run = 0;
        if (n < 1 || n > 64 || z[0] == '-') return refuse(out);
        for (size_t k = 0; k < n; k++) {
            if (z[k] == '/') { if (!run || ++comps > 4) return refuse(out); run = 0; }
            else if (IS_ALNUM(z[k]) || z[k] == '_' || z[k] == '+' || z[k] == '-') run++;
            else return refuse(out);
        }
        if (!run) return refuse(out);
        out->kind = PRIV_TIMEZONE_SET; out->cls = PRIV_OPEN; out->a[0] = z;
        return 0;
    }
    if (strcmp(verb, "usb-rebind") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_USB_REBIND; out->cls = PRIV_OPEN;
        return 0;
    }
    if (strcmp(verb, "bt-session") == 0) {
        if (argc != 2 || set_exec(out, PRIV_OPEN, "/usr/bin/bluetoothctl", "--agent", "DisplayYesNo") != 0) return refuse(out);
        out->no_setsid = 1;
        return 0;
    }
    if (strcmp(verb, "terminal-root") == 0) {
        if (argc != 2 || set_exec(out, PRIV_DEBUG, "/bin/login", "-f", "root") != 0) return refuse(out);
        out->no_setsid = 1;
        return 0;
    }
    if (strcmp(verb, "terminal-login") == 0) {   /* BusyBox login asks for and checks the password itself, in the caller's pty */
        const char *n = argc == 3 ? argv[2] : "";
        size_t len = strlen(n);
        if (len < 1 || len > 32 || !((n[0] >= 'a' && n[0] <= 'z') || n[0] == '_')) return refuse(out);   /* never a leading '-': no login option */
        for (size_t k = 1; k < len; k++) if (!((n[k] >= 'a' && n[k] <= 'z') || (n[k] >= '0' && n[k] <= '9') || n[k] == '_' || n[k] == '-')) return refuse(out);
        if (set_exec(out, PRIV_OPEN, "/bin/login", n, NULL) != 0) return refuse(out);
        out->no_setsid = 1;
        return 0;
    }
    if (strcmp(verb, "boot-target-launcher") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_BOOT_TARGET_LAUNCHER; out->cls = PRIV_OPEN;
        return 0;
    }
    if (strcmp(verb, "boot-target-set") == 0) {
        if (argc != 3 || !priv_stem_ok(argv[2])) return refuse(out);
        out->kind = PRIV_BOOT_TARGET_SET; out->cls = PRIV_ADMIN; out->a[0] = argv[2];
        return 0;
    }
    if (strcmp(verb, "restore-system") == 0 || strcmp(verb, "backup-system") == 0) {   /* ids [a-z0-9-]{1,32}, 1..9 of them */
        int restore = strcmp(verb, "restore-system") == 0;
        if (argc < 3 || argc - 2 > PRIV_MAX_ARGS - 3) return refuse(out);
        for (int i = 2; i < argc; i++) {
            size_t n = strlen(argv[i]);
            if (n < 1 || n > 32 || argv[i][0] == '-') return refuse(out);
            for (size_t k = 0; k < n; k++) if (!((argv[i][k] >= 'a' && argv[i][k] <= 'z') || (argv[i][k] >= '0' && argv[i][k] <= '9') || argv[i][k] == '-')) return refuse(out);
        }
        if (set_exec(out, PRIV_ADMIN, "/usr/sbin/arca-backup", restore ? "restore-system-stream" : "export-system-stream", argv[2]) != 0) return -1;
        out->kind = restore ? PRIV_RESTORE_SYSTEM : PRIV_BACKUP_SYSTEM;
        for (int i = 3; i < argc; i++) out->argv[i] = argv[i];
        return 0;
    }
    if (strcmp(verb, "calib-save") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_CALIB_SAVE; out->cls = PRIV_OPEN; out->needs_stdin = 1;
        return 0;
    }
    if (strcmp(verb, "mirror-password") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_MIRROR_PASSWORD; out->cls = PRIV_DEBUG; out->needs_stdin = 1;
        return 0;
    }
    return refuse(out);
}
