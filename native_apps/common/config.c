/*
 * Configuration Library — implementation.
 * See config.h for API documentation.
 */

#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <libgen.h>
#include <pwd.h>
#include "safe_write.h"
#include "arca_user.h"

/* ── Atomic file writes (see config.h) ───────────────────────────────────── */

/* Copy the parent directory of path into buf. "." if there is no '/'. */
static void parent_dir(const char *path, char *buf, size_t n) {
    char scratch[256];
    strncpy(scratch, path, sizeof(scratch) - 1);
    scratch[sizeof(scratch) - 1] = '\0';
    const char *d = dirname(scratch);
    strncpy(buf, d, n - 1);
    buf[n - 1] = '\0';
}

/* fsync a directory so a rename inside it is durable. Best effort: some
 * filesystems refuse O_RDONLY fsync on a directory, and that is not fatal. */
static void fsync_dir(const char *dir) {
    int fd = open(dir, O_RDONLY);
    if (fd < 0) return;
    (void)fsync(fd);
    close(fd);
}

FILE *file_write_atomic_open(const char *path, char *tmp_path, size_t tmp_sz) {
    if (!path || !tmp_path || tmp_sz == 0) return NULL;

    char dir[256];
    parent_dir(path, dir, sizeof(dir));
    mkdir(dir, 0755);   /* ok if it already exists */

    int n = snprintf(tmp_path, tmp_sz, "%s.XXXXXX", path);
    if (n < 0 || (size_t)n >= tmp_sz) {
        tmp_path[0] = '\0';
        return NULL;    /* would truncate the temp name onto the real one */
    }

    /* mkstemp creates with O_CREAT|O_EXCL: an entry planted at the name (a symlink
     * included) is never opened, unlike fopen("<path>.tmp", "w"). */
    int fd = mkstemp(tmp_path);
    if (fd < 0) { tmp_path[0] = '\0'; return NULL; }
    (void)fchmod(fd, 0644);     /* mkstemp's 0600 would hide the file from other readers */
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(tmp_path); tmp_path[0] = '\0'; }
    return f;
}

int file_write_atomic_commit(FILE *f, const char *tmp_path, const char *path) {
    if (!f) return -1;

    if (fflush(f) != 0 || fsync(fileno(f)) != 0) {
        fclose(f);
        unlink(tmp_path);
        return -1;
    }
    if (fclose(f) != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return -1;
    }

    /* The data is durable but the directory entry may not be. */
    char dir[256];
    parent_dir(path, dir, sizeof(dir));
    fsync_dir(dir);
    return 0;
}

void file_write_atomic_abort(FILE *f, const char *tmp_path) {
    if (f) fclose(f);
    if (tmp_path && tmp_path[0]) unlink(tmp_path);
}

/* ── Internal helpers ───────────────────────────────────────────────────── */

/** Trim leading and trailing whitespace in-place. Returns pointer to trimmed start. */
static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    if (*s == '\0') return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

