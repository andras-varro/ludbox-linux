/* cad_chord_test: the Delete of Ctrl+Alt+Del never reaches an app; a plain Delete always does. */
#include <stdio.h>
#include "cad_chord.h"
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
#define D(c, code, v) cad_chord_drop(&(c), code, v)
int main(void)
{
    CadChord c = { 0, 0, 0 };
    CHECK(!D(c, KEY_DELETE, 1) && !D(c, KEY_DELETE, 2) && !D(c, KEY_DELETE, 0), "plain Del passes: press, repeat, release");
    CHECK(!D(c, KEY_LEFTCTRL, 1) && !D(c, KEY_LEFTALT, 1), "Ctrl and Alt presses pass");
    CHECK(D(c, KEY_DELETE, 1), "Del with Ctrl+Alt is dropped");
    CHECK(D(c, KEY_DELETE, 2), "its repeat is dropped");
    CHECK(!D(c, KEY_LEFTCTRL, 0) && !D(c, KEY_LEFTALT, 0), "Ctrl and Alt releases pass");
    CHECK(D(c, KEY_DELETE, 0), "its release is dropped even after Ctrl+Alt went up");
    CHECK(!D(c, KEY_DELETE, 1) && !D(c, KEY_DELETE, 0), "the next plain Del passes");
    /* right-hand modifiers, mixed */
    D(c, KEY_RIGHTCTRL, 1); D(c, KEY_LEFTALT, 1);
    CHECK(D(c, KEY_DELETE, 1) && D(c, KEY_DELETE, 0), "right Ctrl + left Alt chord dropped");
    D(c, KEY_RIGHTCTRL, 0);
    CHECK(!D(c, KEY_DELETE, 1) && !D(c, KEY_DELETE, 0), "Alt alone does not drop Del");
    D(c, KEY_LEFTALT, 0); D(c, KEY_LEFTCTRL, 1);
    CHECK(!D(c, KEY_DELETE, 1) && !D(c, KEY_DELETE, 0), "Ctrl alone does not drop Del");
    /* a Del that began plain, then Ctrl+Alt arrive: its release must pass, or the key sticks */
    D(c, KEY_LEFTCTRL, 0);
    CHECK(!D(c, KEY_DELETE, 1), "plain press passes");
    D(c, KEY_LEFTCTRL, 1); D(c, KEY_LEFTALT, 1);
    CHECK(!D(c, KEY_DELETE, 2) && !D(c, KEY_DELETE, 0), "its repeat and release still pass");
    CHECK(!D(c, KEY_A, 1) && !D(c, KEY_ESC, 1), "other keys are never dropped");
    if (!fails) printf("cad_chord_test: all passed\n");
    return fails ? 1 : 0;
}
