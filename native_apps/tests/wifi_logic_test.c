/* Host regression for control_panel/wifi_logic.c (the pure Wi-Fi helpers) and
 * for wifi_country's mapping (wifi_country_for_files).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. \
 *       -o build/wifi_logic_test tests/wifi_logic_test.c control_panel/wifi_logic.c && ./build/wifi_logic_test
 *
 * Fixtures (zone.tab, timezone files, a fake /sys/class/net) are created in the
 * current directory and removed at the end; /usr/share/zoneinfo is never read.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "control_panel/wifi_logic.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static int write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fputs(text, f);
    fclose(f);
    return 0;
}

static const char *SCAN =
    "bssid / frequency / signal level / flags / ssid\n"
    "aa:bb:cc:dd:ee:01\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\tOffice\n"
    "aa:bb:cc:dd:ee:02\t2437\t-70\t[WPA2-PSK-CCMP][ESS]\tOffice\n"          /* weaker duplicate */
    "aa:bb:cc:dd:ee:03\t2462\t-55\t[WPA2-PSK-CCMP][ESS]\tCaf\\xc3\\xa9\n"   /* UTF-8 SSID, escaped */
    "aa:bb:cc:dd:ee:04\t2412\t-20\t[WPA2-PSK-CCMP][ESS]\t\n"               /* hidden: dropped */
    "aa:bb:cc:dd:ee:05\t5180\t-60\t[WPA2-EAP-CCMP][ESS]\tCorp\n"
    "aa:bb:cc:dd:ee:06\t2437\t-80\t[WEP][ESS]\tOld\n"
    "aa:bb:cc:dd:ee:07\t2437\t-65\t[ESS]\tGuest\n"
    "aa:bb:cc:dd:ee:08\t5180\t-50\t[WPA2-SAE-CCMP][ESS]\tLab\n"
    "aa:bb:cc:dd:ee:09\t2437\t-10\t[ESS]\tX\textra\n";                     /* 6 fields: dropped */

static const char *ZONE_TAB =
    "# country-code\tcoordinates\tTZ\tcomments\n"
    "#\tFR\t+4852+00220\tEurope/Paris\n"                                   /* comment: not a row */
    "US\t+404251-0740023\tAmerica/New_York\tEastern\n"
    "GB\t+513030-0000731\tEurope/London\n"
    "DE\t+5230+01322\tEurope/Berlin\n"
    "U1\t+0000+00000\tTest/Digit\n";                                         /* bad country code */

static void test_scan(void)
{
    WifiNet n[16];
    int got = wifi_parse_scan(SCAN, n, 16);
    CHECK(got == 6);
    if (got != 6) return;
    CHECK(strcmp(n[0].ssid, "Office") == 0 && n[0].signal_dbm == -40 && n[0].sec == WIFI_SEC_PSK);
    CHECK(strcmp(n[1].ssid, "Lab") == 0 && n[1].signal_dbm == -50 && n[1].sec == WIFI_SEC_SAE);
    CHECK(strcmp(n[2].ssid, "Caf\xc3\xa9") == 0 && n[2].signal_dbm == -55 && n[2].sec == WIFI_SEC_PSK);
    CHECK(strcmp(n[3].ssid, "Corp") == 0 && n[3].sec == WIFI_SEC_EAP);
    CHECK(strcmp(n[4].ssid, "Guest") == 0 && n[4].sec == WIFI_SEC_OPEN);
    CHECK(strcmp(n[5].ssid, "Old") == 0 && n[5].sec == WIFI_SEC_WEP);
    CHECK(wifi_parse_scan(SCAN, n, 2) == 2);
    CHECK(wifi_parse_scan("", n, 16) == 0);
    CHECK(wifi_parse_scan("bssid / frequency / signal level / flags / ssid\n", n, 16) == 0);
}

static void test_bars(void)
{
    CHECK(wifi_signal_bars(-40) == 4);
    CHECK(wifi_signal_bars(-55) == 4);
    CHECK(wifi_signal_bars(-56) == 3);
    CHECK(wifi_signal_bars(-67) == 3);
    CHECK(wifi_signal_bars(-68) == 2);
    CHECK(wifi_signal_bars(-85) == 1);
    CHECK(wifi_signal_bars(-86) == 0);
}

