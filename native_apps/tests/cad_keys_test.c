/* cad_keys_test: the Ctrl+Alt+Del screen's key state machine. */
#include <linux/input.h>
#include <stdio.h>
#include "arca_cad/cad_keys.h"
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
#define K(k, code, v) cad_keys_feed(&(k), EV_KEY, code, v)
int main(void)
{
    CadKeys k; cad_keys_init(&k);
    cad_keys_levels(&k, 1, 1, 1);   /* the opening chord still held */
    CHECK(K(k, KEY_DELETE, 2) == CAD_NONE, "repeat of the first Del ignored");
    CHECK(K(k, KEY_DELETE, 0) == CAD_NONE, "first Del release is not an action");
    CHECK(K(k, KEY_DELETE, 1) == CAD_REBOOT, "fresh Del press with Ctrl+Alt held reboots");
    CHECK(K(k, KEY_DELETE, 2) == CAD_NONE, "repeat after the second chord ignored");
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "Del press without a release in between ignored");
    cad_keys_init(&k); cad_keys_levels(&k, 0, 0, 1);
    K(k, KEY_LEFTCTRL, 1); K(k, KEY_RIGHTALT, 1);
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "the chord's own Del (never seen released) does not count");
    cad_keys_init(&k); cad_keys_levels(&k, 0, 0, 0);
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "Del alone does nothing");
    K(k, KEY_DELETE, 0); K(k, KEY_LEFTCTRL, 1);
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "Del with Ctrl only does nothing");
    K(k, KEY_DELETE, 0); K(k, KEY_LEFTALT, 1); K(k, KEY_LEFTCTRL, 0);
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "Del with Alt only does nothing");
    /* the right Ctrl held when the screen came up (bit 1), then released: Alt+Del alone must not reboot */
    cad_keys_init(&k); cad_keys_levels(&k, 2, 1, 0);
    K(k, KEY_RIGHTCTRL, 0);
    CHECK(K(k, KEY_DELETE, 1) == CAD_NONE, "right Ctrl held at start then released: Alt+Del does not reboot");
    cad_keys_init(&k); cad_keys_levels(&k, 2, 1, 0);
    CHECK(K(k, KEY_DELETE, 1) == CAD_REBOOT, "right Ctrl + Alt held at start: Del reboots");
    cad_keys_init(&k);
    CHECK(K(k, KEY_ESC, 1) == CAD_ESC && K(k, KEY_ESC, 0) == CAD_NONE && K(k, KEY_ESC, 2) == CAD_NONE, "Esc on press only");
    CHECK(K(k, KEY_ENTER, 1) == CAD_ENTER && K(k, KEY_KPENTER, 1) == CAD_ENTER, "Enter and keypad Enter");
    CHECK(K(k, KEY_ENTER, 2) == CAD_NONE, "Enter repeat ignored");
    CHECK(K(k, BTN_EAST, 1) == CAD_ESC && K(k, BTN_SOUTH, 1) == CAD_ENTER, "pad B is Esc, pad A is Enter");
    CHECK(cad_keys_feed(&k, EV_REL, KEY_ESC, 1) == CAD_NONE, "non-key event ignored");
    printf(fails ? "cad_keys_test: %d FAILED\n" : "cad_keys_test: all passed\n", fails);
    return fails != 0;
}
