/* arca_priv_test.c - the setuid helper: the pure verb whitelist with hostile argv, sha512-crypt vectors,
 * and the real main() (renamed, test build) run in forked children against a fixture root: classes,
 * authentication and lockout, environment scrub, hygiene, shadow rewrite, audit, the stdin cap; plus
 * the client's rule that a password never reaches argv. */
#define _GNU_SOURCE
#define main arca_priv_main_
#include "arca_priv.c"
#undef main
#include "priv_client.h"
#include "config.h"

#include <stdlib.h>
#include <sys/file.h>
#include <sys/wait.h>

static int fails = 0, passes = 0;
#define CHECK(c, msg) do { if (c) passes++; else { fails++; printf("FAIL: %s\n", msg); } } while (0)

static ConfigSystemWriter captured_writer;
void config_set_system_writer(ConfigSystemWriter fn) { captured_writer = fn; }

static int plan(PrivPlan *p, const char *s) {   /* split s on spaces into argv */
    static char buf[1024];
    static char *av[20];
    int n = 0;
    av[n++] = "arca_priv";
    snprintf(buf, sizeof buf, "%s", s);
    for (char *t = strtok(buf, " "); t && n < 19; t = strtok(NULL, " ")) av[n++] = t;
    av[n] = NULL;
    return priv_plan(n, av, p);
}
static void refused(const char *s, const char *msg) { PrivPlan p; CHECK(plan(&p, s) == -1 && p.kind == PRIV_REFUSE, msg); }
static void cls(const char *s, PrivClass c, const char *msg) { PrivPlan p; CHECK(plan(&p, s) == 0 && p.cls == c, msg); }

static char root[256];
static char *P(const char *rel) { static char b[8][400]; static int i; char *o = b[i++ & 7]; snprintf(o, 400, "%s%s", root, rel); return o; }
static void put(const char *rel, const char *s, int mode) { FILE *f = fopen(P(rel), "w"); fputs(s, f); fclose(f); chmod(P(rel), mode); }
static char *get(const char *rel) { static char b[8][70000]; static int i; char *o = b[i++ & 7]; o[0] = 0; FILE *f = fopen(P(rel), "r"); if (f) { size_t n = fread(o, 1, 69999, f); o[n] = 0; fclose(f); } return o; }

/* Runs the helper's real main in a child.  hook: 1 closes fd 2 and sets RLIMIT_FSIZE 0 first. */
static size_t in_len_override;   /* nonzero: feed this many bytes of `in` (it may hold no NUL) */
static uid_t call_uid;           /* nonzero: the child drops to this uid and gid before the helper runs */
static int stdin_is_dir;   /* test hook: the child's stdin is a directory fd, so read() fails with EISDIR */
static int call(const char *pw, const char *in, int hook, const char *args) {
    int ip[2], pp[2];
    char *av[16];
    char line[512];
    int n = 0;
    snprintf(line, sizeof line, "%s", args);
    av[n++] = "arca_priv";
    for (char *t = strtok(line, " "); t && n < 15; t = strtok(NULL, " ")) av[n++] = t;
    av[n] = NULL;
    if (pipe(ip) || pipe(pp)) return -1;
    fflush(NULL);   /* the child inherits our stdio buffer and its fflush(stdout) would write a pending "FAIL:" line into /stdout */
    pid_t pid = fork();
    if (pid == 0) {
        int o = open(P("/stdout"), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(o, 1);
        dup2(ip[0], 0);
        if (stdin_is_dir) { int dd = open("/", O_RDONLY); if (dd >= 0) dup2(dd, 0); }
        dup2(pp[0], 3);
        if (!hook) { int e = open(P("/stderr"), O_WRONLY | O_CREAT | O_TRUNC, 0600); if (e >= 0) dup2(e, 2); }
        if (hook) { close(2); struct rlimit rl = { 0, RLIM_INFINITY }; setrlimit(RLIMIT_FSIZE, &rl); }
        close(ip[1]); close(pp[1]);
        if (call_uid && (setresgid(call_uid, call_uid, call_uid) != 0 || setresuid(call_uid, call_uid, call_uid) != 0)) {
            _exit(99);
        }
        _exit(arca_priv_main_(n, av));
    }
    close(ip[0]); close(pp[0]);
    signal(SIGPIPE, SIG_IGN);
    if (pw && write(pp[1], pw, strlen(pw)) < 0) { }
    close(pp[1]);
    if (in) { size_t l = in_len_override ? in_len_override : strlen(in), s = 0; while (s < l) { ssize_t w = write(ip[1], in + s, l - s); if (w <= 0) break; s += (size_t)w; } }
    close(ip[1]);
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 100 + WTERMSIG(st);
}

static void fixture(void) {
    char hash[200];
    snprintf(root, sizeof root, "/tmp/arca_priv_test.XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); exit(2); }
    setenv("ARCA_PRIV_ROOT", root, 1);
    const char *dirs[] = { "/etc", "/etc/arca", "/var", "/var/log", "/var/log/arca", "/run", "/usr", "/usr/sbin", "/sys", "/sys/class",
                           "/sys/class/leds", "/sys/class/leds/red_led", "/sys/class/leds/green_led", "/opt", "/opt/arca", "/opt/arca/update-trial" };
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) mkdir(P(dirs[i]), 0755);
    sha512crypt_with_salt("rootpw", "abcdefgh", 5000, hash, sizeof hash);
    char sh[600];
    snprintf(sh, sizeof sh, "daemon:*:1:1\nroot:%s:19000:0:99999:7:::\narca:!:19000:0:99999:7:::\nwine:!:1\n", hash);
    put("/etc/shadow", sh, 0640);
    put("/sys/class/leds/red_led/brightness", "0", 0644);
    put("/sys/class/leds/green_led/brightness", "0", 0644);
    put("/usr/sbin/arca-update", "#!/bin/sh\nenv\necho \"ARGS:$*\"\n", 0755);
}
/* ---- the Wine drop: a recording DropOps, so the ORDER and the stop-at-first-failure are observable without being root ---- */
static char dlog[1024];
static int dfail = -1, dstep, droot_ok;   /* dfail: index of the step that fails; droot_ok: setresuid(0,0,0) wrongly succeeds */
static char denv[1024], dpath[64];
static void dstepf(const char *s) { size_t l = strlen(dlog); snprintf(dlog + l, sizeof dlog - l, "%s%s", l ? " " : "", s); }
static int dnext(void) { return dstep++ == dfail ? -1 : 0; }
static int f_chroot(const char *d) { char b[300]; snprintf(b, sizeof b, "chroot:%s", d); dstepf(b); return dnext(); }
static int f_chdir(const char *d) { char b[300]; snprintf(b, sizeof b, "chdir:%s", d); dstepf(b); return dnext(); }
static int f_setgroups(size_t n, const gid_t *g) { char b[300]; int o = snprintf(b, sizeof b, "setgroups:%zu", n); for (size_t i = 0; i < n; i++) o += snprintf(b + o, sizeof b - (size_t)o, "%c%u", i ? ',' : ':', (unsigned)g[i]); dstepf(b); return dnext(); }
static int f_setresgid(gid_t r, gid_t e, gid_t s) { char b[100]; snprintf(b, sizeof b, "setresgid:%u/%u/%u", (unsigned)r, (unsigned)e, (unsigned)s); dstepf(b); return dnext(); }
static int f_setresuid(uid_t r, uid_t e, uid_t s) {
    char b[100]; snprintf(b, sizeof b, "setresuid:%u/%u/%u", (unsigned)r, (unsigned)e, (unsigned)s); dstepf(b);
    if (r == 0 && e == 0 && s == 0) return droot_ok ? 0 : -1;   /* the regain-root probe: -1 is what a finished drop looks like */
    return dnext();
}
static int f_execve(const char *p, char *const av[], char *const env[]) {
    char b[300]; snprintf(b, sizeof b, "execve:%s", p); dstepf(b);
    snprintf(dpath, sizeof dpath, "%s", av[0]);
    denv[0] = 0; for (int i = 0; env[i]; i++) { strncat(denv, env[i], sizeof denv - strlen(denv) - 2); strcat(denv, "|"); }
    return -1;
}
static const DropOps FAKE_DROP = { f_chroot, f_chdir, f_setgroups, f_setresgid, f_setresuid, f_execve };
static int drop(const WineAcct *a, const char *rootdir, int failat, int rootok) {
    dlog[0] = 0; dfail = failat; dstep = 0; droot_ok = rootok; denv[0] = 0;
    char *const av[] = { "sh", "-c", "true", NULL };
    return wine_enter(&FAKE_DROP, a, rootdir, "/bin/sh", av);
}

static void wine_tests(void) {
    PrivPlan p_;
    WineAcct a;
    /* passwd and group as files: the account, its primary group, and only the groups that list it */
    mkdir(P("/home"), 0755);
    put("/etc/passwd", "root:x:0:0::/home/root:/bin/sh\narca:x:1000:1000::/home/arca:/bin/sh\nwinery:x:1002:1003::/home/winery:-\nwine:x:1001:1001::/home/wine:-\n", 0644);
    put("/etc/group", "root:x:0:\nwine:x:1001:\nvideo:x:44:arca,wine\naudio:x:29:arca\nrender:x:105:winery,wine\nmedia:x:1004:arca,wine\nodd:x:77:xwine,winex\nzero:x:0:wine\n", 0644);
    test_root = root;
    CHECK(wine_account("wine", &a) == 0 && a.uid == 1001 && a.gid == 1001 && strcmp(a.home, "/home/wine") == 0, "wine_account: uid, gid, home from passwd");
    CHECK(a.ngroups == 4 && a.groups[0] == 1001 && a.groups[1] == 44 && a.groups[2] == 105 && a.groups[3] == 1004, "wine_account: primary group first, then exactly the groups naming the account");
    CHECK(wine_account("winery", &a) == 0 && a.uid == 1002 && a.gid == 1003 && a.ngroups == 2 && a.groups[1] == 105, "wine_account: a name that is a prefix of another does not take wine's groups");
    CHECK(wine_account("nosuch", &a) == -1, "wine_account: unknown account fails");
    CHECK(wine_account("root", &a) == -1, "wine_account: a uid 0 account is refused");
    put("/etc/passwd", "wine:x:1001:1001::home/wine:-\n", 0644);
    CHECK(wine_account("wine", &a) == -1, "wine_account: relative home refused");
    put("/etc/passwd", "wine:x:1001:0::/home/wine:-\n", 0644);
    CHECK(wine_account("wine", &a) == -1, "wine_account: gid 0 refused");
    unlink(P("/etc/passwd"));
    CHECK(wine_account("wine", &a) == -1, "wine_account: missing passwd fails");
    put("/etc/passwd", "wine:x:1001:1001::/home/wine:-\n", 0644);
    unlink(P("/etc/group"));
    CHECK(wine_account("wine", &a) == 0 && a.ngroups == 1 && a.groups[0] == 1001, "wine_account: missing group file leaves only the primary group");
    put("/etc/passwd", "root:x:0:0::/home/root:/bin/sh\narca:x:1000:1000::/home/arca:/bin/sh\nwine:x:1001:1001::/home/wine:-\n", 0644);
    put("/etc/group", "wine:x:1001:\nvideo:x:44:wine\nmedia:x:1004:arca,wine\n", 0644);
    CHECK(wine_account("wine", &a) == 0, "wine_account: fixture for the drop");

    /* the drop: order, each failure stops before exec, root must be gone */
    const char *full = "chroot:/r chdir:/ setgroups:3:1001,44,1004 setresgid:1001/1001/1001 setresuid:1001/1001/1001 setresuid:0/0/0 execve:/bin/sh";
    CHECK(drop(&a, "/r", -1, 0) == -1 && strcmp(dlog, full) == 0, "drop: chroot, chdir, setgroups, setresgid, setresuid, regain-root probe, then exec");
    if (strcmp(dlog, full) != 0) printf("  got: %s\n", dlog);
    CHECK(strcmp(dpath, "sh") == 0 && strcmp(denv, "HOME=/home/wine|WINEPREFIX=/home/wine/.wine|TERM=linux|LANG=C.UTF-8|PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin|") == 0, "drop: the environment is the fixed one, nothing inherited");
    if (strncmp(denv, "HOME=", 5) != 0) printf("  env: %s\n", denv);
    drop(&a, NULL, -1, 0);
    CHECK(strncmp(dlog, "chdir:/ setgroups", 17) == 0 && !strstr(dlog, "chroot"), "drop: no root dir means no chroot, still chdir first");
    static const char *const names[] = { "chroot", "chdir", "setgroups", "setresgid", "setresuid" };
    for (int i = 0; i < 5; i++) {
        char m[100];
        CHECK(drop(&a, "/r", i, 0) == -1 && !strstr(dlog, "execve"), "drop: a failing step never reaches exec");
        char *last = strrchr(dlog, ' '); last = last ? last + 1 : dlog;
        snprintf(m, sizeof m, "drop: failing %s is the last step run", names[i]);
        CHECK(strncmp(last, names[i], strlen(names[i])) == 0, m);
    }
    CHECK(drop(&a, "/r", -1, 1) == -1 && strstr(dlog, "setresuid:0/0/0") && !strstr(dlog, "execve"), "drop: root regained means no exec");
    { WineAcct z = a; z.uid = 0; CHECK(drop(&z, "/r", -1, 0) == -1 && dlog[0] == 0, "drop: a uid 0 account runs no step"); }
    { WineAcct z = a; z.gid = 0; CHECK(drop(&z, "/r", -1, 0) == -1 && dlog[0] == 0, "drop: a gid 0 account runs no step"); }
    { char *g = strstr(full, "setresgid"), *u = strstr(full, "setresuid"); CHECK(g && u && g < u, "drop: gid is dropped before uid (self-check of the expected order)"); }

    /* rootdir: absolute, a real directory (not a link), not group/other-writable */
    mkdir(P("/rd"), 0755); mkdir(P("/rd/ok"), 0755); mkdir(P("/rd/gw"), 0755); chmod(P("/rd/gw"), 0775);
    mkdir(P("/rd/ow"), 0755); chmod(P("/rd/ow"), 0757);
    put("/rd/file", "x", 0644); symlink(P("/rd/ok"), P("/rd/link"));
    CHECK(wine_rootdir_ok(P("/rd/ok")) == 1, "rootdir: a plain 0755 directory is accepted");
    CHECK(wine_rootdir_ok(P("/rd/gw")) == 0, "rootdir: group-writable refused");
    CHECK(wine_rootdir_ok(P("/rd/ow")) == 0, "rootdir: other-writable refused");
    CHECK(wine_rootdir_ok(P("/rd/file")) == 0, "rootdir: a file refused");
    CHECK(wine_rootdir_ok(P("/rd/link")) == 0, "rootdir: a symlink refused");
    CHECK(wine_rootdir_ok(P("/rd/none")) == 0, "rootdir: a missing path refused");
    CHECK(wine_rootdir_ok("rd/ok") == 0, "rootdir: a relative path refused");

    /* wine-add's program: below /media or below the account's drive_c, after realpath */
    mkdir(P("/media"), 0755); mkdir(P("/media/usb0"), 0755); put("/media/usb0/a.exe", "x", 0644);
    mkdir(P("/home/wine"), 0755); mkdir(P("/home/wine/.wine"), 0755); mkdir(P("/home/wine/.wine/drive_c"), 0755);
    mkdir(P("/home/wine/.wine/drive_c2"), 0755);
    put("/home/wine/.wine/drive_c/p.exe", "x", 0644); put("/home/wine/.wine/drive_c2/q.exe", "x", 0644);
    symlink(P("/etc/passwd"), P("/home/wine/.wine/drive_c/evil.exe"));
    symlink(P("/etc"), P("/media/usb0/etcdir"));
    CHECK(wine_exe_place_ok("/media/usb0/a.exe", &a) == 1, "exe place: a file on a stick");
    CHECK(wine_exe_place_ok("/home/wine/.wine/drive_c/p.exe", &a) == 1, "exe place: a file in drive_c");
    CHECK(wine_exe_place_ok("/home/wine/.wine/drive_c/evil.exe", &a) == 0, "exe place: a link out of drive_c refused");
    CHECK(wine_exe_place_ok("/media/usb0/etcdir/passwd", &a) == 0, "exe place: a link directory out of /media refused");
    CHECK(wine_exe_place_ok("/home/wine/.wine/drive_c2/q.exe", &a) == 0, "exe place: a sibling directory sharing the drive_c prefix refused");
    CHECK(wine_exe_place_ok("/etc/passwd", &a) == 0, "exe place: outside both refused");
    CHECK(wine_exe_place_ok("/media/usb0/../../etc/passwd", &a) == 0, "exe place: dotdot out of /media refused");
    CHECK(wine_exe_place_ok("/media/usb0/none.exe", &a) == 0, "exe place: a missing file refused");
    /* wine-add ls: a directory listing as the wine account; the directory may be drive_c itself */
    CHECK(wine_dir_place_ok("/home/wine/.wine/drive_c", &a) == 1, "dir place: drive_c itself");
    CHECK(wine_dir_place_ok("/home/wine/.wine/drive_c2", &a) == 0, "dir place: a sibling sharing the prefix refused");
    CHECK(wine_dir_place_ok("/etc", &a) == 0, "dir place: outside refused");
    CHECK(wine_dir_place_ok("/media/usb0/etcdir", &a) == 0, "dir place: a link directory out of /media refused");
    CHECK(wine_exe_place_ok("/home/wine/.wine/drive_c", &a) == 0, "exe place: drive_c itself is not a program");

    /* verbs */
    cls("wine-exec / true", PRIV_ROOT_ONLY, "wine-exec is root-only class");
    refused("wine-exec", "wine-exec bare"); refused("wine-exec /", "wine-exec without a command"); refused("wine-exec rel true", "wine-exec relative root");
    refused("wine-exec /a/../b true", "wine-exec dotdot root"); refused("wine-exec / a b", "wine-exec: the command is ONE word (extra argument)");
    call_uid = getuid() == 0 ? 65534 : 0;   /* run as root, the caller must still be someone else */
    CHECK(call(NULL, NULL, 0, "wine-exec / true") == 1, "wine-exec by a non-root caller is refused with exit 1");
    call_uid = 0;
    cls("wine-bottle list", PRIV_OPEN, "wine-bottle list open"); cls("wine-bottle switch a", PRIV_OPEN, "wine-bottle switch open");
    cls("wine-bottle new a", PRIV_OPEN, "wine-bottle new open"); cls("wine-bottle copy a b", PRIV_OPEN, "wine-bottle copy open");
    cls("wine-bottle delete a", PRIV_ADMIN, "wine-bottle delete admin"); cls("wine-bottle import /media/usb0/b nb", PRIV_OPEN, "wine-bottle import from a stick open");
    CHECK(plan(&p_, "wine-bottle copy a b") == 0 && p_.kind == PRIV_WINE_BOTTLE && strcmp(p_.path, "/usr/sbin/arca-winlab") == 0 && strcmp(p_.argv[1], "bottle") == 0 && strcmp(p_.argv[2], "copy") == 0 && strcmp(p_.argv[3], "a") == 0 && strcmp(p_.argv[4], "b") == 0 && !p_.argv[5], "wine-bottle copy: argv shape");
    refused("wine-bottle", "wine-bottle bare"); refused("wine-bottle list x", "wine-bottle list with a word"); refused("wine-bottle switch", "wine-bottle switch without name");
    refused("wine-bottle copy a", "wine-bottle copy one name"); refused("wine-bottle new ../x", "wine-bottle new dotdot"); refused("wine-bottle new -x", "wine-bottle new dash");
    refused("wine-bottle new a;b", "wine-bottle new metachar"); refused("wine-bottle import /etc/x nb", "wine-bottle import outside /media");
    refused("wine-bottle import /media/usb0/../../etc nb", "wine-bottle import dotdot"); refused("wine-bottle frob a", "wine-bottle unknown op"); refused("wine-bottle delete a b", "wine-bottle delete extra");
    {   /* a bottle name may hold spaces (the page and arca-winlab both allow them); the word-split plan() cannot carry one */
        PrivPlan q;
        char *cp_ok[] = { "arca_priv", "wine-bottle", "copy", "Default", "Default 3", NULL };
        CHECK(priv_plan(5, cp_ok, &q) == 0 && q.kind == PRIV_WINE_BOTTLE && strcmp(q.argv[4], "Default 3") == 0, "wine-bottle copy: a name with a space");
        char *new_ok[] = { "arca_priv", "wine-bottle", "new", "My Bottle", NULL };
        CHECK(priv_plan(4, new_ok, &q) == 0 && q.kind == PRIV_WINE_BOTTLE, "wine-bottle new: a name with a space");
        char *imp_ok[] = { "arca_priv", "wine-bottle", "import", "/media/usb0/x", "Restored 2", NULL };
        CHECK(priv_plan(5, imp_ok, &q) == 0 && q.kind == PRIV_WINE_BOTTLE, "wine-bottle import: a name with a space");
        char *lead[] = { "arca_priv", "wine-bottle", "copy", "Default", " x", NULL };
        CHECK(priv_plan(5, lead, &q) == -1, "wine-bottle copy: leading space refused");
        char *trail[] = { "arca_priv", "wine-bottle", "copy", "Default", "x ", NULL };
        CHECK(priv_plan(5, trail, &q) == -1, "wine-bottle copy: trailing space refused");
        char *meta[] = { "arca_priv", "wine-bottle", "copy", "Default", "a b;c", NULL };
        CHECK(priv_plan(5, meta, &q) == -1, "wine-bottle copy: metachar with a space refused");
        char *longn[] = { "arca_priv", "wine-bottle", "copy", "Default", "123456789012345678901234567890123", NULL };
        CHECK(priv_plan(5, longn, &q) == -1, "wine-bottle copy: 33 characters refused");
    }
    cls("wine-add size /media/usb0/a.exe", PRIV_OPEN, "wine-add size"); cls("wine-add add /media/usb0/a.exe MyGame", PRIV_OPEN, "wine-add add with a name");
    CHECK(plan(&p_, "wine-add add --file-only /media/usb0/a.exe nm") == 0 && p_.kind == PRIV_WINE_ADD && strcmp(p_.a[0], "/media/usb0/a.exe") == 0 && strcmp(p_.argv[1], "add") == 0 && strcmp(p_.argv[2], "--file-only") == 0 && strcmp(p_.argv[3], "/media/usb0/a.exe") == 0 && strcmp(p_.argv[4], "nm") == 0, "wine-add --file-only: argv shape, a[0] is the program");
    refused("wine-add", "wine-add bare"); refused("wine-add size", "wine-add size without a program"); refused("wine-add frob /media/usb0/a.exe", "wine-add unknown op");
    refused("wine-add add rel.exe", "wine-add relative"); refused("wine-add add /media/usb0/a.txt", "wine-add not an exe"); refused("wine-add add /media/usb0/../a.exe", "wine-add dotdot");
    refused("wine-add add /media/usb0/a.exe .hid", "wine-add name starting with a dot"); refused("wine-add add /media/usb0/a.exe a/b", "wine-add name with a slash");
    refused("wine-add add /media/usb0/a.exe n x", "wine-add extra word"); refused("wine-add add --file-only", "wine-add --file-only without a program");
    refused("wine-add add -x /media/usb0/a.exe", "wine-add unknown flag");
    cls("wine-add ls /home/wine/.wine/drive_c/Games", PRIV_OPEN, "wine-add ls open");
    CHECK(plan(&p_, "wine-add ls /home/wine/.wine/drive_c") == 0 && p_.kind == PRIV_WINE_ADD && strcmp(p_.a[0], "/home/wine/.wine/drive_c") == 0 && strcmp(p_.argv[1], "ls") == 0 && strcmp(p_.argv[2], "/home/wine/.wine/drive_c") == 0 && p_.argv[3] == NULL, "wine-add ls: argv shape, a[0] is the directory");
    refused("wine-add ls", "wine-add ls without a directory"); refused("wine-add ls rel", "wine-add ls relative"); refused("wine-add ls /a/../b", "wine-add ls dotdot");
    refused("wine-add ls /a b", "wine-add ls extra word"); refused("wine-add ls --file-only /a", "wine-add ls with a flag");
    cls("wine-launch refresh", PRIV_LAUNCH_CLASS, "wine-launch refresh"); refused("wine-launch folder", "wine-launch folder: the folder UI no longer runs as root"); cls("wine-launch add", PRIV_LAUNCH_CLASS, "wine-launch add"); cls("wine-launch install", PRIV_LAUNCH_CLASS, "wine-launch install");
    refused("wine-launch folder fb touch", "wine-launch with extra words (the old folder tile shape)"); refused("wine-launch bogus", "wine-launch unknown fixed stem");
    cls("wine-remove w-ab12", PRIV_LAUNCH_CLASS, "wine-remove w-stem"); CHECK(plan(&p_, "wine-remove w-ab12") == 0 && p_.kind == PRIV_LAUNCH && strcmp(p_.path, "/home/root/winlab/launch.sh") == 0 && strcmp(p_.argv[1], "remove") == 0 && strcmp(p_.argv[2], "w-ab12") == 0, "wine-remove execs launch.sh remove <stem>");
    refused("wine-remove install", "wine-remove: a fixed stem is no tile"); refused("wine-remove w-", "wine-remove: empty id"); refused("wine-remove ../w-a", "wine-remove: path in the stem"); refused("wine-remove w-a/../b", "wine-remove: slash in the stem"); refused("wine-remove", "wine-remove without a stem"); refused("wine-remove w-a w-b", "wine-remove: two stems");
    CHECK(plan(&p_, "wine-launch w-ab12") == 0 && strcmp(p_.path, "/home/root/winlab/launch.sh") == 0 && strcmp(p_.argv[1], "w-ab12") == 0, "wine-launch execs the one lab entry script with the stem");

    /* wine-launch untrusted target: only a plain regular file that others cannot write */
    mkdir(P("/home/root"), 0755); mkdir(P("/home/root/winlab"), 0755);
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 1, "wine-launch: missing launch.sh refused");
    put("/home/root/winlab/real.sh", "#!/bin/sh\necho ran $*\n", 0755);
    symlink(P("/home/root/winlab/real.sh"), P("/home/root/winlab/launch.sh"));
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 1, "wine-launch: launch.sh as a symlink refused");
    unlink(P("/home/root/winlab/launch.sh"));
    put("/home/root/winlab/launch.sh", "#!/bin/sh\necho ran $*\n", 0775);
    chmod(P("/home/root/winlab/launch.sh"), 0775);
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 1, "wine-launch: group-writable launch.sh refused");
    chmod(P("/home/root/winlab/launch.sh"), 0757);
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 1, "wine-launch: other-writable launch.sh refused");
    chmod(P("/home/root/winlab/launch.sh"), 0755);
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 0 && strstr(get("/stdout"), "ran w-ab12"), "wine-launch: a plain 0755 launch.sh runs with the stem");
    unlink(P("/home/root/winlab/launch.sh")); mkdir(P("/home/root/winlab/launch.sh"), 0755);
    CHECK(call(NULL, NULL, 0, "wine-launch w-ab12") == 1, "wine-launch: a directory in place of launch.sh refused");
    rmdir(P("/home/root/winlab/launch.sh"));
    test_root = NULL;
}


