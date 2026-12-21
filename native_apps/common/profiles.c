/* profiles.c: the profile registry, migration and delete.  Format and rules: profiles.h. */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "arca_user.h"
#include "profile_items.h"
#include "lock_decide.h"
#include "profiles.h"

static char g_home[256];

void profiles_set_home(const char *home)
{
    if (home && *home) snprintf(g_home, sizeof g_home, "%s", home);
    else g_home[0] = '\0';
}
static const char *home(void) { return g_home[0] ? g_home : arca_home(); }

/* ---- paths ---- */
static int join(char *out, size_t cap, const char *a, const char *b, const char *c)
{
    int n = snprintf(out, cap, "%s%s%s%s%s", a, b ? "/" : "", b ? b : "", (c && *c) ? "/" : "", (c && *c) ? c : "");
    if (n < 0 || (size_t)n >= cap) { if (cap) out[0] = '\0'; return -1; }
    return 0;
}
static int path_profiles(char *out, size_t cap, const char *name) { return join(out, cap, home(), ARCA_PROFILE_DIR, name); }

const char *profiles_dir_path(void)
{
    static char ring[4][512]; static unsigned i;
    char *b = ring[i++ & 3u];
    path_profiles(b, sizeof ring[0], NULL);
    return b;
}
const char *profiles_id_path(const char *id, const char *rel)
{
    static char ring[4][512]; static unsigned i;
    char *b = ring[i++ & 3u];
    b[0] = '\0';
    if (!arca_profile_valid(id)) return b;
    char base[512];
    if (path_profiles(base, sizeof base, id) != 0) return b;
    join(b, sizeof ring[0], base, NULL, rel);
    return b;
}
const char *profiles_parent_pin_path(void)
{
    static char b[512];
    path_profiles(b, sizeof b, "parent.pin");
    return b;
}

/* ---- file helpers ---- */
/* Write data to path.tmp, flush it to disk, rename over path. */
static int write_atomic(const char *path, const char *data, size_t len)
{
    char tmp[560];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return PROFILES_E_IO;
    FILE *f = fopen(tmp, "w");
    if (!f) return PROFILES_E_IO;
    int bad = fwrite(data, 1, len, f) != len;
    if (fflush(f) != 0) bad = 1;
    if (!bad) fsync(fileno(f));
    if (fclose(f) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) { unlink(tmp); return PROFILES_E_IO; }
    return PROFILES_OK;
}

static int read_whole(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = '\0';
    return (int)n;
}

/* ---- validation ---- */
int profiles_name_valid(const char *name)
{
    if (!name) return 0;
    size_t n = strlen(name);
    if (n == 0 || n > PROFILE_NAME_MAX) return 0;
    int visible = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f) return 0;       /* control bytes, tab and newline */
        if (c != ' ') visible = 1;
    }
    return visible;
}
static int stem_valid(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    if (n == 0 || n >= PROFILE_STEM_MAX) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20 || s[i] == '/' || s[i] == 0x7f) return 0;
    return 1;
}

/* ---- registry ---- */
const Profile *profiles_find(const ProfileRegistry *reg, const char *id)
{
    if (!reg || !id) return NULL;
    for (int i = 0; i < reg->count; i++) if (strcmp(reg->p[i].id, id) == 0) return &reg->p[i];
    return NULL;
}
static Profile *find_mut(ProfileRegistry *reg, const char *id) { return (Profile *)profiles_find(reg, id); }

int profiles_load(ProfileRegistry *reg)
{
    char path[512], buf[4096];
    memset(reg, 0, sizeof *reg);
    if (path_profiles(path, sizeof path, "profiles.conf") != 0) return -1;
    if (access(path, F_OK) != 0) return errno == ENOENT ? 1 : -1;
    if (read_whole(path, buf, sizeof buf) < 0) return -1;
    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);
    if (!line || sscanf(line, "next_id=%d", &reg->next_id) != 1 || reg->next_id < 1) return -1;
    while ((line = strtok_r(NULL, "\n", &save)) != NULL) {
        if (!*line) continue;
        if (reg->count >= PROFILES_MAX) return -1;
        char *f[4]; int nf = 0;
        char *s = line;
        while (nf < 4) { f[nf++] = s; char *t = strchr(s, '\t'); if (!t) break; *t = '\0'; s = t + 1; }
        if (nf != 4 || !arca_profile_valid(f[0]) || !profiles_name_valid(f[1])) return -1;
        int av = atoi(f[2]);
        if (av < 1 || av > 12) return -1;
        Profile *p = &reg->p[reg->count];
        snprintf(p->id, sizeof p->id, "%s", f[0]);
        snprintf(p->name, sizeof p->name, "%s", f[1]);
        p->avatar = av;
        if (!strcmp(f[3], "normal")) p->kind = PROFILE_NORMAL;
        else if (!strcmp(f[3], "restricted")) p->kind = PROFILE_RESTRICTED;
        else return -1;
        if (profiles_find(reg, p->id)) return -1;      /* a repeated id */
        reg->count++;
    }
    return 0;
}

