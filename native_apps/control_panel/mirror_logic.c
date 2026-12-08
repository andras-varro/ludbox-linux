/* mirror_logic.c — see mirror_logic.h. */
#include "mirror_logic.h"

#include <stdio.h>
#include <string.h>

int mirror_pw_parse(const char *text, char *out, size_t cap)
{
    if (cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!text || cap < MIRROR_PW_MAX + 1) {
        return -1;
    }
    size_t n = strcspn(text, "\r\n");
    if (n == 0 || n > MIRROR_PW_MAX) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c <= 0x20 || c > 0x7e) {
            return -1;
        }
    }
    memcpy(out, text, n);
    out[n] = '\0';
    return 0;
}

int mirror_address(const char *ip, char *out, size_t cap)
{
    if (ip && ip[0]) {
        int n = snprintf(out, cap, "HTTP://%s:%d", ip, MIRROR_PORT);
        if (n > 0 && (size_t)n < cap) {
            return 1;
        }
    }
    snprintf(out, cap, "NO NETWORK");
    return 0;
}

const char *mirror_pw_word(MirrorPwState st)
{
    switch (st) {
    case MIRROR_PW_OK:     return "SET";
    case MIRROR_PW_ABSENT: return "NOT SET";
    default:               return "UNREADABLE";
    }
}

const char *mirror_note(bool mirror_on, bool control_on, MirrorPwState st)
{
    if (!mirror_on) {
        return st == MIRROR_PW_OK ? "SWITCHED OFF." : "SET A PASSWORD TO SWITCH ON.";
    }
    return control_on ? "KEYBOARD AND MOUSE FROM THE BROWSER ACT ON THIS UNIT."
                      : "VIEW ONLY. OPEN THE ADDRESS IN A BROWSER.";
}