static void test_status(void)
{
    WifiStatus s;
    wifi_parse_status("bssid=aa:bb:cc:dd:ee:01\nfreq=2412\nssid=Office\nid=0\n"
                      "mode=station\nwpa_state=COMPLETED\nip_address=192.0.2.42\n"
                      "address=00:11:22:33:44:55\n", &s);
    CHECK(s.state == WIFI_ST_COMPLETED);
    CHECK(strcmp(s.ssid, "Office") == 0);
    CHECK(strcmp(s.ip, "192.0.2.42") == 0);

    wifi_parse_status("wpa_state=SCANNING\nbssid=aa:bb:cc:dd:ee:01\n", &s);
    CHECK(s.state == WIFI_ST_SCANNING);
    CHECK(s.ip[0] == 0);
    CHECK(s.ssid[0] == 0);

    wifi_parse_status("wpa_state=ASSOCIATING\n", &s);
    CHECK(s.state == WIFI_ST_ASSOCIATING);
    wifi_parse_status("wpa_state=4WAY_HANDSHAKE\n", &s);
    CHECK(s.state == WIFI_ST_HANDSHAKE);
    wifi_parse_status("wpa_state=DISCONNECTED\n", &s);
    CHECK(s.state == WIFI_ST_DISCONNECTED);
    wifi_parse_status("wpa_state=INTERFACE_DISABLED\n", &s);
    CHECK(s.state == WIFI_ST_INACTIVE);
    wifi_parse_status("bssid=aa:bb:cc:dd:ee:01\nid=0\n", &s);
    CHECK(s.state == WIFI_ST_UNKNOWN);
    wifi_parse_status("ssid=Caf\\xc3\\xa9\nwpa_state=COMPLETED\n", &s);
    CHECK(strcmp(s.ssid, "Caf\xc3\xa9") == 0);
}

static void test_ssid(void)
{
    char out[40], hex[80];
    CHECK(wifi_ssid_unescape("Caf\\xc3\\xa9", 11, out, sizeof out) == 5);
    CHECK(memcmp(out, "Caf\xc3\xa9", 5) == 0);
    CHECK(wifi_ssid_unescape("a\\x", 3, out, sizeof out) == 3);   /* incomplete escape: literal */
    CHECK(out[1] == '\\' && out[2] == 'x');
    CHECK(wifi_ssid_unescape("abcd", 4, out, 3) == -1);           /* does not fit */

    CHECK(wifi_ssid_hex("Office", 6, hex, sizeof hex) == 0);
    CHECK(strcmp(hex, "4f6666696365") == 0);
    CHECK(wifi_ssid_hex("Caf\xc3\xa9", 5, hex, sizeof hex) == 0);
    CHECK(strcmp(hex, "436166c3a9") == 0);
    CHECK(wifi_ssid_hex("", 0, hex, sizeof hex) == -1);
    CHECK(wifi_ssid_hex("123456789012345678901234567890123", 33, hex, sizeof hex) == -1);
    CHECK(wifi_ssid_hex("Office", 6, hex, 12) == -1);             /* needs 13 */
}

static void test_psk(void)
{
    char out[80];
    CHECK(!wifi_psk_valid("1234567"));
    CHECK(wifi_psk_valid("12345678"));
    CHECK(wifi_psk_valid("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));   /* 63 */
    CHECK(!wifi_psk_valid("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")); /* 64 */
    CHECK(!wifi_psk_valid("pass\tword1"));
    CHECK(!wifi_psk_valid("pass\x7fword1"));
    CHECK(!wifi_psk_valid("caf\xc3\xa9\xc3\xa9word"));
    CHECK(wifi_psk_valid("pa\"ss word"));
    CHECK(!wifi_psk_valid(""));
    CHECK(!wifi_psk_valid(NULL));

    CHECK(wifi_psk_quote("pa\"ss word", out, sizeof out) == 0);
    CHECK(strcmp(out, "\"pa\"ss word\"") == 0);
    CHECK(wifi_psk_quote("short", out, sizeof out) == -1);
    CHECK(wifi_psk_quote("password", out, 10) == -1);             /* needs 11 */
}

static void test_country(void)
{
    char c[3];
    CHECK(wifi_country_from_zone(ZONE_TAB, "America/New_York", c) == 0 && strcmp(c, "US") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "Europe/London", c) == 0 && strcmp(c, "GB") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "Europe/Paris", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "Test/Digit", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "Nowhere/City", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "America/New", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "america/new_york", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "UTC", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "Etc/GMT+5", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, "", c) == -1 && strcmp(c, "00") == 0);
    CHECK(wifi_country_from_zone(ZONE_TAB, NULL, c) == -1 && strcmp(c, "00") == 0);
}

