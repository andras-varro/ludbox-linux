/* arca_priv_verbs.c — see arca_priv_verbs.h.  Pure: no I/O, no allocation. */
#include "arca_priv_verbs.h"

#include <stdio.h>
#include <string.h>

/* Root apps the launcher may start through `launch`.  The table, not the manifest, names the
 * file: a manifest that claims privilege for a stem missing here just fails. */
static const struct { const char *stem; const char *path; } ROOT_APPS[] = {
    { "file_manager",  "/opt/games/file_manager" },
    { "frame",         "/opt/games/frame" },
    { "terminal",      "/opt/games/terminal" },
};

/* The Wine Cellar folder's entries are generated per unit (w-<slug>-<crc>, plus the fixed
 * install/uninstall/files tiles), so they are matched by rule inside one root-owned directory
 * rather than listed; the caller still checks ownership and modes of the file it gets. */
#define WINE_APPS_DIR "/home/root/winlab/root/ludbox/apps"
static const char *const WINE_FIXED[] = { "install", "uninstall", "files" };

int priv_stem_ok(const char *s) {
    size_t n = 0;
    if (!s || !*s || s[0] == '-') return 0;
    for (; s[n]; n++) {
        char c = s[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '_' || c == '-';
        if (!ok || n >= 64) return 0;
    }
    return 1;
}

static int refuse(PrivPlan *out) {
    memset(out, 0, sizeof *out);
    out->kind = PRIV_REFUSE;
    return -1;
}

static int set_exec(PrivPlan *out, PrivKind kind, const char *path) {
    if (snprintf(out->path, sizeof out->path, "%s", path) >= (int)sizeof out->path) return refuse(out);
    out->kind = kind;
    out->argv[0] = out->path;
    return 0;
}

/* The Control Panel pages a launcher mark or tile may open: the page table's own names, lower
 * case (control_panel/control_panel.c all_home_pages[], matched there case-insensitively).  A
 * page word that is not exactly one of these is refused, so no free string reaches an exec. */
static const char *const CP_PAGES[] = {
    "audio", "display", "customization", "led", "usb", "bluetooth", "wi-fi", "apps", "update",
    "wine cellar", "input", "network", "ssh", "screen mirror", "monitor", "system", "backup",
    "log", "information", "control panel settings",
};

/* `apps --grid DIR LIST`: the two grids the launcher edits, each a directory and its list file. */
#define HOME_APPS_DIR   "/opt/arca/apps"
#define HOME_APPS_LIST  "/var/lib/arca/hidden_apps.list"
#define WINE_APPS_LIST  WINE_APPS_DIR "/hidden_apps.list"

static int cp_page_ok(const char *s) {
    for (size_t i = 0; i < sizeof CP_PAGES / sizeof CP_PAGES[0]; i++)
        if (strcmp(s, CP_PAGES[i]) == 0) return 1;
    return 0;
}

static int plan_control_panel(int argc, char *const argv[], PrivPlan *out) {
    if (set_exec(out, PRIV_LAUNCH, "/opt/games/control_panel")) return -1;
    if (argc == 3) return 0;
    if (!cp_page_ok(argv[3])) return refuse(out);
    if (argc == 4) { out->argv[1] = argv[3]; return 0; }
    /* Only the Apps page takes the grid pair, and only one of the two known pairs. */
    if (argc != 7 || strcmp(argv[3], "apps") != 0 || strcmp(argv[4], "--grid") != 0) return refuse(out);
    int ok = (strcmp(argv[5], HOME_APPS_DIR) == 0 && strcmp(argv[6], HOME_APPS_LIST) == 0) ||
             (strcmp(argv[5], WINE_APPS_DIR) == 0 && strcmp(argv[6], WINE_APPS_LIST) == 0);
    if (!ok) return refuse(out);
    out->argv[1] = argv[3];
    out->argv[2] = argv[4];
    out->argv[3] = argv[5];
    out->argv[4] = argv[6];
    return 0;
}

static int plan_launch(int argc, char *const argv[], PrivPlan *out) {
    const char *stem = argv[2];
    if (!priv_stem_ok(stem)) return refuse(out);
    if (strcmp(stem, "control_panel") == 0) return plan_control_panel(argc, argv, out);
    if (argc != 3) return refuse(out);
    if (strcmp(stem, "windows_games") == 0) {
        /* folder.sh takes the framebuffer and touch devices; the helper fixes them. */
        if (set_exec(out, PRIV_LAUNCH, "/home/root/winlab/folder.sh")) return -1;
        out->argv[1] = "/dev/fb0";
        out->argv[2] = "/dev/input/touchscreen0";
        return 0;
    }
    for (size_t i = 0; i < sizeof ROOT_APPS / sizeof ROOT_APPS[0]; i++)
        if (strcmp(stem, ROOT_APPS[i].stem) == 0) return set_exec(out, PRIV_LAUNCH, ROOT_APPS[i].path);
    int wine = strncmp(stem, "w-", 2) == 0 && stem[2] != '\0';
    for (size_t i = 0; !wine && i < sizeof WINE_FIXED / sizeof WINE_FIXED[0]; i++)
        wine = strcmp(stem, WINE_FIXED[i]) == 0;
    if (!wine) return refuse(out);
    char p[PRIV_PATH_LEN];
    if (snprintf(p, sizeof p, "%s/%s.sh", WINE_APPS_DIR, stem) >= (int)sizeof p) return refuse(out);
    return set_exec(out, PRIV_LAUNCH, p);
}

int priv_plan(int argc, char *const argv[], PrivPlan *out) {
    memset(out, 0, sizeof *out);
    if (argc < 2 || !argv || !argv[1]) return refuse(out);
    const char *verb = argv[1];

    if (strcmp(verb, "console-graphics") == 0) {
        if (argc != 2) return refuse(out);
        out->kind = PRIV_CONSOLE_GRAPHICS;
        return 0;
    }
    if (strcmp(verb, "launch") == 0) {
        if (argc < 3) return refuse(out);
        return plan_launch(argc, argv, out);
    }
    if (strcmp(verb, "power") == 0) {
        if (argc != 3) return refuse(out);
        if (strcmp(argv[2], "off") == 0) return set_exec(out, PRIV_EXEC, "/sbin/poweroff");
        if (strcmp(argv[2], "reboot") == 0) return set_exec(out, PRIV_EXEC, "/sbin/reboot");
        return refuse(out);
    }
    if (strcmp(verb, "update") == 0) {
        if (argc < 3) return refuse(out);
        if (strcmp(argv[2], "status") == 0 && argc == 3) {
            if (set_exec(out, PRIV_EXEC, "/usr/sbin/arca-update")) return -1;
            out->argv[1] = "status";
            return 0;
        }
        if (strcmp(argv[2], "keep") == 0 && (argc == 3 || argc == 4)) {
            const char *bl = NULL;
            if (argc == 4) {
                if (strcmp(argv[3], "--bootloader=yes") == 0) bl = "--bootloader=yes";
                else if (strcmp(argv[3], "--bootloader=no") == 0) bl = "--bootloader=no";
                else return refuse(out);
            }
            if (set_exec(out, PRIV_EXEC, "/usr/sbin/arca-update")) return -1;
            out->argv[1] = "keep";
            out->argv[2] = bl;   /* NULL when absent: the list ends there */
            return 0;
        }
        return refuse(out);
    }
    return refuse(out);
}
