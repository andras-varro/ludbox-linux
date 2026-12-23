/* Host regression for the ALSA device names and USB-audio presence in common/audio_out.c.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/audio_pcm_test tests/audio_pcm_test.c \
 *       common/audio_out.c common/board.c common/config.c common/audio_eq.c common/audio_enh.c \
 *       common/audio_gen.c common/kms_probe.c -lm && ./build/audio_pcm_test
 *
 *   A  rw20 keeps plughw:0,0 onboard and plughw:1,0 USB whatever the card list says
 *   B  rpi4 picks the HDMI card of the enumeration, then the headphone card, by id or name
 *   C  onboard_cards reorders that preference; onboard_pcm / usb_pcm override it outright
 *   D  USB presence and the USB PCM follow the enumerated USB-Audio card, not /dev/dsp1
 *   E  the device functions read the injected card list and config file
 *   F  the flat output list (AUTO, BLUETOOTH, USB, HDMI, HEADPHONES): entries per board, resolver, highlight
 *   K  vc4 KMS HDMI cards: the display's port, only with an EDID, opened by the default:CARD= name
 */
#include "audio_out.h"
#include "board.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static const char *CARDS_PI =
    " 0 [Headphones    ]: bcm2835_headpho - bcm2835 Headphones\n"
    "                      bcm2835 Headphones\n"
    " 1 [b1            ]: bcm2835_HDMI - bcm2835 HDMI 1\n"
    "                      bcm2835 HDMI 1\n"
    " 2 [Device        ]: USB-Audio - USB Audio Device\n"
    "                      C-Media USB Audio Device at usb-0000:01:00.0-1.2, full speed\n";

static const char *CARDS_RW20 =
    " 0 [Audio          ]: TWL4030 - TWL4030\n"
    "                      TWL4030\n"
    " 1 [Device        ]: USB-Audio - USB Audio Device\n"
    "                      C-Media at usb-musb-hdrc.0-1, full speed\n";

static const char *CARDS_NO_USB =
    " 0 [Audio          ]: TWL4030 - TWL4030\n"
    "                      TWL4030\n";

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static int conn_hdmi1(char *conn, int n)
{
    snprintf(conn, (size_t)n, "HDMI-A-1");
    return 0;
}

static int conn_hdmi2_path(char *conn, int n)
{
    snprintf(conn, (size_t)n, "/sys/class/drm/card1-HDMI-A-2");
    return 0;
}

static int conn_hdmi2(char *conn, int n)
{
    snprintf(conn, (size_t)n, "HDMI-A-2");
    return 0;
}

static int conn_unknown(char *conn, int n)
{
    return -1;
}

static const char *sel(BoardId b, const char *cards, const Config *c, bool usb)
{
    static char buf[64];
    return audio_out_pcm_select(b, cards, config_get(c, usb ? "usb_pcm" : "onboard_pcm", ""),
                                config_get(c, "onboard_cards", NULL), usb, buf, sizeof(buf));
}

