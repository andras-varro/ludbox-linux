/* Host regression for common/net_mark.c: the mark's state rule (net_mark_kind)
 * and the /sys/class/net classification (net_mark_scan).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -o build/net_mark_test \
 *       tests/net_mark_test.c common/net_mark.c control_panel/wifi_ctl.c control_panel/wifi_logic.c \
 *       && ./build/net_mark_test
 *
 * The fake /sys/class/net is created in the current directory and removed at the
 * end.  Its names exist on no host, so no fixture link has an address.
 */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/net_mark.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static TbNet kind(bool wired, bool wired_up, bool wifi, bool daemon, WifiState st, bool addr,
                  uint32_t now, uint32_t *busy) {
    NetSample s = { wired, wired_up, wifi, daemon, st, addr };
    return net_mark_kind(&s, now, busy);
}

static void test_kind(void)
{
    uint32_t busy = 0;
    CHECK(kind(false, false, false, false, WIFI_ST_UNKNOWN, false, 1000, &busy) == TB_NET_NONE);
    CHECK(kind(true, false, false, false, WIFI_ST_UNKNOWN, false, 1000, &busy) == TB_NET_WIRED_OFF);
    CHECK(kind(true, true, false, false, WIFI_ST_UNKNOWN, false, 1000, &busy) == TB_NET_WIRED_ON);

    /* A connected cable wins; a dead one leaves the fan. */
    CHECK(kind(true, true, true, true, WIFI_ST_COMPLETED, true, 1000, &busy) == TB_NET_WIRED_ON);
    CHECK(kind(true, false, true, true, WIFI_ST_COMPLETED, true, 1000, &busy) == TB_NET_WIFI_ON);
    CHECK(kind(true, false, true, true, WIFI_ST_DISCONNECTED, false, 1000, &busy) == TB_NET_WIFI_SEARCH);

    /* No daemon: off, and the hold is dropped. */
    busy = 900;
    CHECK(kind(false, false, true, false, WIFI_ST_UNKNOWN, false, 1000, &busy) == TB_NET_WIFI_OFF);
    CHECK(busy == 0);
    CHECK(kind(false, false, true, true, WIFI_ST_DISCONNECTED, false, 1000, &busy) == TB_NET_WIFI_OFF);
    CHECK(kind(false, false, true, true, WIFI_ST_INACTIVE, false, 1000, &busy) == TB_NET_WIFI_OFF);

    /* Associated without an address yet is still searching. */
    CHECK(kind(false, false, true, true, WIFI_ST_COMPLETED, false, 2000, &busy) == TB_NET_WIFI_SEARCH);
    CHECK(busy == 2000);
    CHECK(kind(false, false, true, true, WIFI_ST_SCANNING, false, 3000, &busy) == TB_NET_WIFI_SEARCH);
    CHECK(kind(false, false, true, true, WIFI_ST_HANDSHAKE, false, 3500, &busy) == TB_NET_WIFI_SEARCH);
    CHECK(busy == 3500);

    /* Between scans the daemon says DISCONNECTED: the hold keeps it searching. */
    CHECK(kind(false, false, true, true, WIFI_ST_DISCONNECTED, false, 3500 + NET_MARK_HOLD_MS - 1, &busy)
          == TB_NET_WIFI_SEARCH);
    CHECK(kind(false, false, true, true, WIFI_ST_DISCONNECTED, false, 3500 + NET_MARK_HOLD_MS, &busy)
          == TB_NET_WIFI_OFF);

    CHECK(kind(false, false, true, true, WIFI_ST_COMPLETED, true, 40000, &busy) == TB_NET_WIFI_ON);
    CHECK(busy == 40000);
    CHECK(net_mark_is_wifi(TB_NET_WIFI_OFF) && net_mark_is_wifi(TB_NET_WIFI_ON));
    CHECK(!net_mark_is_wifi(TB_NET_WIRED_ON) && !net_mark_is_wifi(TB_NET_NONE));
}

#define SYS "net_mark_test.sys"

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void test_scan(void)
{
    NetSample s;
    char wif[32];
    const char *dirs[] = {
        SYS, SYS "/nmt-lo", SYS "/nmt-br0", SYS "/nmt-e0", SYS "/nmt-e0/device",
        SYS "/nmt-w1", SYS "/nmt-w1/wireless", SYS "/nmt-w0", SYS "/nmt-w0/wireless",
        SYS "/nmt-w0/device",
    };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        CHECK(mkdir(dirs[i], 0700) == 0);
    }
    put(SYS "/nmt-lo/type", "772\n");
    put(SYS "/nmt-br0/type", "1\n");          /* virtual: no device */
    put(SYS "/nmt-br0/carrier", "1\n");
    put(SYS "/nmt-e0/type", "1\n");
    put(SYS "/nmt-e0/carrier", "0\n");
    put(SYS "/nmt-w0/type", "1\n");

    memset(&s, 0xff, sizeof s);
    net_mark_scan(SYS, &s, wif, sizeof wif);
    CHECK(s.wired && !s.wired_up);
    CHECK(s.wifi && strcmp(wif, "nmt-w0") == 0 && !s.wifi_addr);

    /* Carrier alone is not connected: the link has no address. */
    put(SYS "/nmt-e0/carrier", "1\n");
    net_mark_scan(SYS, &s, wif, sizeof wif);
    CHECK(s.wired && !s.wired_up);

    /* Without the Wi-Fi links only the cable is left. */
    CHECK(rmdir(SYS "/nmt-w0/wireless") == 0 && rmdir(SYS "/nmt-w0/device") == 0);
    CHECK(remove(SYS "/nmt-w0/type") == 0 && rmdir(SYS "/nmt-w0") == 0);
    CHECK(rmdir(SYS "/nmt-w1/wireless") == 0 && rmdir(SYS "/nmt-w1") == 0);
    net_mark_scan(SYS, &s, wif, sizeof wif);
    CHECK(s.wired && !s.wifi && wif[0] == '\0');

    CHECK(remove(SYS "/nmt-e0/carrier") == 0 && remove(SYS "/nmt-e0/type") == 0);
    CHECK(rmdir(SYS "/nmt-e0/device") == 0 && rmdir(SYS "/nmt-e0") == 0);
    net_mark_scan(SYS, &s, wif, sizeof wif);
    CHECK(!s.wired && !s.wifi);

    CHECK(remove(SYS "/nmt-br0/carrier") == 0 && remove(SYS "/nmt-br0/type") == 0);
    CHECK(rmdir(SYS "/nmt-br0") == 0);
    CHECK(remove(SYS "/nmt-lo/type") == 0 && rmdir(SYS "/nmt-lo") == 0);
    CHECK(rmdir(SYS) == 0);
    net_mark_scan(SYS, &s, wif, sizeof wif);
    CHECK(!s.wired && !s.wired_up && !s.wifi && !s.wifi_addr && wif[0] == '\0');
}

int main(void)
{
    test_kind();
    test_scan();
    printf("net_mark_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