/** Case-insensitive string compare. */
static int str_eq_nocase(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

/** Find index of key in entries, or -1 if not found. */
static int find_key(const Config *cfg, const char *key) {
    for (int i = 0; i < cfg->count; i++) {
        if (strcmp(cfg->entries[i].key, key) == 0)
            return i;
    }
    return -1;
}

/* ── Paths and key classes (see config.h) ───────────────────────────────── */

static char system_path_buf[128] = CONFIG_SYSTEM_PATH;
static char legacy_path_buf[128] = CONFIG_LEGACY_PATH;
static ConfigSystemWriter system_writer;

void config_set_paths(const char *system_path, const char *legacy_path) {
    snprintf(system_path_buf, sizeof(system_path_buf), "%s", system_path ? system_path : CONFIG_SYSTEM_PATH);
    snprintf(legacy_path_buf, sizeof(legacy_path_buf), "%s", legacy_path ? legacy_path : CONFIG_LEGACY_PATH);
}

void config_set_system_writer(ConfigSystemWriter fn) { system_writer = fn; }

static int skip_user_file;
void config_set_skip_user(int skip) { skip_user_file = skip; }

const char *config_user_path(void) {
    static char buf[256];
    if (arca_home_join(buf, sizeof buf, ".config/arca/arca_config.conf") != 0)
        snprintf(buf, sizeof(buf), "%s/.config/arca/arca_config.conf", CONFIG_FALLBACK_HOME);
    return buf;
}

/* User preferences by exact name; everything else (and the system names below, listed
 * for the reader and the test) is system.  Add a key here only if NO root process reads it. */
static const char *const user_keys[] = {
    "agc", "apps_hide_hidden", "attempted", "audio_bt_addr", "audio_device", "audio_enabled",
    "audio_index", "audio_lang", "backlight_brightness", "blank_minutes", "clock_24h",
    "effects_enabled", "enh", "eq", "file_manager_expert", "launcher_title", "led_brightness",
    "led_enabled", "log_follow", "music_enabled", "notice_ack", "onboard_cards",
    "onboard_pcm", "usb_pcm", "rotation", "shuffle", "tap_action", "visu_detail", "visu_flash",
    "volume_step", "topbar_audio", "topbar_bt", "topbar_cpu", "topbar_net", "theremin_reverb",
    "theremin_sustain", NULL
};
/* Prefixes of user key families: slot_p1..4 (gamepad pins), fx_* (effect paths), sub_*,
 * library*, jf_* and the like belong to apps that run as the user. */
static const char *const user_prefixes[] = {
    "slot_p", "fx_", "sub_", "library", "jf_", "visu_", "topbar_", "theremin_", NULL
};
#ifdef CONFIG_TESTING
const char *const config_system_keys_documented[] = {
    "wifi", "screen_mirror", "screen_mirror_control", "remote_tap", "bt_keepalive", "ssh_mode",
    "ssh_root_login", "usb_modules", "update_source", "update_channel", "display_output",
    "display_mode", "display_fit", NULL
};
#endif

bool config_key_is_system(const char *key) {
    if (!key || !*key) return true;
    for (int i = 0; user_keys[i]; i++)
        if (strcmp(key, user_keys[i]) == 0) return false;
    for (int i = 0; user_prefixes[i]; i++)
        if (strncmp(key, user_prefixes[i], strlen(user_prefixes[i])) == 0) return false;
    return true;
}

/* ── Lifecycle ───────────────────────────────────────────────────────────── */

void config_init(Config *cfg) {
    config_init_path(cfg, config_user_path());
}

/* Split mode is chosen by the path: the user file's own path is the default store. */
static bool is_split(const Config *cfg) {
    return strcmp(cfg->filepath, config_user_path()) == 0;
}

void config_init_path(Config *cfg, const char *path) {
    memset(cfg, 0, sizeof(*cfg));
    strncpy(cfg->filepath, path, sizeof(cfg->filepath) - 1);
    cfg->count = 0;
}

int config_load_sound_set(Config *cfg, const char *tag) {
    /* The longest real path is /opt/arca/soundsets/brick_breaker.sound at
     * 45 bytes against Config::filepath's 128, so this cannot truncate for any
     * tag a game passes — but snprintf bounds it anyway, because a truncated
     * path would open a DIFFERENT file rather than fail. */
    char path[128];
    snprintf(path, sizeof(path), "%s/%s%s", CONFIG_SOUND_SET_DIR,
             (tag && *tag) ? tag : "default", CONFIG_SOUND_SET_EXT);
    config_init_path(cfg, path);
    return config_load(cfg);
}

/* ── File I/O ────────────────────────────────────────────────────────────── */

/* filter: 0 = every key, 1 = user-class keys only, 2 = system-class keys only.
 * Appends to cfg.  Returns -1 when the file cannot be opened. */
static int parse_file(Config *cfg, const char *path, int filter) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    char line[CONFIG_KEY_LEN + CONFIG_VAL_LEN + 16];
    while (fgets(line, sizeof(line), f)) {
        /* Strip newline */
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        char *trimmed = trim(line);

        /* Skip blank lines and comments */
        if (*trimmed == '\0' || *trimmed == '#')
            continue;

        /* Find '=' separator */
        char *eq = strchr(trimmed, '=');
        if (!eq) continue;

        /* Split into key and value */
        *eq = '\0';
        char *key = trim(trimmed);
        char *val = trim(eq + 1);

        if (*key == '\0') continue;
        if (filter && config_key_is_system(key) != (filter == 2)) continue;

        /* Store entry */
        if (cfg->count < CONFIG_MAX_KEYS) {
            strncpy(cfg->entries[cfg->count].key, key, CONFIG_KEY_LEN - 1);
            cfg->entries[cfg->count].key[CONFIG_KEY_LEN - 1] = '\0';
            strncpy(cfg->entries[cfg->count].value, val, CONFIG_VAL_LEN - 1);
            cfg->entries[cfg->count].value[CONFIG_VAL_LEN - 1] = '\0';
            cfg->count++;
        }
    }

    fclose(f);
    return 0;
}

/* One half of the default store: its own file when that exists, else the legacy file. */
static int load_half(Config *cfg, const char *own, int filter) {
    if (parse_file(cfg, own, filter) == 0) return 0;
    if (errno != ENOENT) return -1;     /* unreadable is not absent: never fall back past it */
    return parse_file(cfg, legacy_path_buf, filter);
}