static void test_files(void)
{
    char c[3], tz[64];
    const char *zt = "wifi_logic_test.zone.tab";
    const char *tzf = "wifi_logic_test.timezone";
    const char *missing = "wifi_logic_test.absent";

    CHECK(write_file(zt, ZONE_TAB) == 0);
    CHECK(write_file(tzf, "  Europe/London \r\n") == 0);
    CHECK(wifi_read_timezone(tzf, tz, sizeof tz) == 0 && strcmp(tz, "Europe/London") == 0);
    CHECK(write_file(tzf, "\n") == 0);
    CHECK(wifi_read_timezone(tzf, tz, sizeof tz) == -1);
    CHECK(wifi_read_timezone(missing, tz, sizeof tz) == -1);

    CHECK(write_file(tzf, "America/New_York\n") == 0);
    wifi_country_for_files(tzf, zt, c);
    CHECK(strcmp(c, "US") == 0);
    wifi_country_for_files(tzf, missing, c);
    CHECK(strcmp(c, "00") == 0);
    wifi_country_for_files(missing, zt, c);
    CHECK(strcmp(c, "00") == 0);
    CHECK(write_file(tzf, "UTC\n") == 0);
    wifi_country_for_files(tzf, zt, c);
    CHECK(strcmp(c, "00") == 0);

    remove(zt);
    remove(tzf);
}

