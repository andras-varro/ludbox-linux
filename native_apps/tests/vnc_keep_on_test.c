/* Host regression: the VNC app's "keep screen on" setting.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -I ../vnc_client \
 *       -o build/vnc_keep_on_test tests/vnc_keep_on_test.c && ./build/vnc_keep_on_test
 *
 * Pins the config value (on/off, anything else is "not read") and the blanker decision: the default
 * never calls the blanker, switching on disables it once, switching off hands it back once.
 * Cannot see: the wiring in vnc_client.c and the settings row (needs a framebuffer); checked on the panel.
 */
#include "vnc_keep_on.h"
#include <stdio.h>

static int fails, passes;
#define CHECK(cond, ...) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    CHECK(VNC_DEFAULT_KEEP_SCREEN_ON == 0, "default is off (follow the system)");

    CHECK(vnc_keep_on_parse("on") == 1, "'on' reads as 1");
    CHECK(vnc_keep_on_parse("off") == 0, "'off' reads as 0");
    CHECK(vnc_keep_on_parse("ON") == -1, "'ON' is not read (exact words only)");
    CHECK(vnc_keep_on_parse("1") == -1, "'1' is not read");
    CHECK(vnc_keep_on_parse("") == -1, "empty value is not read");

    /* Default: wanted off, nothing applied yet -> the blanker is never called. */
    CHECK(vnc_keep_on_step(false, false) == VNC_KEEP_NONE, "default never touches the blanker");
    /* Switch on: disable blanking once; staying on does nothing more. */
    CHECK(vnc_keep_on_step(true, false) == VNC_KEEP_DISABLE, "on disables blanking");
    CHECK(vnc_keep_on_step(true, true) == VNC_KEEP_NONE, "on stays on: no second call");
    /* Switch off again: hand blanking back once. */
    CHECK(vnc_keep_on_step(false, true) == VNC_KEEP_ENABLE, "off re-enables blanking");
    CHECK(vnc_keep_on_step(false, false) == VNC_KEEP_NONE, "off stays off: no call");

    printf("vnc_keep_on_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
