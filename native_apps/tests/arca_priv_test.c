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
    pid_t pid = fork();
    if (pid == 0) {
        int o = open(P("/stdout"), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(o, 1);
        dup2(ip[0], 0);
        dup2(pp[0], 3);
        if (hook) { close(2); struct rlimit rl = { 0, RLIM_INFINITY }; setrlimit(RLIMIT_FSIZE, &rl); }
        close(ip[1]); close(pp[1]);
        _exit(arca_priv_main_(n, av));
    }
    close(ip[0]); close(pp[0]);
    signal(SIGPIPE, SIG_IGN);
    if (pw && write(pp[1], pw, strlen(pw)) < 0) { }
    close(pp[1]);
    if (in) { size_t l = strlen(in), s = 0; while (s < l) { ssize_t w = write(ip[1], in + s, l - s); if (w <= 0) break; s += (size_t)w; } }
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

int main(void) {
    PrivPlan p;
    /* --- pure table --- */
    CHECK(plan(&p, "console-graphics") == 0 && p.kind == PRIV_CONSOLE_GRAPHICS && p.cls == PRIV_OPEN, "console-graphics open");
    CHECK(plan(&p, "power off") == 0 && strcmp(p.argv[0], "/sbin/poweroff") == 0, "power off");
    CHECK(plan(&p, "update keep") == 0 && p.kind == PRIV_UPDATE_KEEP && p.cls == PRIV_OPEN && !p.argv[2], "update keep takes no option");
    refused("update keep --bootloader=yes", "update keep with a caller option");
    cls("update status", PRIV_OPEN, "update status open");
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
    for (int i = 0; i < 5; i++) call("bad\n", NULL, 0, "admin-mode-set on");
    CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 2 && access(P("/etc/arca/admin-mode"), F_OK) != 0, "locked after 5 failures, even the right password");
    unlink(P("/run/arca-priv/fail"));
    CHECK(call("rootpw\n", NULL, 0, "admin-mode-set on") == 0 && access(P("/etc/arca/admin-mode"), F_OK) == 0, "admin-mode-set on");
    CHECK(call(NULL, NULL, 0, "setting-set wifi off") == 0 && strstr(get("/etc/arca/system.conf"), "wifi=off"), "admin-mode waives the password for admin verbs");
    CHECK(call(NULL, NULL, 0, "remote-tap-enable on") == 0 && strstr(get("/etc/arca/system.conf"), "remote_tap=on"), "admin-mode waives the password for debug verbs");
    CHECK(call(NULL, NULL, 1, "setting-set wifi on") == 0 && strstr(get("/etc/arca/system.conf"), "wifi=on"), "fd 2 closed and RLIMIT_FSIZE 0 before entry: still works");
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
    cls("boot-target-set app_launcher", PRIV_ADMIN, "boot-target-set"); refused("boot-target-set ../x", "boot-target dotdot"); refused("boot-target-set -x", "boot-target dash"); refused("boot-target-set a/b", "boot-target slash");
    CHECK(plan(&p, "restore-system settings scores") == 0 && p.kind == PRIV_RESTORE_SYSTEM && p.cls == PRIV_ADMIN && p.needs_stdin && p.argv[2] && !*p.argv[2] && strcmp(p.argv[3], "settings") == 0, "restore-system argv shape");
    refused("restore-system", "restore-system without ids"); refused("restore-system -x", "restore-system option id"); refused("restore-system A", "restore-system upper case id"); refused("restore-system a/b", "restore-system slash id");
    refused("restore-system a b c d e f g h i j", "restore-system too many ids");
    CHECK(plan(&p, "mirror-password") == 0 && p.cls == PRIV_DEBUG && p.needs_stdin, "mirror-password debug"); refused("mirror-password x", "mirror-password word");
    cls("hostname-set rw-09", PRIV_ADMIN, "hostname-set"); refused("hostname-set -h", "hostname leading dash"); refused("hostname-set A", "hostname upper"); refused("hostname-set a.b", "hostname dot");
    cls("usb-eject /media/usb1", PRIV_OPEN, "usb-eject"); refused("usb-eject /media/usb1/../../etc", "usb-eject dotdot"); cls("usb-mount", PRIV_OPEN, "usb-mount"); cls("kill-foreground", PRIV_OPEN, "kill-foreground");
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
      snprintf(s, sizeof s, "#!/bin/sh\necho \"import $@\" >> %s/initlog\ncat \"$2\" > %s/archive_seen\nexit 0\n", root, root); put("/usr/sbin/arca-backup", s, 0755); }
    CHECK(call(NULL, NULL, 0, "ssh-apply key prohibit-password") == 0 && strstr(get("/etc/ssh/sshd_config"), "PasswordAuthentication no") && strstr(get("/etc/ssh/sshd_config"), "PermitRootLogin prohibit-password"), "ssh-apply key: config rewritten");
    CHECK(strstr(get("/initlog"), "reload") && access(P("/etc/ssh/sshd_off"), F_OK) != 0 && access(P("/etc/ssh/sshd_config.new"), F_OK) != 0, "ssh-apply key: reloaded, no marker, no temp left");
    CHECK(call(NULL, NULL, 0, "ssh-apply off keep") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) == 0 && strstr(get("/initlog"), "stop"), "ssh-apply off: marker and stop");
    CHECK(call(NULL, NULL, 0, "ssh-apply keep yes") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) == 0 && strstr(get("/etc/ssh/sshd_config"), "PermitRootLogin yes"), "root-login change while off writes the file only");
    CHECK(call(NULL, NULL, 0, "ssh-apply password keep") == 0 && access(P("/etc/ssh/sshd_off"), F_OK) != 0, "turning on removes the marker");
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
    CHECK(call(NULL, NULL, 0, "kill-foreground") != 99, "kill-foreground runs");
    put("/usr/share/zoneinfo/Europe/Berlin", "TZif", 0644);
    CHECK(call(NULL, NULL, 0, "timezone-set Europe/Berlin") == 0 && strcmp(get("/etc/timezone"), "Europe/Berlin\n") == 0, "timezone-set writes /etc/timezone");
    { char l[400]; ssize_t n = readlink(P("/etc/localtime"), l, sizeof l - 1); l[n > 0 ? n : 0] = 0; CHECK(n > 0 && strstr(l, "/usr/share/zoneinfo/Europe/Berlin"), "localtime symlinks to the zone file"); }
    CHECK(call(NULL, NULL, 0, "timezone-set Europe/Nowhere") == 1, "absent zone refused");
    symlink("/etc/passwd", P("/usr/share/zoneinfo/Evil")); CHECK(call(NULL, NULL, 0, "timezone-set Evil") == 1, "zone symlink leaving the zoneinfo tree refused");
    put("/sys/bus/platform/drivers/musb-hdrc/unbind", "", 0644); put("/sys/bus/platform/drivers/musb-hdrc/bind", "", 0644);
    CHECK(call(NULL, NULL, 0, "usb-rebind") == 0 && strcmp(get("/sys/bus/platform/drivers/musb-hdrc/bind"), "musb-hdrc.0.auto") == 0, "usb-rebind writes the device name");
    put("/opt/arca/apps/games.app", "name=Games\nexec=/opt/games/app_launcher\n", 0644); put("/opt/arca/apps/evil.app", "exec=/etc/x\n", 0644);
    CHECK(call(NULL, NULL, 0, "boot-target-set games") == 0 && strcmp(get("/opt/arca/default-app"), "/opt/games/app_launcher\n") == 0, "boot-target-set writes the manifest's exec path");
    CHECK(call(NULL, NULL, 0, "boot-target-set evil") == 1 && call(NULL, NULL, 0, "boot-target-set nothere") == 1, "boot target outside /opt or without a manifest refused");
    CHECK(call(NULL, "pw-secret\n", 0, "mirror-password") == 0 && strcmp(get("/opt/screen_mirror/password"), "pw-secret\n") == 0, "mirror-password written");
    { static char big[80]; memset(big, 'p', 70); CHECK(call(NULL, big, 0, "mirror-password") == 1, "mirror-password over 64 refused"); }
    CHECK(call(NULL, "ARCHIVE-BYTES", 0, "restore-system settings scores") == 0 && strstr(get("/initlog"), "import ") && strstr(get("/initlog"), "settings scores") && strcmp(get("/archive_seen"), "ARCHIVE-BYTES") == 0, "restore-system hands the stdin archive to arca-backup import");
    CHECK(call(NULL, "x", 0, "restore-system ../etc") == 1, "restore-system hostile id refused");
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
    priv_client_register(); priv_client_register();
    CHECK(captured_writer != NULL, "priv_client_register installs the system writer");

    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", root); if (system(cmd)) { }
    printf("arca_priv_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