int profiles_save(const ProfileRegistry *reg)
{
    char path[512], buf[4096];
    if (path_profiles(path, sizeof path, "profiles.conf") != 0) return PROFILES_E_IO;
    if (reg->count > PROFILES_MAX || reg->next_id < 1) return PROFILES_E_BAD_VALUE;
    int n = snprintf(buf, sizeof buf, "next_id=%d\n", reg->next_id);
    for (int i = 0; i < reg->count; i++) {
        const Profile *p = &reg->p[i];
        if (!arca_profile_valid(p->id) || !profiles_name_valid(p->name) || p->avatar < 1 || p->avatar > 12) return PROFILES_E_BAD_VALUE;
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%s\t%s\t%d\t%s\n", p->id, p->name, p->avatar,
                      p->kind == PROFILE_RESTRICTED ? "restricted" : "normal");
        if (n >= (int)sizeof buf) return PROFILES_E_IO;
    }
    if (arca_mkdirs(profiles_dir_path()) != 0) return PROFILES_E_IO;
    return write_atomic(path, buf, (size_t)n);
}

/* ---- directories every profile needs to be writable ---- */
static int make_profile_dirs(const char *id)
{
    static const char *const dirs[] = { "data/retro", "data/scummvm-saves", ".config/arca/launcher" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (arca_mkdirs(profiles_id_path(id, dirs[i])) != 0) return PROFILES_E_IO;
    return PROFILES_OK;
}

/* ---- migration ---- */
static int parent_dirs(const char *path)
{
    char buf[512];
    if (snprintf(buf, sizeof buf, "%s", path) >= (int)sizeof buf) return -1;
    char *s = strrchr(buf, '/');
    if (!s) return 0;
    *s = '\0';
    return arca_mkdirs(buf);
}

/* Move every profile-owned item that is still in the account home into p1.  Items already gone are skipped, which
 * is what makes a run resumable.  An item present on both sides (a directory that cannot be merged) stops the run:
 * nothing is overwritten. */
static int migrate_items(void)
{
    for (int i = 0; i < PROFILE_ITEM_COUNT; i++) {
        char src[512], dst[512];
        if (join(src, sizeof src, home(), PROFILE_ITEMS[i].rel, NULL) != 0) return PROFILES_E_IO;
        struct stat st;
        if (lstat(src, &st) != 0) { if (errno == ENOENT) continue; return PROFILES_E_IO; }
        if (join(dst, sizeof dst, profiles_id_path("p1", NULL), PROFILE_ITEMS[i].rel, NULL) != 0) return PROFILES_E_IO;
        if (parent_dirs(dst) != 0) return PROFILES_E_IO;
        if (rename(src, dst) != 0) return PROFILES_E_IO;
    }
    return PROFILES_OK;
}

static int new_entry(ProfileRegistry *reg, const char *name, int avatar, ProfileKind kind)
{
    Profile *p = &reg->p[reg->count];
    snprintf(p->id, sizeof p->id, "p%d", reg->next_id);
    snprintf(p->name, sizeof p->name, "%s", name);
    p->avatar = avatar;
    p->kind = kind;
    reg->count++;
    reg->next_id++;
    return PROFILES_OK;
}

int profiles_add(const char *name, int avatar, ProfileKind kind, const char *first_name, char *out_id, size_t cap)
{
    if (!profiles_name_valid(name)) return PROFILES_E_BAD_NAME;
    if (avatar < 1 || avatar > 12) return PROFILES_E_BAD_AVATAR;
    if (kind != PROFILE_NORMAL && kind != PROFILE_RESTRICTED) return PROFILES_E_BAD_VALUE;
    if (!out_id || cap < 8) return PROFILES_E_BAD_VALUE;
    ProfileRegistry reg;
    int lr = profiles_load(&reg);
    if (lr < 0) return PROFILES_E_IO;
    char marker[512];
    if (path_profiles(marker, sizeof marker, ".migrating") != 0) return PROFILES_E_IO;

    if (lr == 1) {                                      /* the first add: migrate */
        if (!profiles_name_valid(first_name)) return PROFILES_E_BAD_NAME;
        if (arca_mkdirs(profiles_dir_path()) != 0) return PROFILES_E_IO;
        FILE *m = fopen(marker, "w");
        if (!m) return PROFILES_E_IO;
        fclose(m);
        int rc = migrate_items();
        if (rc != PROFILES_OK) return rc;               /* marker stays: the next call resumes */
        memset(&reg, 0, sizeof reg);
        reg.next_id = 1;
        new_entry(&reg, first_name, 1, PROFILE_NORMAL);
        new_entry(&reg, name, avatar, kind);
        for (int i = 0; i < reg.count; i++) if ((rc = make_profile_dirs(reg.p[i].id)) != PROFILES_OK) return rc;
        if ((rc = profiles_save(&reg)) != PROFILES_OK) return rc;   /* the registry is written last */
        unlink(marker);
        snprintf(out_id, cap, "%s", reg.p[1].id);
        return PROFILES_OK;
    }
    if (access(marker, F_OK) == 0) unlink(marker);      /* a finished migration that died before removing it */
    if (reg.count >= PROFILES_MAX) return PROFILES_E_FULL;
    if (reg.next_id > 999) return PROFILES_E_FULL;
    new_entry(&reg, name, avatar, kind);
    const char *id = reg.p[reg.count - 1].id;
    int rc = make_profile_dirs(id);
    if (rc == PROFILES_OK) rc = profiles_save(&reg);
    if (rc != PROFILES_OK) return rc;
    snprintf(out_id, cap, "%s", id);
    return PROFILES_OK;
}

/* ---- delete ---- */
static int rm_cb(const char *path, const struct stat *sb, int type, struct FTW *ftw)
{
    (void)sb; (void)type; (void)ftw;
    return remove(path);
}

int profiles_delete(const char *id, const char *active_id)
{
    if (!arca_profile_valid(id)) return PROFILES_E_BAD_ID;
    ProfileRegistry reg;
    int lr = profiles_load(&reg);
    if (lr < 0) return PROFILES_E_IO;
    if (lr == 1 || !profiles_find(&reg, id)) return PROFILES_E_NOT_FOUND;
    if (active_id && strcmp(active_id, id) == 0) return PROFILES_E_ACTIVE;
    if (reg.count <= 1) return PROFILES_E_LAST;

    /* The folder must resolve to a direct child of the real profiles/ directory. */
    char root[PATH_MAX], target[PATH_MAX], want[PATH_MAX + 16];
    if (!realpath(profiles_dir_path(), root)) return PROFILES_E_BAD_PATH;
    if (!realpath(profiles_id_path(id, NULL), target)) return PROFILES_E_BAD_PATH;
    if (snprintf(want, sizeof want, "%s/%s", root, id) >= (int)sizeof want || strcmp(target, want) != 0) return PROFILES_E_BAD_PATH;

    /* Registry first: a crash leaves an unlisted folder, never a listed profile without data. */
    Profile *p = find_mut(&reg, id);
    int idx = (int)(p - reg.p);
    for (int i = idx; i + 1 < reg.count; i++) reg.p[i] = reg.p[i + 1];
    reg.count--;
    int rc = profiles_save(&reg);
    if (rc != PROFILES_OK) return rc;
    if (nftw(target, rm_cb, 16, FTW_DEPTH | FTW_PHYS) != 0 && access(target, F_OK) == 0) return PROFILES_E_IO;
    return PROFILES_OK;
}

/* ---- setters ---- */
static int with_profile(const char *id, Profile **out, ProfileRegistry *reg)
{
    if (!arca_profile_valid(id)) return PROFILES_E_BAD_ID;
    int lr = profiles_load(reg);
    if (lr < 0) return PROFILES_E_IO;
    if (lr == 1) return PROFILES_E_NOT_FOUND;
    *out = find_mut(reg, id);
    return *out ? PROFILES_OK : PROFILES_E_NOT_FOUND;
}
int profiles_set_name(const char *id, const char *name)
{
    ProfileRegistry reg; Profile *p; int rc = with_profile(id, &p, &reg);
    if (rc) return rc;
    if (!profiles_name_valid(name)) return PROFILES_E_BAD_NAME;
    snprintf(p->name, sizeof p->name, "%s", name);
    return profiles_save(&reg);
}
int profiles_set_avatar(const char *id, int avatar)
{
    ProfileRegistry reg; Profile *p; int rc = with_profile(id, &p, &reg);
    if (rc) return rc;
    if (avatar < 1 || avatar > 12) return PROFILES_E_BAD_AVATAR;
    p->avatar = avatar;
    return profiles_save(&reg);
}
int profiles_set_kind(const char *id, ProfileKind kind)
{
    ProfileRegistry reg; Profile *p; int rc = with_profile(id, &p, &reg);
    if (rc) return rc;
    if (kind != PROFILE_NORMAL && kind != PROFILE_RESTRICTED) return PROFILES_E_BAD_VALUE;
    p->kind = kind;
    return profiles_save(&reg);
}

/* ---- profile.conf ---- */
int profiles_conf_load(const char *id, ProfileConf *c)
{
    memset(c, 0, sizeof *c);
    c->lock_min = LOCK_MIN_DEFAULT;
    const char *path = profiles_id_path(id, "profile.conf");
    if (!*path) return PROFILES_E_BAD_ID;
    char buf[1024];
    if (read_whole(path, buf, sizeof buf) < 0) return errno == ENOENT ? PROFILES_OK : PROFILES_E_IO;
    char *save = NULL;
    for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (!strncmp(l, "pin=", 4)) snprintf(c->pin, sizeof c->pin, "%s", l + 4);
        else if (!strncmp(l, "lock_min=", 9)) { int v = atoi(l + 9); c->lock_min = lock_min_valid(v) ? v : LOCK_MIN_DEFAULT; }
        else if (!strncmp(l, "pin_fails=", 10)) c->pin_fails = atoi(l + 10);
        else if (!strncmp(l, "pin_locked_until=", 17)) c->pin_locked_until = atol(l + 17);
    }
    return PROFILES_OK;
}
int profiles_conf_save(const char *id, const ProfileConf *c)
{
    const char *path = profiles_id_path(id, "profile.conf");
    if (!*path) return PROFILES_E_BAD_ID;
    for (const char *s = c->pin; *s; s++) if ((unsigned char)*s < 0x20) return PROFILES_E_BAD_VALUE;
    char buf[512];
    int n = snprintf(buf, sizeof buf, "pin=%s\nlock_min=%d\npin_fails=%d\npin_locked_until=%ld\n",
                     c->pin, c->lock_min, c->pin_fails, c->pin_locked_until);
    if (n < 0 || n >= (int)sizeof buf) return PROFILES_E_BAD_VALUE;
    if (arca_mkdirs(profiles_id_path(id, NULL)) != 0) return PROFILES_E_IO;
    return write_atomic(path, buf, (size_t)n);
}
int profiles_set_pin(const char *id, const char *hash)
{
    if (!hash || strlen(hash) >= PROFILE_PIN_MAX) return PROFILES_E_BAD_VALUE;
    ProfileRegistry reg; Profile *p;
    int rc = with_profile(id, &p, &reg);       /* only a registered profile gets a conf file */
    if (rc) return rc;
    ProfileConf c;
    rc = profiles_conf_load(id, &c);
    if (rc) return rc;
    snprintf(c.pin, sizeof c.pin, "%s", hash);
    c.pin_fails = 0;
    c.pin_locked_until = 0;
    return profiles_conf_save(id, &c);
}
int profiles_set_lock(const char *id, int minutes)
{
    if (!lock_min_valid(minutes)) return PROFILES_E_BAD_VALUE;
    ProfileConf c; int rc = profiles_conf_load(id, &c);
    if (rc) return rc;
    c.lock_min = minutes;
    return profiles_conf_save(id, &c);
}

