/* arca_rescue_test.c - the rescue screen's pure parts: the log tail sanitiser, the exit-code map,
 * the root password check and the order of the launcher-settings reset (drop to the user before any
 * path is touched). */
#include "rescue_core.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "sha512crypt.h"

static int fails = 0, passes = 0;
#define CHECK(c, msg) do { if (c) passes++; else { fails++; printf("FAIL: %s\n", msg); } } while (0)

/* ---- the recorded reset ---- */
static char trace[16][64];
static int ntrace;
static int drop_rc, exists_rc, rename_rc;
static struct passwd g_pw;
static void rec(const char *s) { if (ntrace < 16) snprintf(trace[ntrace++], 64, "%s", s); }
static struct passwd *h_lookup(const char *u) { rec("lookup"); return strcmp(u, "nobody-here") == 0 ? NULL : &g_pw; }
static int h_drop(const struct passwd *pw) { (void)pw; rec("drop"); return drop_rc; }
static int h_exists(const char *p) { char b[64]; snprintf(b, sizeof b, "exists %s", p); rec(b); return exists_rc; }
static int h_rename(const char *a, const char *b) { char t[64]; snprintf(t, sizeof t, "rename %s", b); (void)a; rec(t); return rename_rc; }

static char prof_ids[8][8];
static int nprof;
static int h_profile_ids(const char *dir, char ids[][8], int max)
{
    char b[64]; snprintf(b, sizeof b, "list %s", dir); rec(b);
    int n = nprof < max ? nprof : max;
    for (int i = 0; i < n; i++) memcpy(ids[i], prof_ids[i], 8);
    return n;
}
static int has_trace(const char *s) { for (int i = 0; i < ntrace; i++) if (strstr(trace[i], s)) return 1; return 0; }
static int count_prefix(const char *p) { int c = 0; for (int i = 0; i < ntrace; i++) if (strncmp(trace[i], p, strlen(p)) == 0) c++; return c; }

static int has_path_touch_before_drop(void)
{
    int dropped = 0;
    for (int i = 0; i < ntrace; i++) {
        if (strcmp(trace[i], "drop") == 0) dropped = 1;
        else if (!dropped && (strncmp(trace[i], "exists", 6) == 0 || strncmp(trace[i], "rename", 6) == 0)) return 1;
    }
    return 0;
}

static int fake_verify(const char *pw, const char *field)
{
    char buf[64];
    snprintf(buf, sizeof buf, "$6$s$%s", pw);
    return strcmp(buf, field) == 0;
}

static int lock_stub_calls;
static int lock_stub(const char *pw, const char *field) { (void)field; lock_stub_calls++; return strcmp(pw, "good") == 0; }

