/* Host regression for the ALSA device names and USB-audio presence in common/audio_out.c.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/audio_pcm_test tests/audio_pcm_test.c \
 *       common/audio_out.c common/board.c common/config.c common/audio_eq.c common/audio_enh.c \
 *       common/audio_gen.c -lm && ./build/audio_pcm_test
 *
 *   A  rw20 keeps plughw:0,0 onboard and plughw:1,0 USB whatever the card list says
 *   B  rpi4 picks the HDMI card of the enumeration, then the headphone card, by id or name
 *   C  onboard_cards reorders that preference; onboard_pcm / usb_pcm override it outright
 *   D  USB presence and the USB PCM follow the enumerated USB-Audio card, not /dev/dsp1
 *   E  the device functions read the injected card list and config file
 */
#include "audio_out.h"
#include "board.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
                  "plughw:3,0") == 0, "B3 rpi4 matches an id");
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

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
