/* Host test: the Network page's text rules (control_panel/network_fmt.h) and the middle cut
 * text_fit_mid (common/common.c).  Build line (WSL, from native_apps/):
 *   gcc -Wall -Wextra -I common -I control_panel tests/network_fmt_test.c \
 *     <the common objects as in tests/list_view_test.c> -o /tmp/network_fmt_test */
#include "network_fmt.h"
#include "common.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    char b[64];
    /* label "eth0:avahi" belongs to eth0; "eth01" and "eth" do not */
    CHECK(net_label_is_iface("eth0", "eth0"));
    CHECK(net_label_is_iface("eth0:avahi", "eth0"));
    CHECK(!net_label_is_iface("eth01", "eth0"));
    CHECK(!net_label_is_iface("eth0:avahi", "eth"));
    CHECK(!net_label_is_iface("wlan0", "eth0"));

    uint32_t ll = (169u << 24) | (254u << 16) | (13u << 8) | 176u;
    CHECK(net_is_link_local(ll));
    CHECK(!net_is_link_local((192u << 24) | (168u << 16) | 1));
    CHECK(!net_is_link_local((169u << 24) | (253u << 16)));
    net_format_ip(b, sizeof b, ll);
    CHECK(strcmp(b, "169.254.13.176 LINK-LOCAL") == 0);
    net_format_ip(b, sizeof b, (192u << 24) | (168u << 16) | (50u << 8) | 73u);
    CHECK(strcmp(b, "192.168.50.73") == 0);

    net_format_gateway(b, sizeof b, 0, "eth0");
    CHECK(strcmp(b, "NONE (ON-LINK eth0)") == 0);
    net_format_gateway(b, sizeof b, (192u << 24) | (168u << 16) | (50u << 8) | 1u, "eth0");
    CHECK(strcmp(b, "192.168.50.1 (eth0)") == 0);

    /* middle cut: scale 1 = 6 px per char, so 120 px = 20 chars */
    const char *d1 = "Some Long Game v1.2 (1992-10-01)(Publisher) (Disk 1 of 2)[cr CSL]";
    const char *d2 = "Some Long Game v1.2 (1992-10-01)(Publisher) (Disk 2 of 2)[cr CSL]";
    char x[128], y[128], old1[128], old2[128];
    text_fit_mid(x, sizeof x, d1, 300, 1);
    text_fit_mid(y, sizeof y, d2, 300, 1);
    CHECK(strcmp(x, y) != 0);                        /* the disk number survives */
    CHECK(strstr(x, "1 of 2") && strstr(y, "2 of 2"));
    CHECK(strncmp(x, "Some Long", 9) == 0 && strstr(x, "...") != NULL);
    CHECK(text_measure_width(x, 1) <= 300);
    /* the old behaviour (text_truncate: tail cut) makes the two identical */
    text_truncate(old1, sizeof old1, d1, 300, 1);
    text_truncate(old2, sizeof old2, d2, 300, 1);
    CHECK(strcmp(old1, old2) == 0);                  /* documents the defect: the tail cut leaves both rows identical */

    text_fit_mid(x, sizeof x, "Short", 300, 1);       /* fits: untouched, case kept */
    CHECK(strcmp(x, "Short") == 0);
    text_fit_mid(x, sizeof x, d1, 0, 1);              /* no width limit */
    CHECK(strcmp(x, d1) == 0);
    text_fit_mid(x, sizeof x, d1, 24, 1);             /* 4 chars: no room for two ends */
    CHECK(strcmp(x, "...") == 0 || strlen(x) <= 4);
    text_fit_mid(x, 12, d1, 300, 1);                  /* small buffer: terminated, in bounds */
    CHECK(strlen(x) <= 11);
    text_fit_mid(x, 1, d1, 300, 1);
    CHECK(x[0] == '\0');
    /* multibyte: cut on code-point boundaries */
    text_fit_mid(x, sizeof x, "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 48, 1);
    CHECK(strcmp(x, "ééé...éé") == 0);   /* 8 of 10 fit: 3 + ... + 2 */

    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("network_fmt_test: all passed\n");
    return 0;
}
