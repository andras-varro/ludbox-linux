/* pin_lock_test.c - the wrong-PIN lockout (pin_lock.h) and its persistence in profile.conf and parent.lock. */
#define ARCA_HOME_TEST_OVERRIDE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "arca_user.h"
#include "pin_lock.h"
#include "profiles.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void logic(void)
{
    PinLock l = { 0, 0 };
    long t = 1000000;
    for (int i = 0; i < PIN_LOCK_TRIES - 1; i++) {
        pin_lock_record_failure(&l, t);
        CHECK(!pin_lock_blocked(&l, t));
        CHECK(pin_lock_tries_left(&l) == PIN_LOCK_TRIES - 1 - i);
    }
    CHECK(l.fails == 4 && l.locked_until == 0);
    pin_lock_record_failure(&l, t);                                   /* the fifth */
    CHECK(pin_lock_blocked(&l, t) && pin_lock_remaining(&l, t) == 60 && l.locked_until == t + 60);
    CHECK(l.fails == 0);
    CHECK(pin_lock_remaining(&l, t + 20) == 40 && pin_lock_remaining(&l, t + 59) == 1);
    CHECK(!pin_lock_blocked(&l, t + 60) && pin_lock_remaining(&l, t + 60) == 0);
    CHECK(!pin_lock_blocked(&l, t + 500));
    /* a fresh five tries after the wait */
    for (int i = 0; i < 4; i++) pin_lock_record_failure(&l, t + 100);
    CHECK(!pin_lock_blocked(&l, t + 100));
    pin_lock_record_failure(&l, t + 100);
    CHECK(pin_lock_blocked(&l, t + 100) && l.locked_until == t + 160);
    /* success clears */
    pin_lock_record_failure(&l, t + 200);
    pin_lock_clear(&l);
    CHECK(l.fails == 0 && l.locked_until == 0 && !pin_lock_blocked(&l, t + 200));
    /* the clock jumped backward: a lock far in the future is one period, not years */
    PinLock j = { 0, t + 100000 };
    CHECK(pin_lock_remaining(&j, t) == PIN_LOCK_SECONDS && pin_lock_blocked(&j, t));
    pin_lock_normalize(&j, t);
    CHECK(j.locked_until == t + 60);
    PinLock k = { 2, t + 30 };
    pin_lock_normalize(&k, t);
    CHECK(k.locked_until == t + 30 && k.fails == 2);                  /* a normal lock is not touched */
    PinLock z = { 0, 0 };
    pin_lock_normalize(&z, 0);
    CHECK(z.locked_until == 0 && !pin_lock_blocked(&z, 0));
}

static void persistence(void)
{
    const char *root = "/tmp/pin_lock_test";
    char cmd[100];
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", root, root);
    if (system(cmd) != 0) { fails++; return; }
    profiles_set_home(root);
    char id[8];
    CHECK(profiles_add("Kid", 2, PROFILE_NORMAL, "Me", id, sizeof id) == 0);

    ProfileConf c;
    CHECK(profiles_conf_load(id, &c) == 0 && c.pin_fails == 0 && c.pin_locked_until == 0);
    CHECK(profiles_set_lock(id, 15) == 0);
    PinLock l = { 0, 0 };
    long now = 2000000;
    for (int i = 0; i < PIN_LOCK_TRIES; i++) pin_lock_record_failure(&l, now);
    CHECK(profiles_conf_load(id, &c) == 0);
    c.pin_fails = l.fails; c.pin_locked_until = l.locked_until;
    CHECK(profiles_conf_save(id, &c) == 0);
    /* "restart": reload from disk */
    ProfileConf d;
    CHECK(profiles_conf_load(id, &d) == 0);
    PinLock r = { d.pin_fails, d.pin_locked_until };
    CHECK(r.locked_until == now + 60 && pin_lock_remaining(&r, now + 10) == 50 && d.lock_min == 15);
    CHECK(profiles_set_pin(id, "$6$rounds=1000$x$y") == 0);           /* a new PIN lifts the lock, keeps lock_min */
    CHECK(profiles_conf_load(id, &d) == 0 && d.pin_locked_until == 0 && d.pin_fails == 0 && d.lock_min == 15);

    /* an old profile.conf without the new key */
    char path[600];
    snprintf(path, sizeof path, "%s", profiles_id_path(id, "profile.conf"));
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) { fputs("pin=abc\nidle_min=7\npin_fails=2\n", f); fclose(f); }
    CHECK(profiles_conf_load(id, &d) == 0 && d.pin_fails == 2 && d.pin_locked_until == 0 && d.lock_min == 5);   /* idle_min= is ignored */
    f = fopen(path, "w");
    if (f) { fputs("pin=abc\nlock_min=7\n", f); fclose(f); }
    CHECK(profiles_conf_load(id, &d) == 0 && d.lock_min == 5);          /* not a choice: the default */

    /* the parent PIN */
    int pf; long pu;
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 0 && pu == 0);
    PinLock p = { 0, 0 };
    for (int i = 0; i < PIN_LOCK_TRIES; i++) pin_lock_record_failure(&p, now);
    CHECK(profiles_parent_lock_save(p.fails, p.locked_until) == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pu == now + 60 && pf == 0);
    PinLock q = { 3, 0 };
    CHECK(profiles_parent_lock_save(q.fails, q.locked_until) == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 3 && pu == 0);
    pin_lock_clear(&q);
    CHECK(profiles_parent_lock_save(q.fails, q.locked_until) == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 0 && pu == 0);
    CHECK(access(profiles_parent_lock_path(), F_OK) != 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    logic();
    persistence();
    if (fails) { printf("pin_lock_test: %d FAILED\n", fails); return 1; }
    printf("pin_lock_test: all passed\n");
    return 0;
}