int config_load(Config *cfg) {
    cfg->count = 0;
    if (!is_split(cfg)) return parse_file(cfg, cfg->filepath, 0);

    if (skip_user_file) return load_half(cfg, system_path_buf, 2);
    int u = load_half(cfg, cfg->filepath, 1);
    int s = load_half(cfg, system_path_buf, 2);
    return (u == 0 || s == 0) ? 0 : -1;
}

/* Serialise the entries of one class (0 = all) into buf; returns the length. */
static size_t render(const Config *cfg, int filter, char *buf, size_t sz) {
    size_t n = (size_t)snprintf(buf, sz, "# Configuration\n# Auto-generated — edit with control_panel\n\n");
    for (int i = 0; i < cfg->count && n < sz; i++) {
        if (filter && config_key_is_system(cfg->entries[i].key) != (filter == 2)) continue;
        n += (size_t)snprintf(buf + n, sz - n, "%s=%s\n", cfg->entries[i].key, cfg->entries[i].value);
    }
    return n < sz ? n : sz - 1;
}

/* mkdir -p for the parent of path. */
static void mkdir_parents(const char *path) {
    char d[256];
    parent_dir(path, d, sizeof(d));
    for (char *p = d + 1; *p; p++)
        if (*p == '/') { *p = '\0'; mkdir(d, 0755); *p = '/'; }
    mkdir(d, 0755);
}

int config_save(const Config *cfg) {
    static char buf[CONFIG_MAX_KEYS * (CONFIG_KEY_LEN + CONFIG_VAL_LEN + 4) + 256];

    if (!is_split(cfg)) {
        char tmp_path[160];
        FILE *f = file_write_atomic_open(cfg->filepath, tmp_path, sizeof(tmp_path));
        if (!f) return -1;
        size_t n = render(cfg, 0, buf, sizeof(buf));
        if (fwrite(buf, 1, n, f) != n) { file_write_atomic_abort(f, tmp_path); return -1; }
        return file_write_atomic_commit(f, tmp_path, cfg->filepath);
    }

    int rc = 0;
    mkdir_parents(cfg->filepath);
    size_t n = render(cfg, 1, buf, sizeof(buf));
    if (safe_write_file(cfg->filepath, buf, n, 0644, 0) != 0) rc = -1;

    if (geteuid() == 0) {
        /* Root writes the system file below a root-owned directory, never through a link. */
        mkdir_parents(system_path_buf);
        n = render(cfg, 2, buf, sizeof(buf));
        if (safe_write_file(system_path_buf, buf, n, 0644, SAFE_WRITE_NOFOLLOW_DIR) != 0) rc = -1;
    } else {
        /* Hand each system key that differs from what is stored to the helper. */
        Config cur;
        cur.count = 0;
        (void)load_half(&cur, system_path_buf, 2);
        for (int i = 0; i < cfg->count; i++) {
            const ConfigEntry *e = &cfg->entries[i];
            if (!config_key_is_system(e->key)) continue;
            if (strcmp(config_get(&cur, e->key, "\x01"), e->value) == 0) continue;
            if (!system_writer || system_writer(e->key, e->value) != 0) { errno = EACCES; rc = -1; }
        }
    }
    return rc;
}

/* ── Getters ─────────────────────────────────────────────────────────────── */

const char *config_get(const Config *cfg, const char *key, const char *default_val) {
    int idx = find_key(cfg, key);
    if (idx < 0) return default_val;
    return cfg->entries[idx].value;
}

int config_get_int(const Config *cfg, const char *key, int default_val) {
    const char *val = config_get(cfg, key, NULL);
    if (!val) return default_val;

    /* Verify the string is actually numeric (optional leading '-', then digits) */
    const char *p = val;
    if (*p == '-' || *p == '+') p++;
    if (*p == '\0') return default_val;
    while (*p) {
        if (!isdigit((unsigned char)*p)) return default_val;
        p++;
    }

    return atoi(val);
}

bool config_get_bool(const Config *cfg, const char *key, bool default_val) {
    const char *val = config_get(cfg, key, NULL);
    if (!val) return default_val;

    if (str_eq_nocase(val, "1") ||
        str_eq_nocase(val, "true") ||
        str_eq_nocase(val, "yes") ||
        str_eq_nocase(val, "on")) {
        return true;
    }

    if (str_eq_nocase(val, "0") ||
        str_eq_nocase(val, "false") ||
        str_eq_nocase(val, "no") ||
        str_eq_nocase(val, "off")) {
        return false;
    }

    return default_val;
}

/* ── Setters ─────────────────────────────────────────────────────────────── */

