/* Host regression: "back" on the vnc_client Settings page.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -I ../vnc_client \
 *       -o build/vnc_settings_back_test tests/vnc_settings_back_test.c \
 *       ../vnc_client/vnc_pad.c common/ui_focus.c common/input_scan.c && ./build/vnc_settings_back_test
 *
 * Pins today's behaviour, which is NOT "discard": Esc and pad B both become VNC_NAV_BACK, which the
 * page turns into a tap on its top bar back arrow; Back then saves edited fields quietly
 * (vnc_settings_back_needs_save) and writes nothing when nothing changed.  Select and Backspace do
 * not go back on the main page.  Cannot see: the loop in vnc_settings.c that taps the back-arrow rectangle
 * and calls the save (needs a framebuffer), so that wiring is checked on the panel.
 */
#include "vnc_pad.h"
#include "vnc_settings_back.h"
#include <stdio.h>
#include <string.h>

static int fails, passes;
#define CHECK(cond, ...) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    InputConfig cfg;
    VncPadMap m;
    VncNavPad s;
    const VncPadRange R = { -32768, 32767 };
    input_config_defaults(&cfg);
    vnc_pad_map_from_config(&m, &cfg);
    vnc_nav_pad_reset(&s, R, R);

    CHECK(vnc_nav_key(KEY_ESC, 1) == VNC_NAV_BACK, "Esc press is back");
    CHECK(vnc_nav_key(KEY_BACKSPACE, 1) == VNC_NAV_NONE, "Backspace is not back on the main page");
    CHECK(vnc_nav_pad_event(&s, &m, EV_KEY, BTN_EAST, 1) == VNC_NAV_BACK, "pad B press is back");
    CHECK(vnc_nav_pad_event(&s, &m, EV_KEY, BTN_EAST, 0) == VNC_NAV_NONE, "pad B release: nothing");
    CHECK(vnc_nav_pad_event(&s, &m, EV_KEY, BTN_SELECT, 1) == VNC_NAV_NONE, "pad Select is not back");

    VNCConfig live, work;
    memset(&live, 0, sizeof live);
    live.port = 5900; live.compress_level = 6;
    work = live;
    CHECK(!vnc_settings_back_needs_save(&work, &live), "unchanged: back writes nothing");
    work.port = 5901;
    CHECK(vnc_settings_back_needs_save(&work, &live), "edited port: back saves it quietly");
    work = live; work.content_full = 1;
    CHECK(vnc_settings_back_needs_save(&work, &live), "edited content toggle: back saves it");

    printf("vnc_settings_back_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
