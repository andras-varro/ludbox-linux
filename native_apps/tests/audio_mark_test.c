/* Host regression for common/audio_mark.c: the state -> glyph rule, the waves per kind, the
 * Bluetooth path test and the "has a real output" rule over the Audio page's entry list.
 *
 *   cd native_apps && gcc -I. -I common -o build/audio_mark_test tests/audio_mark_test.c \
 *       common/audio_mark.c <the top_bar_test sources> -lpthread && ./build/audio_mark_test
 */
#include <stdio.h>
#include <string.h>

#include "common/audio_mark.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_kind(void)
{
    CHECK(audio_mark_kind(true, 0) == TB_AUDIO_MUTE);
    CHECK(audio_mark_kind(true, -3) == TB_AUDIO_MUTE);
    CHECK(audio_mark_kind(true, 1) == TB_AUDIO_W1);
    CHECK(audio_mark_kind(true, 4) == TB_AUDIO_W1);
    CHECK(audio_mark_kind(true, 5) == TB_AUDIO_W2);
    CHECK(audio_mark_kind(true, 9) == TB_AUDIO_W2);
    CHECK(audio_mark_kind(true, 10) == TB_AUDIO_W3);
    CHECK(audio_mark_kind(true, AUDIO_VOLUME_MAX) == TB_AUDIO_W3);
    CHECK(audio_mark_kind(false, 0) == TB_AUDIO_NOHW);
    CHECK(audio_mark_kind(false, 9) == TB_AUDIO_NOHW);
    /* AUDIO ENABLED off shows the red cross whatever the volume step */
    CHECK(audio_mark_kind(true, audio_mark_level(false, 9)) == TB_AUDIO_MUTE);
    CHECK(audio_mark_kind(true, audio_mark_level(false, AUDIO_VOLUME_MAX)) == TB_AUDIO_MUTE);
    CHECK(audio_mark_kind(true, audio_mark_level(true, 9)) == TB_AUDIO_W2);
    CHECK(audio_mark_waves(TB_AUDIO_MUTE) == 0);
    CHECK(audio_mark_waves(TB_AUDIO_NOHW) == 0);
    CHECK(audio_mark_waves(TB_AUDIO_W1) == 1);
    CHECK(audio_mark_waves(TB_AUDIO_W2) == 2);
    CHECK(audio_mark_waves(TB_AUDIO_W3) == 3);
}

static void test_bt_path(void)
{
    CHECK(audio_mark_path_is_bt("bluealsa:DEV=AA:BB"));
    CHECK(!audio_mark_path_is_bt("plughw:0,0"));
    CHECK(!audio_mark_path_is_bt(""));
    CHECK(!audio_mark_path_is_bt(NULL));
}

static void test_has_hw(void)
{
    AudioOutEntry auto_only[1] = { { AUDIO_OUT_CHOICE_AUTO, "auto", "AUTO" } };
    AudioOutEntry speaker[2] = { { AUDIO_OUT_CHOICE_AUTO, "auto", "AUTO" },
                                 { AUDIO_OUT_CHOICE_ONBOARD, "onboard", "SPEAKER" } };
    AudioOutEntry hdmi[2] = { { AUDIO_OUT_CHOICE_AUTO, "auto", "AUTO" },
                              { AUDIO_OUT_CHOICE_HDMI, "hdmi", "HDMI" } };
    AudioOutEntry usb[2] = { { AUDIO_OUT_CHOICE_AUTO, "auto", "AUTO" },
                             { AUDIO_OUT_CHOICE_USB, "usb", "USB" } };
    CHECK(!audio_mark_has_hw(auto_only, 1));
    CHECK(!audio_mark_has_hw(auto_only, 0));
    CHECK(!audio_mark_has_hw(NULL, 3));
    CHECK(audio_mark_has_hw(speaker, 2));      /* the RW20 amp is a real output: never grey */
    CHECK(audio_mark_has_hw(hdmi, 2));
    CHECK(audio_mark_has_hw(usb, 2));
}

int main(void)
{
    test_kind();
    test_bt_path();
    test_has_hw();
    printf("audio_mark_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
