/* Host regression: "back" on the Ludkino PLAYER screen (jfvideo/jv_player_back.h, used by player_input in jv_ui.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -I jfvideo \
 *       -o build/jv_player_back_test tests/jv_player_back_test.c && ./build/jv_player_back_test
 *
 * Pins: Esc and Start (BTN_ID_PAUSE), pad B (BTN_ID_CANCEL) and Select/Backspace (BTN_ID_BACK) each hide the
 * overlay when it is up, else emit a leave (JV_EV_BACK: the core saves the resume position, stops playback
 * and pops to the list; that half is jv_core_test's).  Other keys do nothing.  Cannot see: that player_input
 * reaches this branch only when no other key is pressed in the same frame (needs a framebuffer).
 */
#include "jv_player_back.h"
#include <stdio.h>
#include <string.h>

static int fails, passes;
#define CHECK(cond, ...) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static JvPlayerBack act(int id, bool ov) {
    static InputState in;
    memset(&in, 0, sizeof in);
    if (id >= 0) in.buttons[id].pressed = true;
    return jv_player_back_action(&in, ov);
}

int main(void) {
    const int back_ids[] = { BTN_ID_PAUSE, BTN_ID_CANCEL, BTN_ID_BACK };
    const char *names[] = { "Esc/Start", "pad B", "Select/Backspace" };
    for (int i = 0; i < 3; i++) {
        CHECK(act(back_ids[i], false) == JV_PBACK_LEAVE, "%s with overlay hidden leaves", names[i]);
        CHECK(act(back_ids[i], true) == JV_PBACK_HIDE_OVERLAY, "%s with overlay up hides it", names[i]);
    }
    CHECK(act(-1, false) == JV_PBACK_NONE && act(-1, true) == JV_PBACK_NONE, "no key: nothing");
    CHECK(act(BTN_ID_ACTION, false) == JV_PBACK_NONE, "Enter is not back");
    CHECK(act(BTN_ID_JUMP, true) == JV_PBACK_NONE, "A is not back");
    CHECK(jv_player_back_action(NULL, false) == JV_PBACK_NONE, "NULL input: nothing");
    printf("jv_player_back_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
