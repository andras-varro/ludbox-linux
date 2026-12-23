/* display_modes.h — the Display page's OUTPUT, RESOLUTION and PICTURE rows, pure
 * so a host test can drive them (tests/display_modes_test.c).
 *
 * OUTPUT steps through Auto and then the card's HDMI connectors; its stored
 * text is the config key display_output, "auto" or a connector name such as
 * "HDMI-A-1".  It is shown only on a card with more than one.
 * RESOLUTION steps through Auto and then the modes the chosen connector
 * offers; its stored text is the config key display_mode, "auto" or "WxH".
 * PICTURE is the key display_fit, "fit" (aspect kept, black bars) or "fill".
 * common/framebuffer.c reads all three at fb_init.  The mode text is parsed by
 * kms_mode_parse(), so this header needs common/kms_probe.c linked.
 */
#ifndef DISPLAY_MODES_H
#define DISPLAY_MODES_H

#include "../common/kms_probe.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define DMODE_MAX (KMS_MODES_MAX + 1)   /* Auto and every mode */

/* list = Auto (0x0) and then the modes in their order; at most max entries.
 * Returns how many. */
static inline int dmode_build(KmsSize *list, int max, const KmsSize *modes, int n) {
    int count = 0;
    if (max < 1) {
        return 0;
    }
    list[count++] = (KmsSize){ 0, 0 };
    for (int i = 0; i < n && count < max; i++) {
        list[count++] = modes[i];
    }
    return count;
}

/* The entry a stored text names.  0 (Auto) for "auto", for a text that is no
 * mode, and for a mode the list lacks. */
static inline int dmode_index(const KmsSize *list, int n, const char *stored) {
    KmsSize want;
    if (!stored || kms_mode_parse(stored, &want) != 0) {
        return 0;
    }
    for (int i = 1; i < n; i++) {
        if (list[i].w == want.w && list[i].h == want.h) {
            return i;
        }
    }
    return 0;
}

/* The text of entry i, for the config key and for the row: "auto" or "WxH".
 * An index outside the list is Auto. */
static inline void dmode_value(const KmsSize *list, int n, int i, char *out, size_t cap) {
    if (i < 1 || i >= n) {
        snprintf(out, cap, "auto");
    } else {
        snprintf(out, cap, "%dx%d", list[i].w, list[i].h);
    }
}

/* The entry after i, wrapping to Auto.  Steps OUTPUT and RESOLUTION alike. */
static inline int dmode_next(int i, int n) {
    return n > 0 ? (i + 1) % n : 0;
}

#define DOUT_RAW_MAX 8                  /* connectors read from the card */
#define DOUT_MAX (DOUT_RAW_MAX + 1)     /* Auto and the HDMI ones */

/* N of a connector named "HDMI-A-N"; 0 for any other name. */
static inline int dout_hdmi_number(const char *name) {
    if (!name || strncmp(name, "HDMI-A-", 7) != 0) {
        return 0;
    }
    const char *p = name + 7;
    if (*p < '1' || *p > '9') {
        return 0;
    }
    int n = 0;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
        n = n * 10 + (*p - '0');
        if (n > 99) {
            return 0;
        }
    }
    return n;
}

/* list = Auto and then the connectors named "HDMI-A-N", in their order; at most
 * max entries.  Returns how many. */
static inline int dout_build(KmsConn *list, int max, const KmsConn *conns, int n) {
    int count = 0;
    if (max < 1) {
        return 0;
    }
    memset(&list[count], 0, sizeof(list[count]));
    snprintf(list[count].name, sizeof(list[count].name), "auto");
    list[count++].connected = 1;
    for (int i = 0; i < n && count < max; i++) {
        if (dout_hdmi_number(conns[i].name) > 0) {
            list[count++] = conns[i];
        }
    }
    return count;
}

/* OUTPUT is offered when a KMS display is there and the card has more than one
 * HDMI connector: n counts Auto, so that is three entries. */
static inline bool dout_row_shown(bool kms, int n) {
    return kms && n > 2;
}

/* The entry a stored text names.  0 (Auto) for "auto", for NULL, and for a
 * connector the list lacks. */
static inline int dout_index(const KmsConn *list, int n, const char *stored) {
    if (!stored) {
        return 0;
    }
    for (int i = 1; i < n; i++) {
        if (strcmp(list[i].name, stored) == 0) {
            return i;
        }
    }
    return 0;
}

/* The text of entry i for the config key: "auto" or the connector name.  An
 * index outside the list is Auto. */
static inline void dout_value(const KmsConn *list, int n, int i, char *out, size_t cap) {
    if (i < 1 || i >= n) {
        snprintf(out, cap, "auto");
    } else {
        snprintf(out, cap, "%s", list[i].name);
    }
}

/* The row's text for entry i: "AUTO", "HDMI 2", and "HDMI 2 (NO DISPLAY)" for a
 * connector with nothing on it. */
static inline void dout_label(const KmsConn *list, int n, int i, char *out, size_t cap) {
    if (i < 1 || i >= n) {
        snprintf(out, cap, "AUTO");
    } else {
        snprintf(out, cap, list[i].connected ? "HDMI %d" : "HDMI %d (NO DISPLAY)",
                 dout_hdmi_number(list[i].name));
    }
}

/* True for the stored text "fill"; anything else, absent included, is fit. */
static inline bool dmode_fit_is_fill(const char *stored) {
    return stored && strcmp(stored, "fill") == 0;
}

static inline const char *dmode_fit_value(bool fill) {
    return fill ? "fill" : "fit";
}

#endif