/* ---- allowed list ---- */
int profiles_allowed_load(const char *id, char out[][PROFILE_STEM_MAX], int max)
{
    const char *path = profiles_id_path(id, "allowed");
    if (!*path) return PROFILES_E_BAD_ID;
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? 0 : PROFILES_E_IO;
    int n = 0;
    char line[PROFILE_STEM_MAX + 8];
    while (n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (stem_valid(line)) snprintf(out[n++], PROFILE_STEM_MAX, "%.*s", PROFILE_STEM_MAX - 1, line);
    }
    fclose(f);
    return n;
}
int profiles_allowed_save(const char *id, const char stems[][PROFILE_STEM_MAX], int n)
{
    const char *path = profiles_id_path(id, "allowed");
    if (!*path) return PROFILES_E_BAD_ID;
    if (n < 0 || n > PROFILE_ALLOWED_MAX) return PROFILES_E_BAD_VALUE;
    static char buf[PROFILE_ALLOWED_MAX * (PROFILE_STEM_MAX + 1) + 1];
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        if (!stem_valid(stems[i])) return PROFILES_E_BAD_VALUE;
        len += (size_t)snprintf(buf + len, sizeof buf - len, "%s\n", stems[i]);
    }
    if (arca_mkdirs(profiles_id_path(id, NULL)) != 0) return PROFILES_E_IO;
    return write_atomic(path, buf, len);
}