int main(void)
{
    Config empty;
    config_init_path(&empty, "/nonexistent/audio_pcm.conf");
    audio_out_set_display_probe("/nonexistent/drm", conn_unknown);

    /* A */
    check(strcmp(sel(BOARD_RW20, CARDS_RW20, &empty, false), "plughw:0,0") == 0, "A1 rw20 onboard");
    check(strcmp(sel(BOARD_RW20, CARDS_RW20, &empty, true), "plughw:1,0") == 0, "A2 rw20 usb");
    check(strcmp(sel(BOARD_RW20, "", &empty, true), "plughw:1,0") == 0, "A3 rw20 usb, no list");
    check(strcmp(sel(BOARD_RW20, CARDS_PI, &empty, false), "plughw:0,0") == 0, "A4 rw20 ignores a Pi list");

    /* B */
    check(strcmp(sel(BOARD_RPI4, CARDS_PI, &empty, false), "plughw:1,0") == 0, "B1 rpi4 prefers HDMI (card 1)");
    check(strcmp(sel(BOARD_RPI4, " 0 [Headphones    ]: bcm2835_headpho - bcm2835 Headphones\n", &empty, false),
                  "plughw:0,0") == 0, "B2 rpi4 falls to the headphone card");
    check(strcmp(sel(BOARD_RPI4, " 3 [vc4hdmi0      ]: vc4-hdmi - vc4-hdmi-0\n", &empty, false),
                  "default:CARD=vc4hdmi0") == 0, "B3 rpi4 matches an id; a vc4 card opens by its converting name");
    check(strcmp(sel(BOARD_RPI4, "", &empty, false), "plughw:0,0") == 0, "B4 rpi4, nothing enumerated");

    /* C */
    Config c;
    config_init_path(&c, "/nonexistent/x");
    config_set(&c, "onboard_cards", "headphones,hdmi");
    check(strcmp(sel(BOARD_RPI4, CARDS_PI, &c, false), "plughw:0,0") == 0, "C1 preference list reorders");
    config_set(&c, "onboard_pcm", "plughw:5,1");
    check(strcmp(sel(BOARD_RPI4, CARDS_PI, &c, false), "plughw:5,1") == 0, "C2 onboard_pcm overrides");
    check(strcmp(sel(BOARD_RW20, CARDS_RW20, &c, false), "plughw:5,1") == 0, "C3 override applies on rw20");
    config_set(&c, "usb_pcm", "plughw:9,0");
    check(strcmp(sel(BOARD_RPI4, CARDS_PI, &c, true), "plughw:9,0") == 0, "C4 usb_pcm overrides");

    /* D */
    check(audio_out_usb_card(CARDS_PI) == 2, "D1 USB card index on the Pi list");
    check(audio_out_usb_card(CARDS_NO_USB) == -1, "D2 no USB card");
    check(strcmp(sel(BOARD_RPI4, CARDS_PI, &empty, true), "plughw:2,0") == 0, "D3 rpi4 usb pcm follows the card");
    check(audio_out_card_find(CARDS_PI, "no-such") == -1, "D4 unknown card");
    check(audio_out_card_find(CARDS_PI, "") == -1, "D5 empty needle");
    check(audio_out_card_find(NULL, "HDMI") == -1, "D6 null text");

    /* E */
    const char *cards = "tmp/audio_pcm_cards.txt";
    const char *conf = "tmp/audio_pcm_conf.txt";
    if (access("tmp", W_OK) != 0) {
        cards = "audio_pcm_cards.txt";
        conf = "audio_pcm_conf.txt";
    }
    write_file(cards, CARDS_PI);
    write_file(conf, "");
    audio_out_set_probe_paths(cards, conf);
    check(audio_out_usb_present(), "E1 usb present from the card list");
    check(strcmp(audio_out_device_pcm("/dev/dsp1"), "plughw:2,0") == 0, "E2 usb pcm follows the injected list");
    write_file(cards, CARDS_NO_USB);
    check(!audio_out_usb_present(), "E3 usb gone after unplug");
    write_file(conf, "onboard_pcm=plughw:7,0\n");
    check(strcmp(audio_out_device_pcm("/dev/dsp"), "plughw:7,0") == 0, "E4 device_pcm reads the config file");
    audio_out_set_probe_paths("/nonexistent/cards", "/nonexistent/conf");
    check(!audio_out_usb_present(), "E5 missing card list means no USB");
    check(strcmp(audio_out_device_pcm("/dev/dsp"), "plughw:0,0") == 0, "E6 default onboard");
    remove(cards);
    remove(conf);

    /* F  one flat output list: AUTO / BLUETOOTH / USB / HDMI / HEADPHONES (SPEAKER on rw20) */
    static const char *CARDS_PI400 = /* measured on a Pi 400, 2026-12-02 */
        " 0 [b1             ]: bcm2835_hdmi - bcm2835 HDMI 1\n"
        "                      bcm2835 HDMI 1\n";
    static const char *CARDS_PI3 = /* measured on a Pi 3B, 2026-12-02 */
        " 0 [b1             ]: bcm2835_hdmi - bcm2835 HDMI 1\n"
        "                      bcm2835 HDMI 1\n"
        " 1 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
        "                      bcm2835 Headphones\n";
    char fb[64];
    AudioOutEntry en[AUDIO_OUT_ENTRIES_MAX];
    /* the resolver */
    check(strcmp(audio_out_pcm_select(BOARD_RPI4, CARDS_PI400, "", NULL, false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F1 the real Pi 400 text: HDMI matches by driver and name, not id");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "auto", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F2 auto = HDMI first");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "headphones", false, fb, sizeof fb),
                 "plughw:1,0") == 0, "F3 headphones forced");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "hdmi", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F4 hdmi forced");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI400, "", NULL, "headphones", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F5 forced card absent falls back to auto order");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "onboard", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F6 legacy onboard = the board's own auto order");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "headphones", true, fb, sizeof fb),
                 "plughw:1,0") == 0 /* no USB card: legacy plughw:1,0 */, "F7 usb path ignores the choice");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RW20, CARDS_PI3, "", NULL, "headphones", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "F8 rw20 ignores a forced card");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "plughw:5,1", NULL, "headphones", false, fb, sizeof fb),
                 "plughw:5,1") == 0, "F9 onboard_pcm still wins");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", "Headphones,HDMI", "auto", false, fb, sizeof fb),
                 "plughw:1,0") == 0, "F9b onboard_cards still reorders the auto order");
    /* the choice names */
    check(audio_out_choice_of("hdmi") == AUDIO_OUT_CHOICE_HDMI &&
          audio_out_choice_of("headphones") == AUDIO_OUT_CHOICE_HEADPHONES &&
          audio_out_choice_of("onboard") == AUDIO_OUT_CHOICE_ONBOARD &&
          strcmp(audio_out_choice_name(AUDIO_OUT_CHOICE_HDMI), "hdmi") == 0 &&
          strcmp(audio_out_choice_label(AUDIO_OUT_CHOICE_HEADPHONES), "HEADPHONES") == 0, "F10 new values");
    /* the entry lists */
    int n = audio_out_entries(BOARD_RW20, CARDS_RW20, false, false, en);
    check(n == 2 && strcmp(en[0].value, "auto") == 0 && strcmp(en[1].value, "onboard") == 0 &&
          strcmp(en[1].label, "SPEAKER") == 0, "F11 rw20 bare: AUTO, SPEAKER");
    n = audio_out_entries(BOARD_RW20, CARDS_RW20, true, true, en);
    check(n == 4 && strcmp(en[0].label, "AUTO") == 0 && strcmp(en[1].label, "BLUETOOTH") == 0 &&
          strcmp(en[2].label, "USB") == 0 && strcmp(en[3].label, "SPEAKER") == 0, "F12 rw20 full order");
    n = audio_out_entries(BOARD_RW20, CARDS_PI3, false, false, en);
    check(n == 2, "F13 rw20 never lists HDMI or HEADPHONES, whatever the cards say");
    n = audio_out_entries(BOARD_RPI4, CARDS_PI400, false, false, en);
    check(n == 2 && strcmp(en[1].label, "HDMI") == 0 && strcmp(en[1].value, "hdmi") == 0,
          "F14 Pi 400: AUTO, HDMI (no HEADPHONES, no ONBOARD)");
    n = audio_out_entries(BOARD_RPI4, CARDS_PI3, false, false, en);
    check(n == 3 && strcmp(en[1].label, "HDMI") == 0 && strcmp(en[2].label, "HEADPHONES") == 0,
          "F15 Pi 3: AUTO, HDMI, HEADPHONES");
    n = audio_out_entries(BOARD_RPI4, CARDS_PI3, true, true, en);
    check(n == AUDIO_OUT_ENTRIES_MAX && strcmp(en[1].label, "BLUETOOTH") == 0 &&
          strcmp(en[2].label, "USB") == 0 && strcmp(en[3].label, "HDMI") == 0 &&
          strcmp(en[4].label, "HEADPHONES") == 0, "F16 Pi 3 with BT and USB: all five, in order");
    n = audio_out_entries(BOARD_RPI4, CARDS_PI400, true, false, en);
    check(n == 3 && strcmp(en[1].label, "BLUETOOTH") == 0 && strcmp(en[2].label, "HDMI") == 0,
          "F17 Pi 400 with BT only");
    n = audio_out_entries(BOARD_RPI4, "", false, false, en);
    check(n == 1 && strcmp(en[0].value, "auto") == 0, "F18 Pi with no card text: AUTO only");
    n = audio_out_entries(BOARD_RPI4, NULL, false, false, en);
    check(n == 1, "F19 NULL card text");
    /* which entry a saved value highlights */
    check(audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "hdmi", false, false) == AUDIO_OUT_CHOICE_HDMI &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "headphones", false, false) == AUDIO_OUT_CHOICE_HEADPHONES,
          "F20 forced cards highlight themselves");
    check(audio_out_entry_active(BOARD_RPI4, CARDS_PI400, "headphones", false, false) == AUDIO_OUT_CHOICE_AUTO,
          "F21 forced-absent highlights AUTO (that is what plays)");
    check(audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "onboard", false, false) == AUDIO_OUT_CHOICE_HDMI &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI400, "onboard", false, false) == AUDIO_OUT_CHOICE_HDMI,
          "F22 legacy onboard on a Pi highlights the card the resolver picks");
    check(audio_out_entry_active(BOARD_RPI4, "", "onboard", false, false) == AUDIO_OUT_CHOICE_AUTO,
          "F23 legacy onboard with no card: AUTO");
    check(audio_out_entry_active(BOARD_RW20, CARDS_RW20, "onboard", false, false) == AUDIO_OUT_CHOICE_ONBOARD,
          "F24 legacy onboard on rw20 is SPEAKER");
    check(audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "usb", false, false) == AUDIO_OUT_CHOICE_AUTO &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "usb", false, true) == AUDIO_OUT_CHOICE_USB &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "bluetooth", false, true) == AUDIO_OUT_CHOICE_AUTO &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "bluetooth", true, false) == AUDIO_OUT_CHOICE_BT &&
          audio_out_entry_active(BOARD_RPI4, CARDS_PI3, "auto", true, true) == AUDIO_OUT_CHOICE_AUTO,
          "F25 usb / bluetooth highlight only while present");
    check(audio_out_entry_active(BOARD_RW20, CARDS_RW20, "hdmi", false, false) == AUDIO_OUT_CHOICE_AUTO,
          "F26 a stored hdmi on rw20 highlights AUTO");
    /* the device functions follow the saved preference and ignore a stale onboard_out key */
    write_file(cards, CARDS_PI3);
    write_file(conf, "usb_pcm=plughw:9,0\nonboard_out=hdmi\n");
    audio_out_set_probe_paths(cards, conf);
    audio_out_set_device_pref("headphones");
    check(strcmp(audio_out_device_pcm("/dev/dsp"), board_profile() == BOARD_RPI4 ? "plughw:1,0" : "plughw:0,0") == 0,
          "F27 device_pcm follows a forced headphones (Pi) / is the speaker (rw20)");
    audio_out_set_device_pref("onboard");
    check(strcmp(audio_out_device_pcm("/dev/dsp"), "plughw:0,0") == 0 /* HDMI first on a Pi, card 0 on rw20 */,
          "F28 legacy onboard, and a leftover onboard_out key is ignored");
    audio_out_set_device_pref("auto");
    audio_out_set_probe_paths("/nonexistent/cards", "/nonexistent/conf");
    remove(cards);
    remove(conf);

    /* K  vc4 KMS: one HDMI card per port, chosen by the display's port and its EDID */
    static const char *CARDS_KMS =
        " 0 [vc4hdmi0       ]: vc4-hdmi - vc4-hdmi-0\n"
        "                      vc4-hdmi-0\n"
        " 1 [vc4hdmi1       ]: vc4-hdmi - vc4-hdmi-1\n"
        "                      vc4-hdmi-1\n"
        " 2 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
        "                      bcm2835 Headphones\n";
    const char *drm = access("tmp", W_OK) == 0 ? "tmp/audio_pcm_drm" : "audio_pcm_drm";
    char p1[128], p2[128], e1[160], e2[160];
    snprintf(p1, sizeof p1, "%s/card1-HDMI-A-1", drm);
    snprintf(p2, sizeof p2, "%s/card1-HDMI-A-2", drm);
    snprintf(e1, sizeof e1, "%s/edid", p1);
    snprintf(e2, sizeof e2, "%s/edid", p2);
    mkdir(drm, 0755);
    mkdir(p1, 0755);
    mkdir(p2, 0755);
    write_file(e1, "EDID");
    write_file(e2, "");
    audio_out_set_display_probe(drm, conn_hdmi1);
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "auto", false, fb, sizeof fb),
                 "default:CARD=vc4hdmi0") == 0, "K1 display on HDMI 1 with a sink: its card, by the converting name");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "headphones", false, fb, sizeof fb),
                 "plughw:2,0") == 0, "K2 headphones forced");
    write_file(e1, "");
    write_file(e2, "EDID");
    audio_out_set_display_probe(drm, conn_hdmi2);
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "hdmi", false, fb, sizeof fb),
                 "default:CARD=vc4hdmi1") == 0, "K3 display on HDMI 2: the second port's card");
    audio_out_set_display_probe(drm, conn_hdmi1);
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "auto", false, fb, sizeof fb),
                 "plughw:2,0") == 0, "K4 display port without an EDID: auto goes to the headphones");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "hdmi", false, fb, sizeof fb),
                 "plughw:2,0") == 0, "K5 forced hdmi without a sink falls back to the auto order");
    n = audio_out_entries(BOARD_RPI4, CARDS_KMS, false, false, en);
    check(n == 2 && en[1].choice == AUDIO_OUT_CHOICE_HEADPHONES, "K6 no sink: the list has no HDMI row");
    audio_out_set_display_probe(drm, conn_hdmi2);
    n = audio_out_entries(BOARD_RPI4, CARDS_KMS, false, false, en);
    check(n == 3 && en[1].choice == AUDIO_OUT_CHOICE_HDMI, "K7 a sink on the display's port: HDMI listed");
    write_file(e1, "EDID");
    audio_out_set_display_probe(drm, conn_hdmi2_path);
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "hdmi", false, fb, sizeof fb),
                 "default:CARD=vc4hdmi1") == 0, "K7b display connector given as a sysfs path is parsed");
    write_file(e1, "");
    audio_out_set_display_probe(drm, conn_unknown);
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_KMS, "", NULL, "auto", false, fb, sizeof fb),
                 "default:CARD=vc4hdmi1") == 0, "K8 display port unknown: the first port with an EDID");
    check(strcmp(audio_out_pcm_select_pref(BOARD_RPI4, CARDS_PI3, "", NULL, "auto", false, fb, sizeof fb),
                 "plughw:0,0") == 0, "K9 the firmware HDMI card keeps plughw");
    audio_out_set_display_probe(NULL, NULL);
    remove(e1);
    remove(e2);
    rmdir(p1);
    rmdir(p2);
    rmdir(drm);

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