void config_set(Config *cfg, const char *key, const char *value) {
    int idx = find_key(cfg, key);
    if (idx >= 0) {
        /* Update existing */
        strncpy(cfg->entries[idx].value, value, CONFIG_VAL_LEN - 1);
        cfg->entries[idx].value[CONFIG_VAL_LEN - 1] = '\0';
        return;
    }

    /* Append new entry — silently fail if full */
    if (cfg->count >= CONFIG_MAX_KEYS) return;

    strncpy(cfg->entries[cfg->count].key, key, CONFIG_KEY_LEN - 1);
    cfg->entries[cfg->count].key[CONFIG_KEY_LEN - 1] = '\0';
    strncpy(cfg->entries[cfg->count].value, value, CONFIG_VAL_LEN - 1);
    cfg->entries[cfg->count].value[CONFIG_VAL_LEN - 1] = '\0';
    cfg->count++;
}

void config_set_int(Config *cfg, const char *key, int value) {
    char buf[CONFIG_VAL_LEN];
    snprintf(buf, sizeof(buf), "%d", value);
    config_set(cfg, key, buf);
}

void config_set_bool(Config *cfg, const char *key, bool value) {
    config_set(cfg, key, value ? "1" : "0");
}

/* ── Removal ─────────────────────────────────────────────────────────────── */

bool config_remove(Config *cfg, const char *key) {
    int idx = find_key(cfg, key);
    if (idx < 0) return false;

    /* Shift remaining entries down */
    for (int i = idx; i < cfg->count - 1; i++) {
        cfg->entries[i] = cfg->entries[i + 1];
    }
    cfg->count--;
    return true;
}

void config_clear(Config *cfg) {
    cfg->count = 0;
}

/* ── Convenience helpers ─────────────────────────────────────────────────── */

bool config_audio_enabled(const Config *cfg) {
    return config_get_bool(cfg, "audio_enabled", true);
}

bool config_music_enabled(const Config *cfg) {
    return config_get_bool(cfg, "music_enabled", true);
}

bool config_effects_enabled(const Config *cfg) {
    return config_get_bool(cfg, "effects_enabled", true);
}

const char *config_audio_device(const Config *cfg) {
    return config_get(cfg, "audio_device", "auto");
}

const char *config_audio_device_stored(void) {
    static char buf[CONFIG_VAL_LEN];
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);          /* silent if the file is missing */
    snprintf(buf, sizeof(buf), "%s", config_audio_device(&cfg));
    return buf;
}

int config_rotation_stored(void) {
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);          /* silent if the file is missing */
    /* Migration (read-only): no key yet + the old flag file = the software
     * portrait, which is 270 in the new setting.  The display page writes the
     * key and removes the flag. */
    if (config_get(&cfg, "rotation", NULL) == NULL)
        return access("/opt/games/portrait.mode", F_OK) == 0 ? 270 : 0;
    return config_get_int(&cfg, "rotation", 0);
}

static const char *display_stored(char *buf, size_t cap, const char *key, const char *def) {
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);          /* silent if the file is missing */
    snprintf(buf, cap, "%s", config_get(&cfg, key, def));
    return buf;
}

const char *config_display_output_stored(void) {
    static char buf[CONFIG_VAL_LEN];
    return display_stored(buf, sizeof(buf), "display_output", "auto");
}

const char *config_display_mode_stored(void) {
    static char buf[CONFIG_VAL_LEN];
    return display_stored(buf, sizeof(buf), "display_mode", "auto");
}

const char *config_display_fit_stored(void) {
    static char buf[CONFIG_VAL_LEN];
    return display_stored(buf, sizeof(buf), "display_fit", "fit");
}

const char *config_audio_bt_addr(const Config *cfg) {
    return config_get(cfg, "audio_bt_addr", "");
}

const char *config_audio_bt_addr_stored(void) {
    static char buf[CONFIG_VAL_LEN];
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);          /* silent if the file is missing */
    snprintf(buf, sizeof(buf), "%s", config_audio_bt_addr(&cfg));
    return buf;
}

bool config_led_enabled(const Config *cfg) {
    return config_get_bool(cfg, "led_enabled", true);
}

int config_led_brightness(const Config *cfg) {
    return config_get_int(cfg, "led_brightness", 100);
}

int config_backlight_brightness(const Config *cfg) {
    return config_get_int(cfg, "backlight_brightness", 100);
}

int config_blank_minutes(const Config *cfg) {
    int m = config_get_int(cfg, "blank_minutes", 10);
    return m < 0 ? 0 : m;
}

bool config_clock_24h(const Config *cfg) {
    return config_get_bool(cfg, "clock_24h", true);
}