/* ---- parent PIN ---- */
int profiles_parent_pin_get(char *out, size_t cap)
{
    char buf[PROFILE_PIN_MAX + 8];
    if (cap) out[0] = '\0';
    int n = read_whole(profiles_parent_pin_path(), buf, sizeof buf);
    if (n < 0) return errno == ENOENT ? 1 : PROFILES_E_IO;
    buf[strcspn(buf, "\r\n")] = '\0';
    if (!buf[0]) return 1;
    snprintf(out, cap, "%s", buf);
    return 0;
}
int profiles_parent_pin_set(const char *pin)
{
    const char *path = profiles_parent_pin_path();
    if (!pin || !*pin) {
        int gone = unlink(path) == 0 || errno == ENOENT;
        profiles_parent_lock_save(0, 0);
        return gone ? PROFILES_OK : PROFILES_E_IO;
    }
    if (strlen(pin) >= PROFILE_PIN_MAX) return PROFILES_E_BAD_VALUE;
    for (const char *s = pin; *s; s++) if ((unsigned char)*s < 0x20) return PROFILES_E_BAD_VALUE;
    char buf[PROFILE_PIN_MAX + 2];
    int n = snprintf(buf, sizeof buf, "%s\n", pin);
    if (arca_mkdirs(profiles_dir_path()) != 0) return PROFILES_E_IO;
    int rc = write_atomic(path, buf, (size_t)n);
    if (rc == PROFILES_OK) profiles_parent_lock_save(0, 0);
    return rc;
}