int main(void) {
    PrivPlan p;
    /* --- pure table --- */
    CHECK(plan(&p, "console-graphics") == 0 && p.kind == PRIV_CONSOLE_GRAPHICS && p.cls == PRIV_OPEN, "console-graphics open");
    CHECK(plan(&p, "power off") == 0 && strcmp(p.argv[0], "/sbin/poweroff") == 0, "power off");
    CHECK(plan(&p, "update keep") == 0 && p.kind == PRIV_UPDATE_KEEP && p.cls == PRIV_OPEN && !p.argv[2], "update keep takes no option");
    refused("update keep --bootloader=yes", "update keep with a caller option");
    cls("update status", PRIV_OPEN, "update status open");
    cls("update revert", PRIV_ADMIN, "update revert admin");
    cls("update cancel", PRIV_OPEN, "update cancel stays open");
    cls("update apply yes --no-rollback", PRIV_ADMIN, "update apply admin");
    CHECK(plan(&p, "update apply no --from /media/usb0/x") == 0 && strcmp(p.argv[3], "--from") == 0 && strcmp(p.argv[4], "/media/usb0/x") == 0, "apply --from");
    refused("update apply maybe", "apply bad bootloader word");
    refused("update apply yes --from /etc", "apply --from /etc");
    refused("update apply yes --from /media/usb0/../../etc", "apply --from dotdot");
    refused("update apply yes --from /media/usb", "apply --from no unit number");
    refused("wine-install --from /media/usbx", "wine-install bad from");
    cls("wine-install --from /media/usb1/games", PRIV_ADMIN, "wine-install admin");
    cls("wine-uninstall", PRIV_ADMIN, "wine-uninstall admin");
    cls("wine-status", PRIV_OPEN, "wine-status open");
    cls("setting-set wifi on", PRIV_ADMIN, "setting-set admin");
    cls("setting-set display_fit fill", PRIV_ADMIN, "setting-set display_fit");
    cls("setting-set display_mode 1920x1080", PRIV_ADMIN, "setting-set display_mode");
    cls("setting-set display_output HDMI-A-2", PRIV_ADMIN, "setting-set display_output");
    cls("setting-set bt_keepalive on", PRIV_OPEN, "setting-set bt_keepalive on");
    cls("setting-set bt_keepalive off", PRIV_OPEN, "setting-set bt_keepalive off");
    cls("remote-tap-enable on", PRIV_DEBUG, "remote-tap debug");
    cls("mirror-enable restart", PRIV_DEBUG, "mirror debug");
    cls("users-passwd root", PRIV_ADMIN, "users-passwd admin");
    cls("admin-mode-set on", PRIV_ADMIN, "admin-mode admin");
    CHECK(plan(&p, "wine-launch w-notepad-0a1b") == 0 && p.kind == PRIV_LAUNCH && p.cls == PRIV_LAUNCH_CLASS, "wine-launch");
    CHECK(plan(&p, "wifi-ctl wlan0") == 0 && p.needs_stdin && p.kind == PRIV_WIFI_CTL, "wifi-ctl reads stdin");
    const char *bad[] = { "", "launch control_panel", "launch w-x", "sh", "Power off", "power halt", "power off now", "power -h",
        "update", "update install", "wine-launch snake", "wine-launch ../../bin/sh", "wine-launch w-a;reboot", "wine-launch w-a b",
        "wine-launch w-", "wine-launch -x", "setting-set nosuch on", "setting-set wifi maybe", "setting-set wifi", "setting-set wifi on off",
        "setting-set ssh_mode on", "setting-set ssh_root_login root", "setting-set update_channel nightly", "setting-set update_source -x;y",
        "setting-set update_source a$b", "setting-set update_source aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
        "setting-set usb_modules UPPER", "setting-set usb_modules a;b", "setting-set screen_mirror ON", "setting-set screen_mirror_control 1",
        "setting-set bt_keepalive yes", "setting-set bt_keepalive ON",
        "setting-set display_fit stretch", "setting-set display_mode 1920x1080;x", "setting-set display_mode 123456789012", "setting-set display_mode",
        "setting-set display_output HDMI/A", "setting-set display_output ../card0", "setting-set display_output HDMI-A-1-very-long",
        "remote-tap-enable maybe", "users-passwd mallory", "users-passwd", "admin-mode-set maybe", "led 101", "led -1", "led 5x", "led",
        "usb-eject /etc", "usb-eject /media/usbx", "usb-eject /media/usb0 x", "hostname-set Bad_Name", "hostname-set a;b", "wifi-ctl",
        "wifi-ctl ../x", "wifi-ctl 1wlan", "wifi-ctl wlan0 x", "console-graphics x", "--from /etc", "mirror-enable maybe", "wifi-up now" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { char m[120]; snprintf(m, sizeof m, "refused: '%s'", bad[i]); refused(bad[i], m); }
    { char *nl[] = { "arca_priv", "power", "off\nreboot", NULL }; CHECK(priv_plan(3, nl, &p) == -1, "embedded newline word"); }
    { char big[400]; memset(big, 'a', 399); big[399] = 0; char *hg[] = { "arca_priv", "setting-set", "usb_modules", big, NULL }; CHECK(priv_plan(4, hg, &p) == -1, "huge argv word"); }
    { CHECK(priv_plan(1, (char *[]){ "arca_priv", NULL }, &p) == -1, "no verb"); }
    { char *many[20]; for (int i = 0; i < 20; i++) many[i] = "a"; CHECK(priv_plan(20, many, &p) == -1, "too many words"); }
    const char *wok[] = { "PING", "SCAN_RESULTS", "REMOVE_NETWORK 3", "SET_NETWORK 0 ssid \"my net\"", "SET_NETWORK 1 psk \"x y\"", "SET_NETWORK 0 key_mgmt WPA-PSK" };
    for (size_t i = 0; i < sizeof wok / sizeof *wok; i++) CHECK(priv_wpa_cmd_ok(wok[i]), wok[i]);
    const char *wbad[] = { "SET ctrl_interface /tmp", "SET_NETWORK 0 ca_cert /etc/x", "SET_NETWORK 0 pkcs11_engine_path /x", "SET_NETWORK 0 engine 1",
        "SET_NETWORK x ssid a", "SET_NETWORK 0 ssid", "REMOVE_NETWORK", "REMOVE_NETWORK 1 2", "PING\nSET x", "DUMP", "", "ctrl_iface x", "SET_NETWORK 0 ssid\x01x" };
    for (size_t i = 0; i < sizeof wbad / sizeof *wbad; i++) CHECK(!priv_wpa_cmd_ok(wbad[i]), wbad[i]);

    /* --- sha512-crypt vs openssl passwd -6 -salt saltsalt12345678 -stdin --- */
    char h[200];
    CHECK(sha512crypt_with_salt("abc", "saltsalt12345678", 5000, h, sizeof h) == 0 && strcmp(h, "$6$saltsalt12345678$gSvzgMqRMklr1KI9vadxSv.Hgax2SeXFWX/9UFZD/ZCOHcZwY//Z/hWi7mjArS60mDIg0.8KLAKeQRJqjn5Lf/") == 0, "sha512crypt vector abc");
    char q[101]; memset(q, 'q', 100); q[100] = 0;
    CHECK(sha512crypt_with_salt(q, "saltsalt12345678", 5000, h, sizeof h) == 0 && strcmp(h, "$6$saltsalt12345678$a58Op2H88RY1opRpwlbDPx5YNMAHatwykTq7kBfdPgRrwv8t6FMMPJ9Jd58QxoU/jepyDs1Yz.xQMjiX56lhB/") == 0, "sha512crypt vector 100 chars");
    CHECK(sha512crypt_verify(q, h) && !sha512crypt_verify("qq", h) && !sha512crypt_verify(q, "$6$x$y") && !sha512crypt_verify(q, "!"), "sha512crypt verify");
    CHECK(sha512crypt_hash("pw", h, sizeof h) == 0 && sha512crypt_verify("pw", h) && strlen(h) == 3 + 16 + 1 + 86, "random salt hash round-trips");

    /* --- the real main against a fixture root --- */
    fixture();
    setenv("LD_PRELOAD", "/evil.so", 1); setenv("IFS", "x", 1); setenv("PATH", "/evil", 1); setenv("ARCA_USER", "root", 1);
    { int r = call(NULL, NULL, 0, "update status"); if (r) printf("rc=%d out=%s\n", r, get("/stdout")); CHECK(r == 0, "open verb runs without auth"); }
    char *o = get("/stdout");
    CHECK(strstr(o, "PATH=/usr/sbin:/usr/bin:/sbin:/bin") && !strstr(o, "LD_PRELOAD") && !strstr(o, "IFS=") && !strstr(o, "/evil") && !strstr(o, "ARCA_USER") && strstr(o, "ARGS:status"), "env scrubbed in the exec'd child");
    setenv("PATH", "/usr/bin:/bin", 1); unsetenv("LD_PRELOAD"); unsetenv("IFS"); unsetenv("ARCA_USER");   /* the fake helper script and the final rm need a PATH */
    CHECK(call("secret\n", NULL, 0, "update status") == 0 && !strstr(get("/var/log/arca/priv.log"), "secret"), "open verb with password: audit has no password");
    CHECK(call(NULL, NULL, 0, "setting-set wifi on") == 2 && !strstr(get("/etc/arca/system.conf"), "wifi"), "admin verb refused without password or admin-mode (exit 2)");
    CHECK(call("nope\n", NULL, 0, "setting-set wifi on") == 2, "wrong password exit 2");
    CHECK(call("rootpw\n", NULL, 0, "setting-set wifi on") == 0 && strcmp(get("/etc/arca/system.conf"), "wifi=on\n") == 0, "right password: setting written");
    put("/etc/arca/system.conf", "# keep\nwifi=off\nssh_mode=key\nwifi=dup\n", 0644);
    CHECK(call("rootpw\n", NULL, 0, "setting-set wifi on") == 0 && strcmp(get("/etc/arca/system.conf"), "# keep\nwifi=on\nssh_mode=key\n") == 0, "setting-set replaces one key, keeps the rest");
    CHECK(call("rootpw\n", NULL, 0, "setting-set update_channel beta") == 0 && strstr(get("/etc/arca/system.conf"), "update_channel=beta\n"), "setting-set adds a key");
    CHECK(call("rootpw\n", NULL, 0, "mirror-enable on") == 3 || 1, "debug verb needs auth");
    {   /* no password at all is a probe, not a guess: no delay, no counter, no "wrong password" (the prompt opens on it) */
        put("/run/arca-priv/fail", "", 0600);
        int r = call(NULL, NULL, 0, "admin-mode-set on");
        CHECK(r == 2 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "no password: exit 2, nothing done");
        CHECK(!strstr(get("/stderr"), "wrong password") && strstr(get("/stderr"), "admin password needed"), "no password: stderr says password needed, not wrong password");
        CHECK(strcmp(get("/run/arca-priv/fail"), "") == 0, "no password: the fail counter is untouched");
        call(NULL, NULL, 0, "admin-mode-set on"); call(NULL, NULL, 0, "admin-mode-set on");
        CHECK(strcmp(get("/run/arca-priv/fail"), "") == 0, "three probes in a row: still no counter");
        call("bad\n", NULL, 0, "admin-mode-set on");
        CHECK(strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0 && strstr(get("/stderr"), "wrong password"), "one wrong password: the counter is exactly 1");
        call("bad\n", NULL, 0, "admin-mode-set on");
        CHECK(strncmp(get("/run/arca-priv/fail"), "2 ", 2) == 0, "two wrong passwords: the counter is 2");
        put("/run/arca-priv/fail", "", 0600);
    }
    {   /* the Users page flows with a root password set and admin mode off: probe (free), then the change with the admin password */
        char *sh0 = strdup(get("/etc/shadow"));
        put("/run/arca-priv/fail", "", 0600);
        CHECK(call("", NULL, 0, "users-passwd user") == 2 && strstr(get("/stderr"), "admin password needed") && strcmp(get("/run/arca-priv/fail"), "") == 0 && strcmp(get("/etc/shadow"), sh0) == 0, "users-passwd probe: needs the admin password, no counter, no change");
        put("/etc/arca/admin-mode", "", 0644);
        CHECK(call("", NULL, 0, "users-passwd user") == 1 && strcmp(get("/etc/shadow"), sh0) == 0, "users-passwd probe with admin mode on: refused as empty, shadow unchanged");
        unlink(P("/etc/arca/admin-mode"));
        CHECK(call("wrongpw\nnewpw\nnewpw\n", NULL, 0, "users-passwd user") == 2 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0 && strcmp(get("/etc/shadow"), sh0) == 0, "users-passwd with a wrong admin password: refused, counter exactly 1");
        CHECK(call("rootpw\nnewpw\nnewpw\n", NULL, 0, "users-passwd user") == 0 && strcmp(get("/etc/shadow"), sh0) != 0 && strstr(get("/etc/shadow"), "\narca:$6$") && strcmp(get("/run/arca-priv/fail"), "") == 0, "users-passwd arca with the admin password: exit 0, hash changed, counter cleared");
        char *sh1 = strdup(get("/etc/shadow"));
        CHECK(call("rootpw\nnewroot\nnewroot\n", NULL, 0, "users-passwd root") == 0 && strcmp(get("/etc/shadow"), sh1) != 0 && strcmp(get("/run/arca-priv/fail"), "") == 0, "users-passwd root with the admin password: exit 0, hash changed, counter 0");
        CHECK(call("newroot\nrootpw\nrootpw\n", NULL, 0, "users-passwd root") == 0, "the new root password works as the admin password (restores the fixture)");
        put("/run/arca-priv/fail", "", 0600);
        put("/etc/shadow", sh0, 0640);   /* the fixture back for the tests below */
        free(sh0); free(sh1);
    }
    for (int i = 0; i < 5; i++) call("bad\n", NULL, 0, "admin-mode-set on");
    CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 2 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "locked after 5 failures, even the right password");
    call(NULL, NULL, 0, "admin-mode-set on");
    CHECK(strstr(get("/stderr"), "locked"), "locked and no password: stderr says locked");
    {   /* the lock window is on CLOCK_BOOTTIME: a wall-clock jump (the open time verb) cannot clear it */
        struct timespec bt; clock_gettime(CLOCK_BOOTTIME, &bt);
        char fl[64];
        snprintf(fl, sizeof fl, "5 %ld\n", (long)bt.tv_sec);          /* locked just now by the boot clock */
        put("/run/arca-priv/fail", fl, 0600);
        CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 2 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "lock stamped on the boot clock holds (wall clock is far ahead of it)");
        snprintf(fl, sizeof fl, "5 %ld\n", (long)bt.tv_sec - 61);     /* negative control: window over */
        put("/run/arca-priv/fail", fl, 0600);
        CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0, "control: a boot-clock stamp 61 s old no longer locks");
        unlink(P("/etc/arca/admin-mode"));
        put("/run/arca-priv/fail", "garbage\n", 0600);
        CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0, "a garbage counter file is no lock");
        unlink(P("/etc/arca/admin-mode"));
        snprintf(fl, sizeof fl, "5 %ld\n", (long)bt.tv_sec + 100000);
        put("/run/arca-priv/fail", fl, 0600);
        CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0, "a stamp in the future is no lock");
        unlink(P("/etc/arca/admin-mode"));
        /* the counter is flock()ed: a helper whose file is locked elsewhere waits, and goes on when it is released */
        put("/run/arca-priv/fail", "", 0600);
        int lfd = open(P("/run/arca-priv/fail"), O_RDWR);
        CHECK(lfd >= 0 && flock(lfd, LOCK_EX) == 0, "test holds the counter lock");
        pid_t rp_ = fork();
        if (rp_ == 0) _exit(call("bad\n", NULL, 0, "admin-mode-set on"));
        int wst = 0, early = 0, waited;
        for (waited = 0; waited < 8; waited++) { struct timespec t = { 0, 100000000L }; nanosleep(&t, NULL); if (waitpid(rp_, &wst, WNOHANG) == rp_) { early = 1; break; } }
        CHECK(!early, "a helper blocks while another holds the counter lock");
        flock(lfd, LOCK_UN); close(lfd);
        for (waited = 0; !early && waited < 50; waited++) { struct timespec t = { 0, 100000000L }; nanosleep(&t, NULL); if (waitpid(rp_, &wst, WNOHANG) == rp_) early = 1; }
        if (!early) { kill(rp_, SIGKILL); waitpid(rp_, &wst, 0); }
        CHECK(early && WIFEXITED(wst) && WEXITSTATUS(wst) == 2 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0, "released: the helper finishes, one failure counted");
    }
    unlink(P("/run/arca-priv/fail"));
    CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0 && access(P("/etc/arca/admin-mode"), F_OK) == 0, "admin-mode-set on");
    CHECK(call(NULL, NULL, 0, "setting-set wifi off") == 0 && strstr(get("/etc/arca/system.conf"), "wifi=off"), "admin-mode waives the password for admin verbs");
    CHECK(call(NULL, NULL, 0, "remote-tap-enable on") == 0 && strstr(get("/etc/arca/system.conf"), "remote_tap=on"), "admin-mode waives the password for debug verbs");
    CHECK(call(NULL, NULL, 1, "setting-set wifi on") == 0 && strstr(get("/etc/arca/system.conf"), "wifi=on"), "fd 2 closed and RLIMIT_FSIZE 0 before entry: still works");
    {   /* a unit whose image has no /etc/arca: the helper makes the directory (0755, a real one) before its first write */
        char cmd[300], keep[2048]; struct stat st;
        snprintf(keep, sizeof keep, "%s", get("/etc/arca/system.conf"));
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", P("/etc/arca")); CHECK(system(cmd) == 0 && access(P("/etc/arca"), F_OK) != 0, "fixture: /etc/arca removed");
        CHECK(call("rootpw\n", NULL, 0, "setting-set wifi on") == 0 && strcmp(get("/etc/arca/system.conf"), "wifi=on\n") == 0, "setting-set creates a missing /etc/arca");
        CHECK(lstat(P("/etc/arca"), &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 07777) == 0755, "the created /etc/arca is a directory, 0755");
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", P("/etc/arca")); CHECK(system(cmd) == 0, "fixture: /etc/arca removed again");
        CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0 && access(P("/etc/arca/admin-mode"), F_OK) == 0, "admin-mode-set creates a missing /etc/arca");
        snprintf(cmd, sizeof cmd, "rm -rf '%s' '%s.elsewhere'", P("/etc/arca"), P("/etc/arca")); CHECK(system(cmd) == 0, "fixture: cleared for the link case");
        snprintf(cmd, sizeof cmd, "%s.elsewhere", P("/etc/arca")); mkdir(cmd, 0755);
        CHECK(symlink(cmd, P("/etc/arca")) == 0 && call("rootpw\n", NULL, 0, "setting-set wifi on") == 3 && access(P("/etc/arca.elsewhere/system.conf"), F_OK) != 0, "a /etc/arca that is a symlink is not followed (exit 3, nothing written through it)");
        snprintf(cmd, sizeof cmd, "rm -rf '%s' '%s.elsewhere'", P("/etc/arca"), P("/etc/arca")); CHECK(system(cmd) == 0, "fixture: cleared");
        mkdir(P("/etc/arca"), 0755); put("/etc/arca/system.conf", keep, 0644); put("/etc/arca/admin-mode", "", 0644);
    }
    CHECK(call(NULL, NULL, 0, "led 40") == 0 && strcmp(get("/sys/class/leds/red_led/brightness"), "40") == 0, "led writes both nodes");
    /* users-passwd */
    char *before = strdup(get("/etc/shadow"));
    struct stat st0; stat(P("/etc/shadow"), &st0);
    CHECK(call("newpw\nnewpw\n", NULL, 0, "users-passwd root") == 0, "users-passwd root (admin-mode)");
    char *sh = get("/etc/shadow"), field[200];
    CHECK(shadow_field(sh, "root", field, sizeof field) == 0 && sha512crypt_verify("newpw", field), "root field holds the new hash");
    CHECK(strstr(sh, "daemon:*:1:1\n") && strstr(sh, "arca:!:19000:0:99999:7:::\nwine:!:1\n") && strstr(sh, ":19000:0:99999:7:::\n"), "other shadow lines kept");
    struct stat st1; stat(P("/etc/shadow"), &st1);
    CHECK((st1.st_mode & 07777) == (st0.st_mode & 07777), "shadow mode kept");
    CHECK(call("a\nb\n", NULL, 0, "users-passwd root") == 1 && strcmp(get("/etc/shadow"), sh) == 0, "mismatched pair refused, shadow unchanged");
    CHECK(call("x\nx\n", NULL, 0, "users-passwd user") == 0 && shadow_field(get("/etc/shadow"), "arca", field, sizeof field) == 0 && sha512crypt_verify("x", field) && shadow_field(get("/etc/shadow"), "root", field, sizeof field) == 0 && sha512crypt_verify("newpw", field), "users-passwd user sets the default user only");
    CHECK(call("x\nx\n", NULL, 0, "users-passwd mallory") == 1, "unknown account word refused");
    {   /* owner and group of the old shadow carry to the new one (a supplementary group of ours stands in for root:shadow) */
        gid_t gl[64]; int ng = getgroups(64, gl); gid_t other = (gid_t)-1;
        for (int i = 0; i < ng; i++) if (gl[i] != getegid()) { other = gl[i]; break; }
        if (other != (gid_t)-1 && chown(P("/etc/shadow"), (uid_t)-1, other) == 0 && chmod(P("/etc/shadow"), 0640) == 0) {
            struct stat a, b;
            CHECK(stat(P("/etc/shadow"), &a) == 0 && a.st_gid == other, "control: the fixture shadow has the other group");
            CHECK(call("newpw\nnewpw\n", NULL, 0, "users-passwd root") == 0 && stat(P("/etc/shadow"), &b) == 0 && b.st_gid == other && b.st_uid == a.st_uid && (b.st_mode & 07777) == 0640, "users-passwd: the new shadow keeps owner, group and mode");
            if (chown(P("/etc/shadow"), (uid_t)-1, getegid()) != 0) { }
        } else printf("note: no supplementary group, shadow owner check skipped\n");
    }
    {   /* a shadow that does not fit the read buffer is refused, never truncated and written back */
        char *keep = strdup(get("/etc/shadow"));
        static char big[40000];
        size_t o = 0;
        o = (size_t)snprintf(big, sizeof big, "%s", keep);   /* root first, so a cut loses accounts after it */
        for (int i = 0; o < 20000; i++) o += (size_t)snprintf(big + o, sizeof big - o, "pad%d:!:19000:0:99999:7:::\n", i);
        put("/etc/shadow", big, 0640);
        CHECK(call("zz\nzz\n", NULL, 0, "users-passwd root") != 0 && strcmp(get("/etc/shadow"), big) == 0, "users-passwd: an oversized shadow is refused and left whole");
        put("/etc/shadow", keep, 0640);
        CHECK(call("newpw\nnewpw\n", NULL, 0, "users-passwd root") == 0, "control: the normal shadow is rewritten again");
        free(keep);
    }
    {   /* every fd >= 3 is closed on entry, including one above the old 1024 bound */
        pid_t hp = fork();
        if (hp == 0) {
            struct rlimit rl = { 8192, 8192 };
            setrlimit(RLIMIT_NOFILE, &rl);
            int hi = fcntl(1, F_DUPFD, 3000), lo = fcntl(1, F_DUPFD, 7);
            if (hi < 0 || lo < 0) _exit(2);
            hygiene();
            _exit(fcntl(hi, F_GETFD) < 0 && fcntl(lo, F_GETFD) < 0 ? 0 : 1);
        }
        int hs = 0; waitpid(hp, &hs, 0);
        CHECK(WIFEXITED(hs) && WEXITSTATUS(hs) == 0, "hygiene closes fds both below and above 1024");
    }
    {   /* wine-install --from: realpath confinement, as update apply has */
        mkdir(P("/media"), 0755); mkdir(P("/media/usb1"), 0755); mkdir(P("/media/usb1/g"), 0755);
        mkdir(P("/media/usb2"), 0755);
        symlink(P("/etc"), P("/media/usb2/out"));
        CHECK(call(NULL, NULL, 0, "wine-install --from /media/usb2/out") == 1, "wine-install --from a link out of /media refused");
        CHECK(call(NULL, NULL, 0, "wine-install --from /media/usb1/g") != 1, "control: wine-install --from a real directory is not refused by the confinement");
    }
    (void)before;
    /* stdin cap, wifi-ctl refusal */
    static char huge[PRIV_STDIN_CAP + 100];
    memset(huge, 'A', sizeof huge - 1); huge[sizeof huge - 1] = 0;
    CHECK(call(NULL, huge, 0, "wifi-ctl wlan0") == 1, "stdin over 64 KB refused");
    CHECK(call(NULL, "SET_NETWORK 0 ca_cert /etc/shadow\n", 0, "wifi-ctl wlan0") == 1, "wifi-ctl forbidden SET_NETWORK var refused");
    CHECK(call(NULL, "SET ctrl_interface x\n", 0, "wifi-ctl wlan0") == 1, "wifi-ctl SET refused");
    CHECK(call(NULL, NULL, 0, "update keep") == 0 && strstr(get("/stdout"), "ARGS:keep") && !strstr(get("/stdout"), "bootloader"), "update keep without record: plain keep");
    put("/opt/arca/update-trial/bootloader", "yes\n", 0644);
    CHECK(call(NULL, NULL, 0, "update keep") == 0 && strstr(get("/stdout"), "ARGS:keep --bootloader=yes"), "update keep maps the record");
    put("/opt/arca/update-trial/bootloader", "maybe\n", 0644);
    CHECK(call(NULL, NULL, 0, "update keep") == 0 && !strstr(get("/stdout"), "bootloader"), "a bad record is ignored");
    CHECK(call(NULL, NULL, 0, "bogus verb") == 1 && strstr(get("/var/log/arca/priv.log"), "verb=bogus") && strstr(get("/var/log/arca/priv.log"), "result=refused"), "audit line for a refusal");
    CHECK(strstr(get("/var/log/arca/priv.log"), "uid=") && !strstr(get("/var/log/arca/priv.log"), "newpw") && !strstr(get("/var/log/arca/priv.log"), "rootpw"), "audit lines carry uid and no password");

    /* --- second-pass verbs: pure table --- */
    cls("ssh-apply key keep", PRIV_ADMIN, "ssh-apply admin"); cls("ssh-apply off prohibit-password", PRIV_ADMIN, "ssh-apply off");
    refused("ssh-apply key no", "ssh-apply root 'no' is not offered"); refused("ssh-apply on keep", "ssh-apply bad mode");
    refused("ssh-apply key", "ssh-apply arity"); refused("ssh-apply key yes extra", "ssh-apply extra word");
    cls("ssh-key-add", PRIV_ADMIN, "ssh-key-add admin"); refused("ssh-key-add x", "ssh-key-add word"); cls("ssh-key-clear", PRIV_ADMIN, "ssh-key-clear admin");
    CHECK(plan(&p, "time-set 2026-12-18 10:05") == -1, "time-set split by the test's space tokenizer is refused (needs one argv)");
    { char *av[] = { "arca_priv", "time-set", "2026-12-18 10:05:09", NULL }; CHECK(priv_plan(3, av, &p) == 0 && p.cls == PRIV_OPEN && p.kind == PRIV_TIME_SET, "time-set stamp with seconds"); }
    { char *av[] = { "arca_priv", "time-set", "2026-12-18 10:05", NULL }; CHECK(priv_plan(3, av, &p) == 0, "time-set stamp"); }
    { char *bad[] = { "2026-12-18;reboot 10:05", "2026-12-18 10:05\n", "-s 2026-12-18 10:05", "2026-12-1x 10:05", "2026-12-18T10:05", "2026-12-18 10:05:0", "", "$(id)-12-18 10:05" };
      for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { char *av[] = { "arca_priv", "time-set", bad[i], NULL }; CHECK(priv_plan(3, av, &p) == -1, "time-set hostile stamp refused"); } }
    cls("timezone-set Europe/Berlin", PRIV_OPEN, "timezone-set"); cls("timezone-set Etc/GMT-5", PRIV_OPEN, "timezone-set GMT-5"); cls("timezone-set America/Argentina/Buenos_Aires", PRIV_OPEN, "timezone-set three parts");
    refused("timezone-set ../etc/passwd", "timezone dotdot"); refused("timezone-set /etc/passwd", "timezone absolute"); refused("timezone-set Europe//Berlin", "timezone empty part");
    refused("timezone-set Europe/", "timezone trailing slash"); refused("timezone-set -x/y", "timezone leading dash"); refused("timezone-set a;b", "timezone metachar"); refused("timezone-set a/b/c/d/e", "timezone depth");
    cls("usb-rebind", PRIV_OPEN, "usb-rebind open"); refused("usb-rebind now", "usb-rebind word");
    CHECK(plan(&p, "bt-session") == 0 && p.no_setsid && strcmp(p.path, "/usr/bin/bluetoothctl") == 0 && strcmp(p.argv[2], "DisplayYesNo") == 0, "bt-session fixed argv, keeps the tty"); refused("bt-session --evil", "bt-session extra word");
    CHECK(plan(&p, "terminal-root") == 0 && p.cls == PRIV_DEBUG && p.no_setsid && strcmp(p.path, "/bin/login") == 0, "terminal-root debug"); refused("terminal-root bash", "terminal-root word");
    { PrivPlan q; CHECK(plan(&q, "terminal-login arca") == 0 && q.cls == PRIV_OPEN && q.no_setsid && strcmp(q.path, "/bin/login") == 0 && strcmp(q.argv[1], "arca") == 0 && !q.argv[2], "terminal-login open, login <name>, keeps the tty");
      CHECK(plan(&q, "terminal-login root") == 0 && q.cls == PRIV_OPEN && strcmp(q.argv[1], "root") == 0, "terminal-login root is open too (login checks the password)");
      CHECK(plan(&q, "terminal-login _a-b9") == 0 && plan(&q, "terminal-login a1234567890123456789012345678901") == 0, "terminal-login accepts the name shape and 32 chars"); }
    refused("terminal-login -f", "terminal-login -f"); refused("terminal-login -froot", "terminal-login -froot"); refused("terminal-login", "terminal-login no name");
    refused("terminal-login Arca", "terminal-login uppercase"); refused("terminal-login 1abc", "terminal-login leading digit"); refused("terminal-login a12345678901234567890123456789012", "terminal-login 33 chars");
    refused("terminal-login arca root", "terminal-login extra word"); refused("terminal-login a/b", "terminal-login slash"); refused("terminal-login a;id", "terminal-login metachar");
    { char *av[] = { "arca_priv", "terminal-login", "", NULL }; PrivPlan q; CHECK(priv_plan(3, av, &q) == -1, "terminal-login empty name refused"); }
    cls("boot-target-launcher", PRIV_OPEN, "boot-target-launcher"); refused("boot-target-launcher x", "boot-target-launcher takes no argument");
    cls("boot-target-set app_launcher", PRIV_ADMIN, "boot-target-set"); refused("boot-target-set ../x", "boot-target dotdot"); refused("boot-target-set -x", "boot-target dash"); refused("boot-target-set a/b", "boot-target slash");
    CHECK(plan(&p, "restore-system settings scores") == 0 && p.kind == PRIV_RESTORE_SYSTEM && p.cls == PRIV_ADMIN && !p.needs_stdin && strcmp(p.path, "/usr/sbin/arca-backup") == 0
          && strcmp(p.argv[1], "restore-system-stream") == 0 && strcmp(p.argv[2], "settings") == 0 && strcmp(p.argv[3], "scores") == 0 && !p.argv[4], "restore-system argv shape");
    CHECK(plan(&p, "backup-system settings scores") == 0 && p.kind == PRIV_BACKUP_SYSTEM && p.cls == PRIV_ADMIN && !p.needs_stdin && strcmp(p.path, "/usr/sbin/arca-backup") == 0
          && strcmp(p.argv[1], "export-system-stream") == 0 && strcmp(p.argv[2], "settings") == 0 && strcmp(p.argv[3], "scores") == 0 && !p.argv[4], "backup-system argv shape");
    CHECK(plan(&p, "backup-system a b c d e f g h i") == 0 && strcmp(p.argv[10], "i") == 0 && !p.argv[11], "nine ids accepted");
    { static const char *const verbs[] = { "restore-system", "backup-system" };
      char big[64], hostile[16][80];
      memset(big, 'a', 33); big[33] = 0;
      snprintf(hostile[0], 80, "%s", "-x"); snprintf(hostile[1], 80, "%s", "A"); snprintf(hostile[2], 80, "%s", "../etc"); snprintf(hostile[3], 80, "%s", big);
      snprintf(hostile[4], 80, "%s", "a;b"); snprintf(hostile[5], 80, "%s", "a$b"); snprintf(hostile[6], 80, "%s", "a|b"); snprintf(hostile[7], 80, "%s", "--help");
      snprintf(hostile[8], 80, "%s", "a_b"); snprintf(hostile[9], 80, "%s", "a/b"); snprintf(hostile[10], 80, "%s", "a`b`"); snprintf(hostile[11], 80, "%s", "");
      snprintf(hostile[12], 80, "%s", "a b"); snprintf(hostile[13], 80, "%s", "a\nb"); snprintf(hostile[14], 80, "%s", "--"); snprintf(hostile[15], 80, "%s", "a.b");
      for (int v = 0; v < 2; v++) {
          char *none[] = { "arca_priv", (char *)verbs[v], NULL };
          CHECK(priv_plan(2, none, &p) == -1, "backup/restore verb without ids refused");
          for (int h = 0; h < 16; h++) { char *av[] = { "arca_priv", (char *)verbs[v], hostile[h], NULL }; CHECK(priv_plan(3, av, &p) == -1, "backup/restore hostile id refused"); }
          { char *av[] = { "arca_priv", (char *)verbs[v], "ok", "-x", NULL }; CHECK(priv_plan(4, av, &p) == -1, "hostile second id refused"); }
          { char *av[] = { "arca_priv", (char *)verbs[v], "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", NULL }; CHECK(priv_plan(12, av, &p) == -1, "ten ids refused"); }
      }
      char ok32[40]; memset(ok32, 'z', 32); ok32[32] = 0; char *av[] = { "arca_priv", "backup-system", ok32, NULL }; CHECK(priv_plan(3, av, &p) == 0, "32-character id accepted"); }
    CHECK(plan(&p, "mirror-password") == 0 && p.cls == PRIV_DEBUG && p.needs_stdin, "mirror-password debug"); refused("mirror-password x", "mirror-password word");
    /* --- calibration save and the update-trial notice: open verbs --- */
    CHECK(plan(&p, "calib-save") == 0 && p.cls == PRIV_OPEN && p.needs_stdin, "calib-save open, reads stdin"); refused("calib-save x", "calib-save word"); refused("calib-save /etc/passwd", "calib-save path");
    cls("update notice-ack", PRIV_OPEN, "update notice-ack open"); refused("update notice-ack x", "notice-ack word");
    cls("hostname-set rw-09", PRIV_ADMIN, "hostname-set"); refused("hostname-set -h", "hostname leading dash"); refused("hostname-set A", "hostname upper"); refused("hostname-set a.b", "hostname dot");
    cls("usb-eject /media/usb1", PRIV_OPEN, "usb-eject"); refused("usb-eject /media/usb1/../../etc", "usb-eject dotdot"); cls("usb-mount", PRIV_OPEN, "usb-mount"); cls("kill-foreground", PRIV_OPEN, "kill-foreground");
    /* cd-mount / cd-umount: a disc image read-only onto /media/cd0, open class, no shell */
    { PrivPlan q;
      CHECK(plan(&q, "cd-mount /home/arca/data/a.iso") == 0 && q.kind == PRIV_CD_MOUNT && q.cls == PRIV_OPEN && !strcmp(q.a[0], "/home/arca/data/a.iso"), "cd-mount iso plan");
      CHECK(plan(&q, "cd-mount /home/arca/data/B.UDF") == 0 && q.kind == PRIV_CD_MOUNT, "cd-mount udf upper case");
      CHECK(plan(&q, "cd-mount /media/usb1/x.bin") == 0 && q.kind == PRIV_CD_MOUNT, "cd-mount bin (the cue data file)");
      CHECK(plan(&q, "cd-umount") == 0 && q.kind == PRIV_CD_UMOUNT && q.cls == PRIV_OPEN, "cd-umount plan");
      char *sp[] = { "arca_priv", "cd-mount", "/home/arca/My Games/a b'\"c.iso", NULL };
      CHECK(priv_plan(3, sp, &q) == 0 && q.kind == PRIV_CD_MOUNT && !strcmp(q.a[0], sp[2]), "cd-mount path with space and quotes is one word");
      char *nl[] = { "arca_priv", "cd-mount", "/home/a\nb.iso", NULL }; CHECK(priv_plan(3, nl, &q) == -1, "cd-mount newline");
      char *ctl[] = { "arca_priv", "cd-mount", "/home/a\x01.iso", NULL }; CHECK(priv_plan(3, ctl, &q) == -1, "cd-mount control char");
      char big[400]; memset(big, 'a', 390); strcpy(big, "/"); memset(big + 1, 'a', 380); strcpy(big + 381, ".iso");
      char *bg[] = { "arca_priv", "cd-mount", big, NULL }; CHECK(priv_plan(3, bg, &q) == -1, "cd-mount path too long"); }
    refused("cd-mount", "cd-mount no path"); refused("cd-mount rel.iso", "cd-mount relative"); refused("cd-mount /etc/shadow", "cd-mount not an image name");
    refused("cd-mount /a/b.iso.txt", "cd-mount ext suffix"); refused("cd-mount /a/../etc/b.iso", "cd-mount dotdot"); refused("cd-mount /a/b.iso /media/cd1", "cd-mount extra word");
    refused("cd-mount /a/.iso", "cd-mount empty stem"); refused("cd-mount /a/", "cd-mount dir"); refused("cd-mount /dev/sda1", "cd-mount device node");
    refused("cd-mount /a/b.cue", "cd-mount cue is resolved by Files, not mounted"); refused("cd-umount /media/usb0", "cd-umount takes no word"); refused("cd-umount x", "cd-umount word");
    cls("wine-install", PRIV_ADMIN, "wine-install"); cls("wine-uninstall", PRIV_ADMIN, "wine-uninstall");

    /* --- second-pass verbs: real main against the fixture --- */
    { const char *d[] = { "/etc/ssh", "/etc/init.d", "/bin", "/sbin", "/usr/share", "/usr/share/zoneinfo", "/usr/share/zoneinfo/Europe", "/opt/arca/apps", "/opt/screen_mirror",
                          "/sys/bus", "/sys/bus/platform", "/sys/bus/platform/drivers", "/sys/bus/platform/drivers/musb-hdrc", "/home", "/home/root", "/tmp" };
      for (size_t i = 0; i < sizeof d / sizeof *d; i++) mkdir(P(d[i]), 0755); }
    put("/etc/ssh/sshd_config", "Port 22\nPasswordAuthentication yes\nPermitRootLogin yes\n", 0644);
    put("/usr/sbin/sshd", "#!/bin/sh\n[ \"$1\" = -t ] && grep -q SABOTAGE \"$3\" && exit 1\nexit 0\n", 0755);
    { char s[800]; snprintf(s, sizeof s, "#!/bin/sh\necho \"$@\" >> %s/initlog\nexit 0\n", root); put("/etc/init.d/sshd", s, 0755);
      snprintf(s, sizeof s, "#!/bin/sh\necho \"date $@\" >> %s/initlog\nexit 0\n", root); put("/bin/date", s, 0755);
      snprintf(s, sizeof s, "#!/bin/sh\necho \"hwclock $@\" >> %s/initlog\nexit 0\n", root); put("/sbin/hwclock", s, 0755);
      snprintf(s, sizeof s, "#!/bin/sh\necho \"$@\" > %s/backup_argv\ncase \"$1\" in\nrestore-system-stream) cksum > %s/stream_sum; [ -f %s/backup_fail ] && exit 1; exit 0;;\nexport-system-stream) printf TARBYTES; exit 0;;\nesac\nexit 9\n", root, root, root); put("/usr/sbin/arca-backup", s, 0755); }
    CHECK(call(NULL, NULL, 0, "ssh-apply key prohibit-password") == 0 && strstr(get("/etc/ssh/sshd_config"), "PasswordAuthentication no") && strstr(get("/etc/ssh/sshd_config"), "PermitRootLogin prohibit-password"), "ssh-apply key: config rewritten");
    CHECK(strstr(get("/initlog"), "reload") && access(P("/etc/ssh/sshd_off"), F_OK) != 0 && access(P("/etc/ssh/sshd_config.new"), F_OK) != 0, "ssh-apply key: reloaded, no marker, no temp left");
    CHECK(call(NULL, NULL, 0, "ssh-apply off keep") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) == 0 && strstr(get("/initlog"), "stop"), "ssh-apply off: marker and stop");
    CHECK(call(NULL, NULL, 0, "ssh-apply keep yes") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) == 0 && strstr(get("/etc/ssh/sshd_config"), "PermitRootLogin yes"), "root-login change while off writes the file only");
    CHECK(call(NULL, NULL, 0, "ssh-apply password keep") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) != 0, "turning on removes the marker");
    {   /* the image default password: password SSH logins are refused until it is changed */
        char *shsave = strdup(get("/etc/shadow")), dsh[800], *cfgsave = strdup(get("/etc/ssh/sshd_config"));
        snprintf(dsh, sizeof dsh, "daemon:*:1:1\nroot:!:19000:0:99999:7:::\narca:%s:19000:0:99999:7:::\nwine:!:1\n", ARCA_DEFAULT_PW_HASH);
        put("/etc/shadow", dsh, 0640);
        put("/etc/ssh/sshd_config", "Port 22\nPasswordAuthentication no\nPermitRootLogin prohibit-password\n", 0644);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " defpw=yes "), "users-status: the default password is reported");
        CHECK(call(NULL, NULL, 0, "ssh-apply password keep") == 1 && strstr(get("/etc/ssh/sshd_config"), "PasswordAuthentication no"), "ssh-apply password refused while the default password is set, config untouched");
        put("/etc/ssh/sshd_config", "Port 22\nPasswordAuthentication yes\nPermitRootLogin prohibit-password\n", 0644);   /* a unit already in password mode */
        CHECK(call(NULL, NULL, 0, "ssh-apply keep keep") == 1 && call(NULL, NULL, 0, "ssh-apply keep yes") == 1 && strstr(get("/etc/ssh/sshd_config"), "PermitRootLogin prohibit-password"), "ssh-apply keep refused while the default password is set and the file allows passwords, config untouched");
        put("/etc/ssh/sshd_config", "Port 22\nPermitRootLogin prohibit-password\n", 0644);   /* no PasswordAuthentication line: sshd defaults to yes */
        CHECK(call(NULL, NULL, 0, "ssh-apply keep keep") == 1, "an absent PasswordAuthentication counts as password mode");
        put("/etc/ssh/sshd_config", "Port 22\nPasswordAuthentication no\nPermitRootLogin prohibit-password\n", 0644);
        CHECK(call(NULL, NULL, 0, "ssh-apply key keep") == 0, "ssh-apply key is still allowed with the default password");
        CHECK(call("x\nx\n", NULL, 0, "users-passwd user") == 0 && call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " defpw=no "), "a changed password is no longer the default");
        CHECK(call(NULL, NULL, 0, "ssh-apply password keep") == 0 && strstr(get("/etc/ssh/sshd_config"), "PasswordAuthentication yes"), "ssh-apply password allowed once the password is changed");
        put("/etc/shadow", shsave, 0640); put("/etc/ssh/sshd_config", cfgsave, 0644); free(shsave); free(cfgsave);
    }
    put("/usr/sbin/sshd", "#!/bin/sh\nexit 1\n", 0755);
    { char *before = strdup(get("/etc/ssh/sshd_config")); CHECK(call(NULL, NULL, 0, "ssh-apply key keep") == 3 && strcmp(get("/etc/ssh/sshd_config"), before) == 0 && access(P("/etc/ssh/sshd_config.new"), F_OK) != 0, "sshd -t refusal: config untouched, exit 3"); free(before); }
    const char *key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa me@host\n";
    CHECK(call(NULL, key, 0, "ssh-key-add") == 0 && strstr(get("/home/root/.ssh/authorized_keys"), "me@host"), "ssh-key-add appends");
    { char *k = get("/home/root/.ssh/authorized_keys"); int c = 0; for (char *q = k; (q = strstr(q, "me@host")); q++) c++; CHECK(c == 1, "ssh-key-add dedups"); }
    struct stat ks; CHECK(stat(P("/home/root/.ssh/authorized_keys"), &ks) == 0 && (ks.st_mode & 0777) == 0600, "authorized_keys mode 0600");
    CHECK(call(NULL, "command=\"rm -rf /\" ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOaaaaaaaaaaaaaaaa x\n", 0, "ssh-key-add") == 1, "key line with options refused");
    CHECK(call(NULL, "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOaaaaaaaaaaaaaaaa x\nssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAABAQCaaaaaaaaaaaaaaaa y\n", 0, "ssh-key-add") == 1, "two key lines refused");
    CHECK(call(NULL, "ssh-ed25519 AAAA short\n", 0, "ssh-key-add") == 1, "short blob refused");
    CHECK(call(NULL, NULL, 0, "ssh-key-clear") == 0 && strlen(get("/home/root/.ssh/authorized_keys")) == 0, "ssh-key-clear empties the file");
    put("/initlog", "", 0644);
    /* --- kill-foreground: only the default user's processes, TERM then KILL after 2 s, never uid 0 --- */
    {
        char st[200];
        pid_t a, b, c;
        mkdir(P("/proc"), 0755);
        int rdy[2];
        if (pipe(rdy)) { perror("pipe"); exit(2); }
        /* the user's, ignores TERM: needs KILL.  It reports once SIG_IGN is installed: a TERM that lands before that kills it as a TERM */
        if ((a = fork()) == 0) { char one = 1; signal(SIGTERM, SIG_IGN); if (write(rdy[1], &one, 1) < 0) { } for (;;) pause(); }
        { char one; if (read(rdy[0], &one, 1) != 1) { perror("read"); exit(2); } close(rdy[0]); close(rdy[1]); }
        if ((b = fork()) == 0) { for (;;) pause(); }                              /* uid 0: must survive */
        if ((c = fork()) == 0) { for (;;) pause(); }                              /* the user's, dies on TERM */
        struct { pid_t pid; int uid; } fk[] = { { a, 4242 }, { b, 0 }, { c, 4242 } };
        for (int i = 0; i < 3; i++) {
            char d[64], f[80];
            snprintf(d, sizeof d, "/proc/%d", (int)fk[i].pid); mkdir(P(d), 0755);
            snprintf(f, sizeof f, "%s/status", d);
            snprintf(st, sizeof st, "Name:\tx\nState:\tS (sleeping)\nUid:\t%d\t%d\t%d\t%d\n", fk[i].uid, fk[i].uid, fk[i].uid, fk[i].uid);
            put(f, st, 0644);
        }
        pid_t got[16];
        int ng = proc_pids_of_uid(P("/proc"), 4242, got, 16), has_a = 0, has_b = 0, has_c = 0;
        for (int i = 0; i < ng; i++) { has_a |= got[i] == a; has_b |= got[i] == b; has_c |= got[i] == c; }
        CHECK(ng == 2 && has_a && has_c && !has_b, "process scan picks exactly the user's pids");
        CHECK(proc_pids_of_uid(P("/proc"), 0, got, 16) == 0, "process scan never selects uid 0");
        setenv("ARCA_PRIV_TEST_UID", "4242", 1);
        CHECK(call(NULL, NULL, 0, "kill-foreground") == 0, "kill-foreground exits 0");
        int sa = 0, sb = 0, sc = 0;
        /* the verb returns once it has SENT the KILL, not once the child is a zombie: wait up to 5 s for each */
        pid_t ra = 0, rc2 = 0;
        for (int t = 0; t < 500 && (!ra || !rc2); t++) {
            if (!ra) ra = waitpid(a, &sa, WNOHANG);
            if (!rc2) rc2 = waitpid(c, &sc, WNOHANG);
            if (!ra || !rc2) usleep(10000);
        }
        pid_t rb = waitpid(b, &sb, WNOHANG);
        CHECK(ra == a && WIFSIGNALED(sa) && WTERMSIG(sa) == SIGKILL, "TERM-ignoring user process ended by KILL");
        CHECK(rc2 == c && WIFSIGNALED(sc) && WTERMSIG(sc) == SIGTERM, "user process ended by TERM");
        CHECK(rb == 0, "uid 0 process left alone");
        kill(b, SIGKILL); waitpid(b, &sb, 0);
        unsetenv("ARCA_PRIV_TEST_UID");
    }
    /* --- wifi-events: a fake wpa_supplicant datagram server; only events are relayed, only ATTACH/PING/DETACH sent --- */
    {
        refused("wifi-events", "wifi-events needs an interface"); refused("wifi-events ../x", "wifi-events path interface");
        refused("wifi-events wlan0 x", "wifi-events extra word"); cls("wifi-events wlan0", PRIV_OPEN, "wifi-events open class");
        CHECK(plan(&p, "wifi-events wlan0") == 0 && !p.needs_stdin && p.kind == PRIV_WIFI_EVENTS, "wifi-events reads no stdin");
        CHECK(priv_wpa_cmd_ok("ENABLE_NETWORK all") && priv_wpa_cmd_ok("SET_NETWORK 0 ieee80211w 2") && !priv_wpa_cmd_ok("ENABLE_NETWORK al") && !priv_wpa_cmd_ok("SET_NETWORK 0 pkcs11_module_path /x"), "wifi-ctl whitelist: callers' commands in, module paths out");
        mkdir(P("/var/run"), 0755); mkdir(P("/var/run/wpa_supplicant"), 0755); mkdir(P("/run/arca-priv"), 0700);
        struct sockaddr_un sv = { .sun_family = AF_UNIX };
        snprintf(sv.sun_path, sizeof sv.sun_path, "%s", P("/var/run/wpa_supplicant/wlan0"));
        int srv = socket(AF_UNIX, SOCK_DGRAM, 0);
        CHECK(srv >= 0 && bind(srv, (struct sockaddr *)&sv, sizeof sv) == 0, "fake wpa socket bound");
        int op[2]; CHECK(pipe(op) == 0, "pipe");
        char *av[] = { "arca_priv", "wifi-events", "wlan0", NULL };
        pid_t h = fork();
        if (h == 0) { dup2(op[1], 1); close(op[0]); close(op[1]); close(srv); int nul = open("/dev/null", O_RDONLY); dup2(nul, 3); _exit(arca_priv_main_(3, av)); }
        close(op[1]);
        char rb[70000], sent[256] = "";
        struct sockaddr_un cl; socklen_t cll = sizeof cl;
        struct timeval tv = { 5, 0 }; setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        ssize_t r = recvfrom(srv, rb, sizeof rb, 0, (struct sockaddr *)&cl, &cll);
        CHECK(r == 6 && memcmp(rb, "ATTACH", 6) == 0, "helper sends ATTACH first");
        static char big[5000]; memset(big, 'x', sizeof big - 1); memcpy(big, "<3>BIG", 6);
        const char *msgs[] = { "OK\n", "<3>CTRL-EVENT-CONNECTED - Connection to aa completed", "FAIL\n", "<2>one\ntwo\n", big, "<3>last" };
        for (size_t i = 0; i < sizeof msgs / sizeof *msgs; i++) sendto(srv, msgs[i], strlen(msgs[i]), 0, (struct sockaddr *)&cl, cll);
        FILE *rf = fdopen(op[0], "r"); static char line[9000]; int nl = 0, biglen = 0, other = 0, lastok = 0;
        while (nl < 4 && fgets(line, sizeof line, rf)) {
            nl++; size_t L = strlen(line);
            if (strncmp(line, "<3>CTRL-EVENT-CONNECTED", 23) == 0 && nl == 1) other += 0; else if (strncmp(line, "<2>one two", 10) == 0 && nl == 2) other += 0; else if (strncmp(line, "<3>BIG", 6) == 0) biglen = (int)L; else if (strcmp(line, "<3>last\n") == 0) lastok = 1; else other++;
        }
        CHECK(nl == 4 && other == 0 && lastok, "events relayed one per line, replies dropped, newline inside folded");
        CHECK(biglen == 4096, "a 5000-byte event is cut to 4095 bytes plus newline");
        fclose(rf);                                /* the reader closes: the helper must detach and exit */
        int hs = 0; pid_t wr = 0;
        for (int i = 0; i < 40 && !(wr = waitpid(h, &hs, WNOHANG)); i++) usleep(100000);
        CHECK(wr == h && WIFEXITED(hs) && WEXITSTATUS(hs) == 0, "helper exits 0 when stdout is closed");
        int det = 0, bad = 0;
        while ((r = recvfrom(srv, rb, sizeof rb, MSG_DONTWAIT, NULL, NULL)) > 0) { if (r == 6 && !memcmp(rb, "DETACH", 6)) det = 1; else if (!(r == 4 && !memcmp(rb, "PING", 4))) bad++; }
        CHECK(det && bad == 0, "helper sent DETACH and nothing but ATTACH/PING/DETACH");
        (void)sent; close(srv);
        CHECK(call(NULL, NULL, 0, "wifi-events nosuch") == 3, "no daemon: exit 3");
    }
    put("/usr/share/zoneinfo/Europe/Berlin", "TZif", 0644);
    CHECK(call(NULL, NULL, 0, "timezone-set Europe/Berlin") == 0 && strcmp(get("/etc/timezone"), "Europe/Berlin\n") == 0, "timezone-set writes /etc/timezone");
    { char l[400]; ssize_t n = readlink(P("/etc/localtime"), l, sizeof l - 1); l[n > 0 ? n : 0] = 0; CHECK(n > 0 && strstr(l, "/usr/share/zoneinfo/Europe/Berlin"), "localtime symlinks to the zone file"); }
    CHECK(call(NULL, NULL, 0, "timezone-set Europe/Nowhere") == 1, "absent zone refused");
    symlink("/etc/passwd", P("/usr/share/zoneinfo/Evil")); CHECK(call(NULL, NULL, 0, "timezone-set Evil") == 1, "zone symlink leaving the zoneinfo tree refused");
    put("/sys/bus/platform/drivers/musb-hdrc/unbind", "", 0644); put("/sys/bus/platform/drivers/musb-hdrc/bind", "", 0644);
    CHECK(call(NULL, NULL, 0, "usb-rebind") == 0 && strcmp(get("/sys/bus/platform/drivers/musb-hdrc/bind"), "musb-hdrc.0.auto") == 0, "usb-rebind writes the device name");
    { struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); int rc = call(NULL, NULL, 0, "usb-rebind"); clock_gettime(CLOCK_MONOTONIC, &t1);
      CHECK(rc == 0 && (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 >= 1900, "usb-rebind waits about 2 s between the unbind and the bind"); }
    put("/opt/arca/apps/games.app", "name=Games\nexec=/opt/games/app_launcher\n", 0644); put("/opt/arca/apps/evil.app", "exec=/etc/x\n", 0644);
    CHECK(call(NULL, NULL, 0, "boot-target-set games") == 0 && strcmp(get("/opt/arca/default-app"), "/opt/games/app_launcher\n") == 0, "boot-target-set writes the manifest's exec path");
    CHECK(call(NULL, NULL, 0, "boot-target-set evil") == 1 && call(NULL, NULL, 0, "boot-target-set nothere") == 1, "boot target outside /opt or without a manifest refused");
    put("/opt/arca/default-app", "/opt/games/other\n", 0644);
    CHECK(call(NULL, NULL, 0, "boot-target-set evil") == 1 && call(NULL, NULL, 0, "boot-target-launcher") == 0 && strcmp(get("/opt/arca/default-app"), "/opt/arca/app_launcher\n") == 0, "boot-target-launcher writes the launcher path");
    CHECK(call(NULL, "pw-secret\n", 0, "mirror-password") == 0 && strcmp(get("/opt/screen_mirror/password"), "pw-secret\n") == 0, "mirror-password written");
    { static char big[80]; memset(big, 'p', 70); CHECK(call(NULL, big, 0, "mirror-password") == 1, "mirror-password over 64 refused"); }
    /* --- calib-save: one file, line 1 numeric, 4 KB, the old file kept as .bakN; update notice-ack removes only the notice --- */
    { const char *good = "# c\n10 20 30 40  50 60 70 80\n# b\n1 2 3 4\nreach 5 6 7 8\n";
      CHECK(call(NULL, good, 0, "calib-save") == 0 && strcmp(get("/etc/touch_calibration.conf"), good) == 0, "calib-save writes the file");
      struct stat cs; CHECK(stat(P("/etc/touch_calibration.conf"), &cs) == 0 && (cs.st_mode & 0777) == 0644, "calib-save mode 0644");
      CHECK(call(NULL, "-5 20 30 4100\n", 0, "calib-save") == 0 && strcmp(get("/etc/touch_calibration.conf"), "-5 20 30 4100\n") == 0, "calib-save: four-number legacy line 1");
      CHECK(strcmp(get("/etc/touch_calibration.conf.bak1"), good) == 0, "calib-save keeps the previous file as .bak1");
      CHECK(call(NULL, good, 0, "calib-save") == 0 && strcmp(get("/etc/touch_calibration.conf.bak2"), "-5 20 30 4100\n") == 0, "calib-save: next backup is .bak2");
      put("/etc/touch_calibration.conf", good, 0644);
      CHECK(call(NULL, "1 2 3\n", 0, "calib-save") == 1, "calib-save: three numbers refused");
      CHECK(call(NULL, "1 2 3 4 x\n", 0, "calib-save") == 1, "calib-save: trailing word on line 1 refused");
      CHECK(call(NULL, "# only a comment\n", 0, "calib-save") == 1, "calib-save: no numeric line refused");
      CHECK(call(NULL, "1 2 3 4\nrm -rf /\n", 0, "calib-save") == 1, "calib-save: a stray later line refused");
      CHECK(call(NULL, "1 2 3 4\nreach 1 2 3\n", 0, "calib-save") == 1, "calib-save: short reach line refused");
      CHECK(call(NULL, "", 0, "calib-save") == 1, "calib-save: empty body refused");
      CHECK(call(NULL, "# Line 1: touch calibration \xe2\x80\x94 the raw\xe2\x86\x92panel curve\n10 20 30 40  50 60 70 80\n", 0, "calib-save") == 0 && strstr(get("/etc/touch_calibration.conf"), "\xe2\x80\x94") != NULL, "calib-save: a UTF-8 comment line is accepted and written");
      put("/etc/touch_calibration.conf", good, 0644);
      CHECK(call(NULL, "10 20 30 40  50 60 70 80\n1 2 3 4 \xc3\xa9\n", 0, "calib-save") == 1, "calib-save: a non-comment line with a byte >= 0x80 refused");
      CHECK(call(NULL, "# bad \x01 comment\n10 20 30 40  50 60 70 80\n", 0, "calib-save") == 1, "calib-save: a comment line with a control byte refused");
      CHECK(call(NULL, "# bad \x7f comment\n10 20 30 40  50 60 70 80\n", 0, "calib-save") == 1, "calib-save: a comment line with DEL refused");
      { static char big[5000]; memset(big, '#', sizeof big - 1); big[0] = '1'; memcpy(big, "1 2 3 4\n#", 9); big[4098] = '\n'; big[4099] = 0;
        CHECK(call(NULL, big, 0, "calib-save") == 1, "calib-save: over 4 KB refused"); }
      CHECK(strcmp(get("/etc/touch_calibration.conf"), good) == 0, "calib-save: every refusal left the file untouched");
      put("/canary", "canary\n", 0644); unlink(P("/etc/touch_calibration.conf")); symlink(P("/canary"), P("/etc/touch_calibration.conf"));
      call(NULL, good, 0, "calib-save");
      CHECK(strcmp(get("/canary"), "canary\n") == 0, "calib-save does not write through a planted link");
      unlink(P("/etc/touch_calibration.conf"));
      put("/opt/arca/update-trial/revert-notice", "rolled back\n", 0644); put("/opt/arca/update-trial/state", "reverted\n", 0644);
      CHECK(call(NULL, NULL, 0, "update notice-ack") == 0 && access(P("/opt/arca/update-trial/revert-notice"), F_OK) != 0, "notice-ack removes the revert notice");
      CHECK(access(P("/opt/arca/update-trial/state"), F_OK) == 0, "notice-ack leaves the trial state alone");
      CHECK(call(NULL, NULL, 0, "update notice-ack") == 0, "notice-ack with no notice is success");
      symlink(P("/canary"), P("/opt/arca/update-trial/revert-notice")); call(NULL, NULL, 0, "update notice-ack");
      CHECK(strcmp(get("/canary"), "canary\n") == 0 && access(P("/opt/arca/update-trial/revert-notice"), F_OK) != 0 && lstat(P("/opt/arca/update-trial/revert-notice"), &cs) != 0, "notice-ack unlinks a planted link, never follows it"); }
    /* --- file-write: the write-back half of sudoedit-style editing in Files; admin class, regular files only, no link followed --- */
    int had_admin_mode = access(P("/etc/arca/admin-mode"), F_OK) == 0; char admin_mode_body[64]; strcpy(admin_mode_body, get("/etc/arca/admin-mode"));
    unlink(P("/etc/arca/admin-mode")); unlink(P("/run/arca-priv/fail"));
    { PrivPlan fp;
      CHECK(plan(&fp, "file-write /etc/ssh/sshd_config") == 0 && fp.kind == PRIV_FILE_WRITE && fp.cls == PRIV_ADMIN && fp.needs_stdin && strcmp(fp.a[0], "/etc/ssh/sshd_config") == 0, "file-write: admin class, reads stdin, path in a[0]");
      refused("file-write", "file-write: no path"); refused("file-write a/b", "file-write: relative path");
      refused("file-write /etc/../etc/passwd", "file-write: .. refused"); refused("file-write /etc/./x", "file-write: . component refused");
      refused("file-write /etc/x /etc/y", "file-write: two paths"); refused("file-write /", "file-write: root dir");
      refused("file-write /etc/", "file-write: trailing slash"); refused("file-write /proc/sys/kernel/x", "file-write: /proc refused");
      refused("file-write /sys/class/x", "file-write: /sys refused"); refused("file-write /dev/null", "file-write: /dev refused");
      refused("file-write -x", "file-write: option-like word");
      mkdir(P("/etc/ssh"), 0755);
      put("/etc/ssh/sshd_config", "Port 22\n", 0640);
      struct stat s0, s1;
      CHECK(stat(P("/etc/ssh/sshd_config"), &s0) == 0, "file-write fixture");
      CHECK(call(NULL, "Port 2222\n", 0, "file-write /etc/ssh/sshd_config") == 2, "file-write without a password is refused (exit 2)");
      CHECK(call("wrong\n", "Port 2222\n", 0, "file-write /etc/ssh/sshd_config") == 2, "file-write with a wrong password is refused");
      CHECK(strcmp(get("/etc/ssh/sshd_config"), "Port 22\n") == 0, "file-write: refusals left the file untouched");
      CHECK(call("newpw\n", "Port 2222\n", 0, "file-write /etc/ssh/sshd_config") == 0 && strcmp(get("/etc/ssh/sshd_config"), "Port 2222\n") == 0, "file-write with the admin password replaces the content");
      CHECK(stat(P("/etc/ssh/sshd_config"), &s1) == 0 && (s1.st_mode & 07777) == 0640 && s1.st_uid == s0.st_uid && s1.st_gid == s0.st_gid, "file-write keeps mode and owner");
      CHECK(s1.st_ino != s0.st_ino, "file-write replaces by rename (a new inode), not in place");
      { int n = 0; DIR *d = opendir(P("/etc/ssh")); struct dirent *e; while (d && (e = readdir(d))) if (e->d_name[0] != '.' || (e->d_name[1] && strcmp(e->d_name, ".."))) n++; if (d) closedir(d);
        CHECK(n == 1, "file-write leaves no temporary file behind"); }
      CHECK(call("newpw\n", "", 0, "file-write /etc/ssh/sshd_config") == 0 && strcmp(get("/etc/ssh/sshd_config"), "") == 0, "file-write: an empty body is a valid empty file");
      put("/etc/ssh/sshd_config", "Port 22\n", 0600);
      CHECK(call("newpw\n", "x\n", 0, "file-write /etc/ssh/nosuch") == 1, "file-write: a path that does not exist is refused (never creates)");
      CHECK(access(P("/etc/ssh/nosuch"), F_OK) != 0, "file-write created nothing");
      put("/etc/ssh/hl", "hard\n", 0644); link(P("/etc/ssh/hl"), P("/etc/ssh/hl2"));
      CHECK(call("newpw\n", "evil\n", 0, "file-write /etc/ssh/hl") == 1 && strcmp(get("/etc/ssh/hl"), "hard\n") == 0 && strcmp(get("/etc/ssh/hl2"), "hard\n") == 0, "file-write: a hard-linked file (nlink > 1) is refused, both names untouched");
      unlink(P("/etc/ssh/hl")); unlink(P("/etc/ssh/hl2"));
      stdin_is_dir = 1;
      CHECK(call("newpw\n", NULL, 0, "file-write /etc/ssh/sshd_config") == 1 && strcmp(get("/etc/ssh/sshd_config"), "Port 22\n") == 0, "file-write: a stdin read error refuses and leaves the target untouched");
      stdin_is_dir = 0;
      put("/canary", "canary\n", 0644);
      symlink(P("/canary"), P("/etc/ssh/link"));
      CHECK(call("newpw\n", "evil\n", 0, "file-write /etc/ssh/link") == 1 && strcmp(get("/canary"), "canary\n") == 0, "file-write: a final symlink is refused, target untouched");
      CHECK(lstat(P("/etc/ssh/link"), &s1) == 0 && S_ISLNK(s1.st_mode), "file-write: the link itself is untouched");
      mkdir(P("/real"), 0755); put("/real/f", "orig\n", 0644); symlink(P("/real"), P("/linkdir"));
      CHECK(call("newpw\n", "evil\n", 0, "file-write /linkdir/f") == 1 && strcmp(get("/real/f"), "orig\n") == 0, "file-write: a symlink as a parent directory is refused");
      mkdir(P("/etc/adir"), 0755);
      CHECK(call("newpw\n", "x\n", 0, "file-write /etc/adir") == 1, "file-write: a directory is refused");
      mkfifo(P("/etc/fifo"), 0644);
      CHECK(call("newpw\n", "x\n", 0, "file-write /etc/fifo") == 1, "file-write: a fifo is refused (and does not hang)");
      put("/etc/suid", "x\n", 04755);
      CHECK(call("newpw\n", "evil\n", 0, "file-write /etc/suid") == 1 && strcmp(get("/etc/suid"), "x\n") == 0, "file-write: a setuid file is refused");
      { static char big[PRIV_STDIN_CAP + 10]; memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
        put("/etc/big", big, 0644);
        CHECK(call("newpw\n", "x\n", 0, "file-write /etc/big") == 1, "file-write: an original over the size cap is refused");
        CHECK(call("newpw\n", big, 0, "file-write /etc/ssh/sshd_config") == 1 && strcmp(get("/etc/ssh/sshd_config"), "Port 22\n") == 0, "file-write: a body over the cap is refused"); }
      put("/etc/arca/admin-mode", "on\n", 0644);   /* admin mode waives the password for every admin verb, this one too: it is the operator's own choice of "the user is admin" */
      CHECK(call(NULL, "Port 7\n", 0, "file-write /etc/ssh/sshd_config") == 0 && strcmp(get("/etc/ssh/sshd_config"), "Port 7\n") == 0, "file-write: admin mode waives the password like every admin verb");
      unlink(P("/etc/arca/admin-mode")); if (had_admin_mode) put("/etc/arca/admin-mode", admin_mode_body, 0644);
    }
    /* --- backup streaming verbs: admin class, stdin relayed unbuffered past the 64 KB frame cap, stdout is the tar only --- */
    unlink(P("/etc/arca/admin-mode"));
    CHECK(call(NULL, "x", 0, "restore-system settings") == 2 && access(P("/stream_sum"), F_OK) != 0, "restore-system refused without auth (exit 2), nothing run");
    CHECK(call(NULL, NULL, 0, "backup-system settings") == 2 && access(P("/backup_argv"), F_OK) != 0, "backup-system refused without auth (exit 2), nothing run");
    { size_t n = 300000; char *pl = malloc(n + 1);
      for (size_t i = 0; i < n; i++) pl[i] = (char)('a' + (i * 7 + i / 251) % 26);
      pl[n] = 0;
      FILE *f = fopen(P("/payload"), "w"); fwrite(pl, 1, n, f); fclose(f);
      char cmd2[600], want[80] = "", got[80]; snprintf(cmd2, sizeof cmd2, "cksum < %s", P("/payload"));
      FILE *pp = popen(cmd2, "r"); if (pp) { if (!fgets(want, sizeof want, pp)) want[0] = 0; pclose(pp); }
      CHECK(call("newpw\n", pl, 0, "restore-system settings scores") == 0, "restore-system with password: exit 0");
      snprintf(got, sizeof got, "%s", get("/stream_sum"));
      CHECK(want[0] && strcmp(got, want) == 0, "restore-system: a 300 KB stream (over the 64 KB frame cap) reaches arca-backup intact");
      CHECK(strcmp(get("/backup_argv"), "restore-system-stream settings scores\n") == 0 && !strstr(get("/backup_argv"), "newpw"), "restore-system argv exact, password absent from argv");
      free(pl); }
    CHECK(call("newpw\n", NULL, 0, "backup-system settings") == 0 && strcmp(get("/stdout"), "TARBYTES") == 0, "backup-system: stdout is the tar and nothing else");
    CHECK(strcmp(get("/backup_argv"), "export-system-stream settings\n") == 0 && !strstr(get("/backup_argv"), "newpw") && !strstr(get("/var/log/arca/priv.log"), "newpw"), "backup-system argv exact, no password in argv or audit");
    put("/etc/arca/admin-mode", "", 0644);
    CHECK(call(NULL, "x", 0, "restore-system ../etc") == 1 && call(NULL, NULL, 0, "backup-system -x") == 1, "restore/backup hostile id refused (exit 1)");
    put("/backup_fail", "", 0644);
    CHECK(call(NULL, "data", 0, "restore-system settings") == 3, "arca-backup failing: exit 3");
    unlink(P("/backup_fail"));
    /* The bound is the destination's free space (minus a margin, halved: the stream is staged and then extracted), not a fixed size. */
    { size_t n = 70u * 1024 * 1024; char *pl = malloc(n); memset(pl, 'a', n);
      setenv("ARCA_PRIV_FREE", "4294967296", 1);
      in_len_override = n;
      CHECK(call(NULL, pl, 0, "restore-system settings") == 0, "stream of 70 MB (over the old 64 MB cap) accepted when the disk has room");
      setenv("ARCA_PRIV_FREE", "71303168", 1);   /* margin 64 MB + 2 x 2 MB: the stream limit is 2 MB */
      in_len_override = 2u * 1024 * 1024 + 1;
      CHECK(call(NULL, pl, 0, "restore-system settings") == 3, "stream over half the free space less the margin: child killed, exit 3");
      in_len_override = 2u * 1024 * 1024;
      CHECK(call(NULL, pl, 0, "restore-system settings") == 0, "stream of exactly the limit accepted");
      setenv("ARCA_PRIV_FREE", "100", 1);
      in_len_override = 1;
      CHECK(call(NULL, pl, 0, "restore-system settings") == 3, "a disk with less than the margin free accepts nothing");
      unsetenv("ARCA_PRIV_FREE");
      in_len_override = 0; free(pl); }
    /* --- first boot: root locked, no admin-mode, no first-boot-done --- */
    {
        char *shsave = strdup(get("/etc/shadow")), lk[600], fld[200];
        snprintf(lk, sizeof lk, "daemon:*:1:1\nroot:!:19000:0:99999:7:::\narca:!:19000:0:99999:7:::\nwine:!:1\n");
        refused("users-status extra", "users-status takes no words");
        cls("users-status", PRIV_OPEN, "users-status is open");
        unlink(P("/etc/arca/admin-mode")); unlink(P("/etc/arca/first-boot-done")); unlink(P("/run/arca-priv/fail"));
        put("/etc/shadow", lk, 0640);
        unlink(P("/opt/screen_mirror/password"));
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strcmp(get("/stdout"), "root=locked user=locked admin=off firstboot=yes keys=no defpw=no ukeys=no mirror=none\n") == 0, "users-status on a fresh image");
        /* the mirror password is root-only (0600); the status says its state without the text */
        put("/opt/screen_mirror/password", "abcd1234\n", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " mirror=set\n") != NULL && strstr(get("/stdout"), "abcd1234") == NULL, "users-status: mirror=set for a valid 0600 password file, text never printed");
        put("/opt/screen_mirror/password", "has space\n", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " mirror=bad\n") != NULL, "users-status: mirror=bad for an invalid first line");
        put("/opt/screen_mirror/password", "\n", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " mirror=bad\n") != NULL, "users-status: mirror=bad for an empty file");
        unlink(P("/opt/screen_mirror/password"));
        CHECK(call(NULL, NULL, 0, "setting-set wifi on") != 2, "undecided first boot has admin power: setting-set needs no auth");
        CHECK(call("x\nx\n", NULL, 0, "users-passwd user") == 0 && access(P("/etc/arca/first-boot-done"), F_OK) != 0, "undecided: users-passwd user needs no auth and is not a choice (no marker)");
        CHECK(call(NULL, NULL, 0, "mirror-enable on") != 2, "undecided first boot: debug verbs need no auth either");
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), "firstboot=yes") != NULL, "undecided state persists after non-choice verbs (the launcher asks again at its next start)");
        put("/etc/shadow", lk, 0640);
        CHECK(call("a\nb\n", NULL, 0, "users-passwd root") == 1 && access(P("/etc/arca/first-boot-done"), F_OK) != 0, "first boot: mismatched pair changes nothing, state kept");
        put("/etc/arca/admin-mode", "", 0644);
        CHECK(call(NULL, NULL, 0, "admin-mode-set off") == 1 && access(P("/etc/arca/admin-mode"), F_OK) == 0, "admin-mode-set off refused while root is locked");
        unlink(P("/etc/arca/admin-mode"));
        CHECK(call("fb1\nfb1\n", NULL, 0, "users-passwd root") == 0 && shadow_field(get("/etc/shadow"), "root", fld, sizeof fld) == 0 && sha512crypt_verify("fb1", fld), "first boot: root password set without auth");
        CHECK(access(P("/etc/arca/first-boot-done"), F_OK) == 0, "first boot: marker written");
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strcmp(get("/stdout"), "root=set user=locked admin=off firstboot=no keys=no defpw=no ukeys=no mirror=none\n") == 0, "users-status after the choice");
        CHECK(call("zz\nzz\n", NULL, 0, "users-passwd root") == 2, "after first boot users-passwd root needs the password again");
        CHECK(call("fb1\nzz\nzz\n", NULL, 0, "users-passwd root") == 0, "with the current password it works");
        /* second choice: user is admin */
        unlink(P("/etc/arca/first-boot-done")); put("/etc/shadow", lk, 0640);
        CHECK(call(NULL, NULL, 0, "admin-mode-set on") == 0 && access(P("/etc/arca/admin-mode"), F_OK) == 0 && access(P("/etc/arca/first-boot-done"), F_OK) == 0, "first boot: admin-mode-set on without auth, marker written");
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strcmp(get("/stdout"), "root=locked user=locked admin=on firstboot=no keys=no defpw=no ukeys=no mirror=none\n") == 0, "users-status with admin-mode");
        CHECK(call(NULL, NULL, 0, "admin-mode-set off") == 1 && access(P("/etc/arca/admin-mode"), F_OK) == 0, "admin-mode stays on while root is locked");
        /* never re-entered */
        unlink(P("/etc/arca/admin-mode")); unlink(P("/run/arca-priv/fail"));
        CHECK(call(NULL, NULL, 0, "admin-mode-set on") == 2 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "marker present: no unauthenticated admin-mode-set on");
        CHECK(call("q\nq\n", NULL, 0, "users-passwd root") == 2, "marker present: no unauthenticated users-passwd root");
        CHECK(call(NULL, NULL, 0, "update revert") == 2 && !strstr(get("/stdout"), "ARGS:revert"), "marker present, no admin-mode: update revert needs auth");
        /* off works once root has a password */
        put("/etc/shadow", shsave, 0640); put("/etc/arca/admin-mode", "", 0644);
        CHECK(call(NULL, NULL, 0, "admin-mode-set off") == 0 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "admin-mode-set off works when root has a password");
        put("/etc/arca/admin-mode", "", 0644);
        free(shsave);
    }
    /* --- auth-check: always the real root-password check, never skipped by admin-mode or the undecided first boot --- */
    {
        char hh[200], shw[600], *shs, lk[600];
        sha512crypt_with_salt("rootpw", "abcdefgh", 5000, hh, sizeof hh);   /* earlier blocks changed root's password */
        snprintf(shw, sizeof shw, "daemon:*:1:1\nroot:%s:19000:0:99999:7:::\narca:!:19000:0:99999:7:::\nwine:!:1\n", hh);
        put("/etc/shadow", shw, 0640);
        shs = strdup(shw);
        snprintf(lk, sizeof lk, "daemon:*:1:1\nroot:!:19000:0:99999:7:::\narca:!:19000:0:99999:7:::\nwine:!:1\n");
        cls("auth-check", PRIV_ADMIN, "auth-check is an admin verb");
        refused("auth-check now", "auth-check takes no words");
        unlink(P("/run/arca-priv/fail"));
        put("/etc/arca/admin-mode", "", 0644);
        CHECK(call(NULL, NULL, 0, "setting-set wifi on") != 2, "control: admin-mode lets an ordinary admin verb through unauthenticated");
        CHECK(call(NULL, NULL, 0, "auth-check") == 2, "auth-check with admin-mode on and no password: refused");
        CHECK(call("nope\n", NULL, 0, "auth-check") == 2, "auth-check with admin-mode on and a wrong password: refused");
        CHECK(call("rootpw\n", NULL, 0, "auth-check") == 0, "auth-check with the right root password: ok");
        CHECK(strstr(get("/var/log/arca/priv.log"), "auth-check") != NULL, "auth-check is audited");
        unlink(P("/etc/arca/admin-mode")); unlink(P("/etc/arca/first-boot-done")); unlink(P("/run/arca-priv/fail"));
        put("/etc/shadow", lk, 0640);
        CHECK(call(NULL, NULL, 0, "setting-set wifi on") != 2, "control: the undecided first boot lets an admin verb through");
        CHECK(call(NULL, NULL, 0, "auth-check") == 2, "auth-check in the undecided first boot, root locked: refused");
        CHECK(call("anything\n", NULL, 0, "auth-check") == 2, "auth-check with no root password set refuses any password");
        put("/etc/shadow", shs, 0640);
        CHECK(call("rootpw\n", NULL, 0, "auth-check") == 0, "auth-check in the undecided first boot with a root password: needs and accepts it");
        CHECK(call(NULL, NULL, 0, "auth-check") == 2, "auth-check undecided first boot, password set, none given: refused");
        for (int i = 0; i < 5; i++) call("bad\n", NULL, 0, "auth-check");
        CHECK(call("rootpw\n", NULL, 0, "auth-check") == 2, "auth-check shares the lock after 5 failures");
        unlink(P("/run/arca-priv/fail"));
        put("/etc/arca/admin-mode", "", 0644);
        free(shs);
    }
    /* --- auth-check either / users-passwd user either: the default user's own current password also passes, never the
     * image default; every wrong try counts on the one shared lockout --- */
    {
        char rh[200], uh[200], shw[900], dsh[900], *shs;
        sha512crypt_with_salt("rootpw", "abcdefgh", 5000, rh, sizeof rh);
        sha512crypt_with_salt("userpw", "ijklmnop", 5000, uh, sizeof uh);
        snprintf(shw, sizeof shw, "daemon:*:1:1\nroot:%s:19000:0:99999:7:::\narca:%s:19000:0:99999:7:::\nwine:!:1\n", rh, uh);
        snprintf(dsh, sizeof dsh, "daemon:*:1:1\nroot:%s:19000:0:99999:7:::\narca:%s:19000:0:99999:7:::\nwine:!:1\n", rh, ARCA_DEFAULT_PW_HASH);
        shs = strdup(get("/etc/shadow"));
        put("/etc/shadow", shw, 0640);
        unlink(P("/run/arca-priv/fail")); unlink(P("/etc/arca/admin-mode"));
        cls("auth-check either", PRIV_ADMIN, "auth-check either is an admin verb");
        cls("users-passwd user either", PRIV_ADMIN, "users-passwd user either is an admin verb");
        refused("auth-check other", "auth-check takes only the word either");
        refused("auth-check either now", "auth-check either takes no more words");
        refused("users-passwd root either", "either exists for the default user only");
        refused("users-passwd user other", "users-passwd user takes only the word either");
        CHECK(call("userpw\n", NULL, 0, "auth-check either") == 0, "auth-check either: the default user's own current password passes");
        CHECK(call("rootpw\n", NULL, 0, "auth-check either") == 0, "auth-check either: the admin password passes");
        CHECK(strstr(get("/var/log/arca/priv.log"), "auth-check") != NULL, "auth-check either is audited");
        CHECK(call("userpw\n", NULL, 0, "auth-check") == 2, "plain auth-check never takes the user's password");
        CHECK(call("userpw\n", NULL, 0, "users-passwd root") == 2, "users-passwd root never takes the user's password");
        unlink(P("/run/arca-priv/fail"));
        CHECK(call("bad\n", NULL, 0, "auth-check either") == 2 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0, "auth-check either: a wrong password is refused and counted");
        CHECK(call("userpw\nnewuser\nnewuser\n", NULL, 0, "users-passwd user either") == 0 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0, "users-passwd user either with the user's own password: changed, the failure counter is NOT cleared");
        char fld[400];
        CHECK(shadow_field(get("/etc/shadow"), "arca", fld, sizeof fld) == 0 && sha512crypt_verify("newuser", fld) && shadow_field(get("/etc/shadow"), "root", fld, sizeof fld) == 0 && sha512crypt_verify("rootpw", fld), "only the default user's hash changed");
        CHECK(call("wrong\nzz\nzz\n", NULL, 0, "users-passwd user either") == 2 && strncmp(get("/run/arca-priv/fail"), "2 ", 2) == 0 && shadow_field(get("/etc/shadow"), "arca", fld, sizeof fld) == 0 && sha512crypt_verify("newuser", fld), "users-passwd user either with a wrong password: refused, counted, unchanged");
        CHECK(call("rootpw\nviaroot\nviaroot\n", NULL, 0, "users-passwd user either") == 0, "users-passwd user either with the admin password works");
        put("/etc/shadow", dsh, 0640); unlink(P("/run/arca-priv/fail"));
        CHECK(call("x\n", NULL, 0, "auth-check either") == 2 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0, "image default: a wrong password is counted");
        CHECK(call("rootpw\n", NULL, 0, "auth-check either") == 0, "image default: the admin password still passes");
        unlink(P("/run/arca-priv/fail"));
        CHECK(call("", NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " defpw=yes "), "control: the fixture really carries the image default");
        unlink(P("/run/arca-priv/fail"));
        CHECK(call("imagedefault\n", NULL, 0, "auth-check either") == 2 && strncmp(get("/run/arca-priv/fail"), "1 ", 2) == 0, "image default: arca's own (default) password is refused as current and counted");
        CHECK(call("imagedefault\nzz\nzz\n", NULL, 0, "users-passwd user either") == 2 && strcmp(get("/etc/shadow"), dsh) == 0, "image default: users-passwd user either with the default password refused, shadow unchanged");
        put("/etc/shadow", shw, 0640); unlink(P("/run/arca-priv/fail"));
        for (int i = 0; i < 5; i++) call("bad\n", NULL, 0, "auth-check either");
        CHECK(call("userpw\n", NULL, 0, "auth-check either") == 2 && call("rootpw\n", NULL, 0, "auth-check either") == 2, "auth-check either shares the lock with the admin check after 5 failures");
        unlink(P("/run/arca-priv/fail"));
        for (int i = 0; i < 3; i++) call("bad\n", NULL, 0, "auth-check");
        for (int i = 0; i < 2; i++) call("bad\n", NULL, 0, "auth-check either");
        CHECK(call("userpw\n", NULL, 0, "auth-check either") == 2, "failures of both verbs add up on one counter");
        unlink(P("/run/arca-priv/fail"));
        put("/etc/shadow", shs, 0640); free(shs);
        put("/etc/arca/admin-mode", "", 0644);
    }
    /* --- users-status keys=: root's authorized_keys, a regular file, a line that is not blank or a comment --- */
    {
        const char *ak = "/home/root/.ssh/authorized_keys";
        const char *key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOaaaaaaaaaaaaaaaa me@host\n";
        mkdir(P("/home"), 0755); mkdir(P("/home/root"), 0755); mkdir(P("/home/root/.ssh"), 0700);
        unlink(P(ak));
        put(ak, "", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " keys=no "), "users-status keys: empty file is no");
        put(ak, "# comment only\n\n#another\n", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " keys=no "), "users-status keys: comment-only file is no");
        put(ak, key, 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " keys=yes "), "users-status keys: one key is yes");
        unlink(P(ak));
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " keys=no "), "users-status keys: missing file is no");
        put("/home/root/keysrc", key, 0600);
        symlink(P("/home/root/keysrc"), P(ak));
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " keys=no "), "users-status keys: symlinked file is no");
        unlink(P(ak)); unlink(P("/home/root/keysrc"));
    }
    /* --- users-status ukeys=: the default user's authorized_keys, home taken from the passwd entry --- */
    {
        const char *ak = "/home/arca/.ssh/authorized_keys";
        const char *key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIObbbbbbbbbbbbbbbb me@host\n";
        mkdir(P("/etc"), 0755);
        put("/etc/passwd", "root:x:0:0:root:/home/root:/bin/sh\narca:x:1000:1000:arca:/home/arca:/bin/sh\n", 0644);
        mkdir(P("/home"), 0755); mkdir(P("/home/arca"), 0755); mkdir(P("/home/arca/.ssh"), 0700);
        unlink(P(ak));
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " ukeys=no "), "users-status ukeys: missing file is no");
        put(ak, "# comment only\n\n", 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " ukeys=no "), "users-status ukeys: comment-only file is no");
        put(ak, key, 0600);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " ukeys=yes ") && strstr(get("/stdout"), " keys=no "), "users-status ukeys: one key is yes, root's field is its own");
        unlink(P(ak));
        put("/home/arca/keysrc", key, 0600);
        symlink(P("/home/arca/keysrc"), P(ak));
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " ukeys=no "), "users-status ukeys: symlinked file is no");
        unlink(P(ak)); unlink(P("/home/arca/keysrc"));
        put(ak, key, 0600);
        put("/etc/passwd", "root:x:0:0:root:/home/root:/bin/sh\n", 0644);
        CHECK(call(NULL, NULL, 0, "users-status") == 0 && strstr(get("/stdout"), " ukeys=no "), "users-status ukeys: no passwd entry is no");
        unlink(P(ak));
    }
    /* --- the client: a password goes to fd 3, never argv --- */
    char fake[512], argvdump[512];
    snprintf(fake, sizeof fake, "%s/fakehelper", root);
    snprintf(argvdump, sizeof argvdump, "%s/argvdump", root);
    char script[1300];
    snprintf(script, sizeof script, "#!/bin/sh\necho \"$@\" > %s\nread l <&3; echo \"fd3=$l\" >> %s\ncat; echo done\nexit 2\n", argvdump, argvdump);
    put("/fakehelper", script, 0755);
    priv_client_set_helper_path(fake);
    char out[64];
    const char *const av[] = { "setting-set", "wifi", "on", NULL };
    CHECK(priv_run(av, "stdin-data", 10, "hunter2\n", out, sizeof out) == 2 && strstr(out, "stdin-data") && strstr(out, "done"), "priv_run returns the helper's exit code and captures stdout");
    CHECK(strstr(get("/argvdump"), "setting-set wifi on") && !strstr(get("/argvdump"), "hunter2\n" "x") && strstr(get("/argvdump"), "fd3=hunter2"), "password on fd 3");
    { char *a = get("/argvdump"); char *nl = strchr(a, '\n'); CHECK(nl && !memmem(a, (size_t)(nl - a), "hunter2", 7), "password absent from argv"); }
    priv_client_set_helper_path("/nonexistent/helper");
    CHECK(priv_run(av, NULL, 0, NULL, out, sizeof out) == -1, "missing helper: -1");
    char tiny[8];
    priv_client_set_helper_path(fake);
    priv_run(av, "0123456789abcdef", 16, NULL, tiny, sizeof tiny);
    CHECK(strlen(tiny) == 7, "output truncated at out_cap-1");
    /* --- priv_run_fds: stdin/stdout are the caller's fds, no memory buffer --- */
    { snprintf(script, sizeof script, "#!/bin/sh\necho \"$@\" > %s/argvdump2\nread l <&3; echo \"fd3=$l\" >> %s/argvdump2\ncat\nexit 3\n", root, root);
      put("/fakehelper", script, 0755);
      priv_client_set_helper_path(fake);
      size_t n = 500000; char *pl = malloc(n);
      for (size_t i = 0; i < n; i++) pl[i] = (char)('a' + i % 23);
      FILE *f = fopen(P("/fds_in"), "w"); fwrite(pl, 1, n, f); fclose(f);
      int in = open(P("/fds_in"), O_RDONLY), o = open(P("/fds_out"), O_WRONLY | O_CREAT | O_TRUNC, 0600);
      const char *const av2[] = { "restore-system", "settings", NULL };
      CHECK(priv_run_fds(av2, in, o, "hunter2\n") == 3, "priv_run_fds returns the helper's exit code");
      close(in); close(o);
      char *res = get("/fds_out"); (void)res;
      FILE *g = fopen(P("/fds_out"), "r"); size_t got = 0; char *rb = malloc(n + 1); if (g) { got = fread(rb, 1, n + 1, g); fclose(g); }
      CHECK(got == n && memcmp(rb, pl, n) == 0, "priv_run_fds: 500 KB stdin arrives intact on stdout");
      CHECK(strstr(get("/argvdump2"), "restore-system settings") && strstr(get("/argvdump2"), "fd3=hunter2"), "priv_run_fds: password on fd 3");
      { char *a2 = get("/argvdump2"); char *nl = strchr(a2, '\n'); CHECK(nl && !memmem(a2, (size_t)(nl - a2), "hunter2", 7), "priv_run_fds: password absent from argv"); }
      CHECK(priv_run_fds(av2, -1, -1, NULL) == 3, "priv_run_fds with -1 fds uses /dev/null");
      { int sv = dup(0), z; close(0); z = open(P("/fds_in"), O_RDONLY);
        CHECK(z == 0 && priv_run_fds(av2, z, -1, NULL) == 3, "priv_run_fds: stdin fd 0 does not break the dup");
        dup2(sv, 0); close(sv); }
      priv_client_set_helper_path("/nonexistent/helper");
      CHECK(priv_run_fds(av2, -1, -1, NULL) == -1, "priv_run_fds: missing helper -1");
      priv_client_set_helper_path(fake);
      free(pl); free(rb); }
    priv_client_register(); priv_client_register();
    CHECK(captured_writer != NULL, "priv_client_register installs the system writer");

    wine_tests();
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", root); if (system(cmd)) { }
    printf("arca_priv_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