int main(void)
{
    char out[RESCUE_TAIL_LINES][RESCUE_LINE_MAX];

    /* tail: last N lines, control chars and high bytes stripped, long lines cut */
    {
        char raw[4096] = "";
        for (int i = 0; i < 40; i++) { char l[32]; snprintf(l, sizeof l, "line %d\n", i); strcat(raw, l); }
        int n = rescue_tail(raw, strlen(raw), RESCUE_TAIL_LINES, out);
        CHECK(n == 15, "tail: 15 lines of 40");
        CHECK(strcmp(out[0], "line 25") == 0 && strcmp(out[14], "line 39") == 0, "tail: the LAST lines, in order");
        n = rescue_tail("a\nb", 3, 15, out);
        CHECK(n == 2 && strcmp(out[1], "b") == 0, "tail: no trailing newline, fewer lines than asked");
        n = rescue_tail("a\n\n\r\nb\n\n", 8, 15, out);
        CHECK(n == 2, "tail: empty lines skipped");
        CHECK(rescue_tail("", 0, 15, out) == 0, "tail: empty input");
        const char evil[] = "ok\x1b[31mred\x07 tab\there \xc3\xa9\x7f\x01 end\n";
        n = rescue_tail(evil, sizeof evil - 1, 15, out);
        int bad = 0;
        for (const char *p = out[0]; *p; p++) if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7f) bad = 1;
        CHECK(n == 1 && !bad, "tail: no control character or high byte survives");
        CHECK(strstr(out[0], "\x1b") == NULL && strstr(out[0], "tab here") != NULL, "tail: ESC gone, tab becomes a space");
        char longl[1024];
        memset(longl, 'x', sizeof longl - 2); longl[sizeof longl - 2] = '\n'; longl[sizeof longl - 1] = 0;
        n = rescue_tail(longl, strlen(longl), 15, out);
        CHECK(n == 1 && strlen(out[0]) == RESCUE_LINE_MAX - 1, "tail: a long line is cut to the buffer");
        char many[RESCUE_TAIL_LINES][RESCUE_LINE_MAX];
        CHECK(rescue_tail("x\ny\n", 4, 1, many) == 1 && strcmp(many[0], "y") == 0, "tail: max_lines 1");
    }

    /* exit codes */
    CHECK(rescue_exit_for(RESCUE_RETRY, 1) == 0, "exit: retry is 0");
    CHECK(rescue_exit_for(RESCUE_REBOOT, 1) == 10 && rescue_exit_for(RESCUE_POWEROFF, 1) == 11, "exit: reboot 10, poweroff 11");
    CHECK(rescue_exit_for(RESCUE_ROLLBACK, 1) == 12, "exit: rollback 12");
    CHECK(rescue_exit_for(RESCUE_REBOOT, 0) == -1 && rescue_exit_for(RESCUE_ROLLBACK, 0) == -1, "exit: a failed action keeps the screen up");
    CHECK(rescue_exit_for(RESCUE_WHY, 1) == -1 && rescue_exit_for(RESCUE_RESET, 1) == -1 && rescue_exit_for(RESCUE_SSH, 1) == -1,
          "exit: why, reset and ssh keep the screen up");

    /* password check */
    {
        const char shadow[] = "daemon:*:1:0::::::\nroot:$6$s$secret:19000:0:99999:7:::\narca:$6$s$arca::::\n";
        char f[128];
        CHECK(rescue_shadow_field(shadow, "root", f, sizeof f) == 0 && strcmp(f, "$6$s$secret") == 0, "shadow: root field");
        CHECK(rescue_shadow_field(shadow, "roo", f, sizeof f) == -1, "shadow: a prefix of a name is not the name");
        CHECK(rescue_shadow_field(shadow, "nobody", f, sizeof f) == -1, "shadow: absent user");
        CHECK(rescue_password_ok("$6$s$secret", "secret", fake_verify) == 1, "password: right one");
        CHECK(rescue_password_ok("$6$s$secret", "wrong", fake_verify) == 0, "password: wrong one");
        CHECK(rescue_password_ok("!", "!", fake_verify) == 0 && rescue_password_ok("", "", fake_verify) == 0 &&
              rescue_password_ok("*", "x", fake_verify) == 0, "password: a locked or empty field never matches");
        CHECK(rescue_password_ok("$6$s$secret", NULL, fake_verify) == 0, "password: none given");
    }

    /* reset: drop first, then paths */
    RescueOps ops = { h_lookup, h_drop, h_exists, h_rename, NULL, NULL };
    memset(&g_pw, 0, sizeof g_pw);
    g_pw.pw_dir = "/home/u1";
    drop_rc = 0; exists_rc = 1; rename_rc = 0; ntrace = 0;
    CHECK(rescue_reset_launcher(&ops, "u1", "20261218-101500") == RESCUE_RESET_OK, "reset: ok");
    CHECK(!has_path_touch_before_drop(), "reset: no path touched before the drop");
    CHECK(ntrace == 4 && strcmp(trace[1], "drop") == 0, "reset: lookup, drop, exists, rename in that order");
    CHECK(strcmp(trace[3], "rename /home/u1/.config/arca/launcher.bad-20261218-101500") == 0, "reset: renamed beside the original, from the passwd home");

    drop_rc = -1; ntrace = 0;
    CHECK(rescue_reset_launcher(&ops, "u1", "x") == RESCUE_RESET_DROP_FAIL, "reset: failed drop is reported");
    CHECK(ntrace == 2 && !has_path_touch_before_drop(), "reset: a failed drop touches no path at all");

    drop_rc = 0; ntrace = 0;
    CHECK(rescue_reset_launcher(&ops, "nobody-here", "x") == RESCUE_RESET_NO_USER && ntrace == 1, "reset: unknown user: nothing done");

    exists_rc = 0; ntrace = 0;
    CHECK(rescue_reset_launcher(&ops, "u1", "x") == RESCUE_RESET_NOTHING && strncmp(trace[ntrace - 1], "rename", 6) != 0, "reset: nothing to move aside");

    exists_rc = 1; rename_rc = -1;
    CHECK(rescue_reset_launcher(&ops, "u1", "x") == RESCUE_RESET_FAIL, "reset: failed rename");

    /* profiles: each person's launcher folder is put aside too, and nothing else under profiles/ is touched */
    {
        RescueOps pops = { h_lookup, h_drop, h_exists, h_rename, h_profile_ids, NULL };
        g_pw.pw_dir = "/home/u1";
        drop_rc = 0; exists_rc = 1; rename_rc = 0; ntrace = 0;
        strcpy(prof_ids[0], "p1"); strcpy(prof_ids[1], "p2"); strcpy(prof_ids[2], "parent.pin"); strcpy(prof_ids[3], "p1x"); strcpy(prof_ids[4], "p../..");
        nprof = 5;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_OK, "reset+profiles: ok");
        CHECK(!has_path_touch_before_drop(), "reset+profiles: no path touched before the drop");
        CHECK(count_prefix("rename ") == 3, "reset+profiles: the account's launcher folder and one per profile are moved");
        CHECK(has_trace("rename /home/u1/profiles/p1/.config/arca/launcher.bad-s") &&
              has_trace("rename /home/u1/profiles/p2/.config/arca/launcher.bad-s"), "reset+profiles: each profile's launcher folder is renamed beside itself");
        int stray = 0;
        for (int i = 0; i < ntrace; i++)
            if (strncmp(trace[i], "rename ", 7) == 0 && !strstr(trace[i], "/.config/arca/launcher.bad-")) stray++;
        CHECK(stray == 0, "reset+profiles: only launcher folders are ever renamed (saves, states, registry, PIN files stay)");
        CHECK(!has_trace("rename /home/u1/profiles/parent.pin") && !has_trace("exists /home/u1/profiles/p1x/.config/arca/launcher") &&
              !has_trace("exists /home/u1/profiles/p../../.config/arca/launcher"), "reset+profiles: a listed name that is not pN is never turned into a path");

        /* only profiles have launcher settings: still a reset */
        nprof = 2; ntrace = 0; exists_rc = 1; rename_rc = 0;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_OK && count_prefix("rename ") == 3, "reset+profiles: two profiles and the account");
        /* one rename fails: reported, the others still tried */
        ntrace = 0; rename_rc = -1;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_FAIL && count_prefix("rename ") == 3, "reset+profiles: a failed rename is reported and the rest are still tried");
        /* nothing to move anywhere */
        ntrace = 0; rename_rc = 0; exists_rc = 0;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_NOTHING && count_prefix("rename ") == 0, "reset+profiles: nothing to move aside");
        /* no profiles: the plain account reset, one rename */
        nprof = 0; ntrace = 0; exists_rc = 1;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_OK && count_prefix("rename ") == 1, "reset, no profiles: exactly the account's folder");
        /* a failed drop lists no profile either */
        nprof = 2; drop_rc = -1; ntrace = 0;
        CHECK(rescue_reset_launcher(&pops, "u1", "s") == RESCUE_RESET_DROP_FAIL && !has_trace("profiles"), "reset+profiles: a failed drop reads no profile folder");
        drop_rc = 0;
    }


    g_pw.pw_dir = "relative";
    ntrace = 0; rename_rc = 0;
    CHECK(rescue_reset_launcher(&ops, "u1", "x") == RESCUE_RESET_NO_USER && ntrace == 1, "reset: a non-absolute home is refused before the drop");

    /* ---- the password check is the in-process sha512crypt, rounds= included ---- */
    {
        char h5[300], h10[300];
        CHECK(sha512crypt_with_salt("secret", "abcdefgh", 5000, h5, sizeof h5) == 0, "verify: made a default-rounds hash");
        CHECK(sha512crypt_with_salt("secret", "abcdefgh", 10000, h10, sizeof h10) == 0 && strstr(h10, "rounds=10000$") != NULL, "verify: made a rounds= hash");
        CHECK(rescue_password_ok(h5, "secret", sha512crypt_verify) == 1, "verify: default rounds, right password");
        CHECK(rescue_password_ok(h10, "secret", sha512crypt_verify) == 1, "verify: rounds= hash, right password");
        CHECK(rescue_password_ok(h10, "Secret", sha512crypt_verify) == 0, "verify: rounds= hash, wrong password");
        CHECK(rescue_password_ok("$1$abc$xyz", "secret", sha512crypt_verify) == 0, "verify: a non-sha512 field never matches");
        CHECK(rescue_password_ok("!", "secret", sha512crypt_verify) == 0, "verify: a locked field never matches");
    }

    /* ---- the wrong-password count survives a restart of the screen ---- */
    {
        char path[] = "/tmp/rescue_lock_XXXXXX";
        int fd = mkstemp(path);
        if (fd >= 0) close(fd);
        CHECK(rescue_lock_active(path, 1000) == 0, "lock: a fresh file is open");
        for (int i = 0; i < 4; i++) rescue_lock_fail(path, 1000 + i);
        CHECK(rescue_lock_active(path, 1010) == 0, "lock: four failures do not lock");
        rescue_lock_fail(path, 1004);
        CHECK(rescue_lock_active(path, 1010) == 1, "lock: the fifth failure locks, as a later process sees it");
        CHECK(rescue_lock_active(path, 1063) == 1, "lock: still locked inside the 60 s window");
        CHECK(rescue_lock_active(path, 1064) == 0, "lock: open after 60 s");
        CHECK(rescue_lock_active(path, 900) == 0, "lock: a stamp in the future is no lock");
        rescue_lock_fail(path, 2000);
        CHECK(rescue_lock_active(path, 2001) == 0, "lock: the count restarts after a lockout window");
        for (int i = 0; i < 4; i++) rescue_lock_fail(path, 2001);
        CHECK(rescue_lock_active(path, 2002) == 1, "lock: and locks again at five");
        rescue_lock_clear(path);
        CHECK(rescue_lock_active(path, 2002) == 0, "lock: a right password clears it");
        CHECK(rescue_lock_active("/nonexistent-dir/x", 1) == 0, "lock: an unreadable file is no lock here (the shadow check still decides)");
        /* the guess itself runs under the lock: check, verify and update are one step */
        rescue_lock_clear(path);
        CHECK(rescue_lock_guess(path, 3000, "F", "good", lock_stub) == RESCUE_GUESS_OK, "guess: a right password passes");
        for (int i = 0; i < 5; i++) CHECK(rescue_lock_guess(path, 3001, "F", "bad", lock_stub) == RESCUE_GUESS_WRONG, "guess: a wrong password is recorded");
        lock_stub_calls = 0;
        CHECK(rescue_lock_guess(path, 3002, "F", "good", lock_stub) == RESCUE_GUESS_LOCKED && lock_stub_calls == 0,
              "guess: five failures lock, and the right password is not even tried");
        CHECK(rescue_lock_guess(path, 3062, "F", "good", lock_stub) == RESCUE_GUESS_OK, "guess: open again after 60 s");
        CHECK(rescue_lock_guess("/nonexistent-dir/x", 1, "F", "good", lock_stub) == RESCUE_GUESS_NOLOCK, "guess: no counter, no guess");
        unlink(path);
    }

    printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