const char *profiles_parent_lock_path(void)
{
    static char b[512];
    path_profiles(b, sizeof b, "parent.lock");
    return b;
}
int profiles_parent_lock_load(int *fails, long *locked_until)
{
    char buf[128];
    *fails = 0; *locked_until = 0;
    int n = read_whole(profiles_parent_lock_path(), buf, sizeof buf);
    if (n < 0) return errno == ENOENT ? PROFILES_OK : PROFILES_E_IO;
    char *save = NULL;
    for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (!strncmp(l, "fails=", 6)) *fails = atoi(l + 6);
        else if (!strncmp(l, "locked_until=", 13)) *locked_until = atol(l + 13);
    }
    return PROFILES_OK;
}
int profiles_parent_lock_save(int fails, long locked_until)
{
    const char *path = profiles_parent_lock_path();
    if (fails == 0 && locked_until == 0) return (unlink(path) == 0 || errno == ENOENT) ? PROFILES_OK : PROFILES_E_IO;
    char buf[96];
    int n = snprintf(buf, sizeof buf, "fails=%d\nlocked_until=%ld\n", fails, locked_until);
    if (arca_mkdirs(profiles_dir_path()) != 0) return PROFILES_E_IO;
    return write_atomic(path, buf, (size_t)n);
}

int profiles_lowest_free_avatar(const ProfileRegistry *reg)
{
    for (int a = 1; a <= 12; a++) {            /* twelve avatar icons */
        int used = 0;
        for (int i = 0; i < reg->count; i++) if (reg->p[i].avatar == a) used = 1;
        if (!used) return a;
    }
    return 1 + reg->count % 12;
}

int profiles_allowed_set(const char *id, const char *stem, int on)
{
    static char list[PROFILE_ALLOWED_MAX + 1][PROFILE_STEM_MAX];
    if (!stem || !stem_valid(stem)) return PROFILES_E_BAD_VALUE;
    int n = profiles_allowed_load(id, list, PROFILE_ALLOWED_MAX);
    if (n < 0) return n;
    int at = -1;
    for (int i = 0; i < n; i++) if (strcmp(list[i], stem) == 0) { at = i; break; }
    if (on) {
        if (at >= 0) return PROFILES_OK;
        if (n >= PROFILE_ALLOWED_MAX) return PROFILES_E_FULL;
        snprintf(list[n++], PROFILE_STEM_MAX, "%s", stem);
    } else {
        if (at < 0) return PROFILES_OK;
        for (int i = at; i < n - 1; i++) memcpy(list[i], list[i + 1], PROFILE_STEM_MAX);
        n--;
    }
    return profiles_allowed_save(id, (const char (*)[PROFILE_STEM_MAX])list, n);
}