static void test_iface(void)
{
    char name[32];
    /* eth0 (wired), lo, wlan0 with a wireless child; wlan1 has none. */
    CHECK(mkdir("wifi_logic_test.sys", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/eth0", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/lo", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/wlan1", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/wlan0", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/wlan0/wireless", 0700) == 0);
    CHECK(mkdir("wifi_logic_test.sys/wlan1/nonwireless", 0700) == 0);
    CHECK(wifi_find_iface("wifi_logic_test.sys", name, sizeof name) == 1);
    CHECK(strcmp(name, "wlan0") == 0);
    CHECK(rmdir("wifi_logic_test.sys/wlan0/wireless") == 0);
    CHECK(rmdir("wifi_logic_test.sys/wlan0") == 0);
    CHECK(rmdir("wifi_logic_test.sys/wlan1/nonwireless") == 0);
    CHECK(rmdir("wifi_logic_test.sys/wlan1") == 0);
    CHECK(wifi_find_iface("wifi_logic_test.sys", name, sizeof name) == 0);
    CHECK(rmdir("wifi_logic_test.sys/lo") == 0);
    CHECK(rmdir("wifi_logic_test.sys/eth0") == 0);
    CHECK(rmdir("wifi_logic_test.sys") == 0);
    CHECK(wifi_find_iface("wifi_logic_test.sys", name, sizeof name) == 0);
}

static void test_page_helpers(void)
{
    WifiSaved s[4];
    const char *nets =
        "network id / ssid / bssid / flags\n"
        "0\tOffice\tany\t[CURRENT]\n"
        "1\tCaf\\xc3\\xa9\tany\t\n"
        "x\tBad\tany\t\n"                 /* non-numeric id: dropped */
        "3\tLone\n";                      /* two fields: kept, not current */
    int n = wifi_parse_networks(nets, s, 4);
    CHECK(n == 3);
    if (n == 3) {
        CHECK(s[0].id == 0 && strcmp(s[0].ssid, "Office") == 0 && s[0].current);
        CHECK(s[1].id == 1 && strcmp(s[1].ssid, "Caf\xc3\xa9") == 0 && !s[1].current);
        CHECK(s[2].id == 3 && !s[2].current);
    }
    CHECK(wifi_parse_networks("", s, 4) == 0);
    CHECK(wifi_parse_networks(nets, s, 1) == 1);

    CHECK(wifi_sec_supported(WIFI_SEC_OPEN) && wifi_sec_supported(WIFI_SEC_PSK) &&
          wifi_sec_supported(WIFI_SEC_SAE));
    CHECK(!wifi_sec_supported(WIFI_SEC_WEP) && !wifi_sec_supported(WIFI_SEC_EAP) &&
          !wifi_sec_supported(WIFI_SEC_OTHER));
    CHECK(strcmp(wifi_key_mgmt(WIFI_SEC_OPEN), "NONE") == 0 && wifi_ieee80211w(WIFI_SEC_OPEN) == 0);
    CHECK(strcmp(wifi_key_mgmt(WIFI_SEC_SAE), "SAE") == 0 && wifi_ieee80211w(WIFI_SEC_SAE) == 2);
    CHECK(wifi_key_mgmt(WIFI_SEC_EAP) == NULL && wifi_ieee80211w(WIFI_SEC_EAP) == -1);

    WifiNet w = { "x", -50, WIFI_SEC_PSK };
    char d[40];
    wifi_row_detail(&w, 1, 1, d, sizeof d);  CHECK(strcmp(d, "CONNECTED 4/4") == 0);
    wifi_row_detail(&w, 0, 1, d, sizeof d);  CHECK(strcmp(d, "SAVED 4/4") == 0);
    wifi_row_detail(&w, 0, 0, d, sizeof d);  CHECK(strcmp(d, "4/4") == 0);
    w.signal_dbm = -90; w.sec = WIFI_SEC_OPEN;
    wifi_row_detail(&w, 0, 0, d, sizeof d);  CHECK(strcmp(d, "OPEN 0/4") == 0);
    w.sec = WIFI_SEC_EAP;
    wifi_row_detail(&w, 0, 1, d, sizeof d);  CHECK(strcmp(d, "UNSUPPORTED 0/4") == 0);
    wifi_row_detail(&w, 0, 0, d, 6);         CHECK(strlen(d) == 5);   /* truncates, terminated */

    CHECK(wifi_event_kind("CTRL-EVENT-SCAN-RESULTS ") == WIFI_EV_SCAN_RESULTS);
    CHECK(wifi_event_kind("CTRL-EVENT-CONNECTED - Connection to aa completed") == WIFI_EV_CONNECTED);
    CHECK(wifi_event_kind("CTRL-EVENT-SSID-TEMP-DISABLED id=0 ssid=\"a\" auth_failures=1 duration=10 reason=WRONG_KEY")
          == WIFI_EV_WRONG_KEY);
    CHECK(wifi_event_kind("CTRL-EVENT-SSID-TEMP-DISABLED id=0 reason=CONN_FAILED") == WIFI_EV_OTHER);
    CHECK(wifi_event_kind("CTRL-EVENT-DISCONNECTED bssid=aa reason=3") == WIFI_EV_DISCONNECTED);
    CHECK(wifi_event_kind("WPS-AP-AVAILABLE") == WIFI_EV_OTHER);
}

static void test_proc_wireless(void)
{
    const char *proc =
        "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
        " face | tus | link level noise |  nwid  crypt   frag  retry   misc | beacon | 22\n"
        "  wlan10: 0000   30.  -80.  -256        0      0      0      0      0        0\n"
        "  wlan1: 0000   40.  -70.  -256        0      0      0      0      0        0\n"
        "  wlan0: 0000   58.  -52.  -256        0      0      0      0      0        0\n";
    int dbm = 0;
    CHECK(wifi_parse_proc_wireless(proc, "wlan0", &dbm) == 0 && dbm == -52);
    CHECK(wifi_parse_proc_wireless(proc, "wlan1", &dbm) == 0 && dbm == -70);
    CHECK(wifi_parse_proc_wireless(proc, "wlan", &dbm) == -1);
    CHECK(wifi_parse_proc_wireless(proc, "wlan2", &dbm) == -1);
    CHECK(wifi_parse_proc_wireless("  wlan0: 0000    0.    0.  -256\n", "wlan0", &dbm) == -1);
    CHECK(wifi_parse_proc_wireless("", "wlan0", &dbm) == -1);
}

int main(void)
{
    test_page_helpers();
    test_scan();
    test_bars();
    test_proc_wireless();
    test_status();
    test_ssid();
    test_psk();
    test_country();
    test_files();
    test_iface();
    printf("wifi_logic_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
