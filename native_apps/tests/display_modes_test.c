/* Host test for control_panel/display_modes.h.  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/display_modes_test tests/display_modes_test.c common/kms_probe.c && /tmp/display_modes_test
 *
 *   A  value list   B  stored text to entry   C  entry to stored text   D  stepping   E  picture
 *   F  output list   G  output entry and stored text   H  output labels   I  output row shown
 */
#include "control_panel/display_modes.h"
#include <stdio.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
    KmsSize list[DMODE_MAX];
    char o[32];
    const KmsSize modes[] = { { 1920, 1080 }, { 1280, 720 }, { 1024, 768 }, { 640, 480 } };

    /* A */
    CHECK(dmode_build(list, DMODE_MAX, NULL, 0) == 1 && list[0].w == 0 && list[0].h == 0);
    int n = dmode_build(list, DMODE_MAX, modes, 4);
    CHECK(n == 5 && list[0].w == 0 && list[1].w == 1920 && list[1].h == 1080);
    CHECK(list[2].w == 1280 && list[3].w == 1024 && list[4].w == 640 && list[4].h == 480);   /* the display's order */
    CHECK(dmode_build(list, 3, modes, 4) == 3 && list[0].w == 0 && list[2].w == 1280 && list[2].h == 720);   /* cut at max, Auto kept */
    CHECK(dmode_build(list, 1, modes, 4) == 1 && list[0].w == 0);
    CHECK(dmode_build(list, 0, modes, 4) == 0);
    {
        KmsSize many[KMS_MODES_MAX + 5];
        for (int i = 0; i < KMS_MODES_MAX + 5; i++) {
            many[i] = (KmsSize){ 100 + i, 100 };
        }
        CHECK(dmode_build(list, DMODE_MAX, many, KMS_MODES_MAX + 5) == DMODE_MAX);
    }

    /* B */
    n = dmode_build(list, DMODE_MAX, modes, 4);
    CHECK(dmode_index(list, n, "auto") == 0);
    CHECK(dmode_index(list, n, "1920x1080") == 1 && dmode_index(list, n, "1280x720") == 2);
    CHECK(dmode_index(list, n, "640x480") == 4);
    CHECK(dmode_index(list, n, "800x600") == 0);                              /* a mode the display lacks shows as Auto */
    CHECK(dmode_index(list, n, "") == 0 && dmode_index(list, n, "1280") == 0 && dmode_index(list, n, "x720") == 0);
    CHECK(dmode_index(list, n, "garbage") == 0 && dmode_index(list, n, NULL) == 0);
    CHECK(dmode_index(list, 1, "1920x1080") == 0);                            /* a list of Auto alone */

    /* C */
    dmode_value(list, n, 0, o, sizeof o);
    CHECK(!strcmp(o, "auto"));
    dmode_value(list, n, 1, o, sizeof o);
    CHECK(!strcmp(o, "1920x1080"));
    dmode_value(list, n, 4, o, sizeof o);
    CHECK(!strcmp(o, "640x480"));
    dmode_value(list, n, -1, o, sizeof o);
    CHECK(!strcmp(o, "auto"));
    dmode_value(list, n, n, o, sizeof o);
    CHECK(!strcmp(o, "auto"));
    for (int i = 0; i < n; i++) {
        dmode_value(list, n, i, o, sizeof o);
        CHECK(dmode_index(list, n, o) == i);                                  /* what is stored is what is read back */
    }

    /* D */
    CHECK(dmode_next(0, 5) == 1 && dmode_next(3, 5) == 4 && dmode_next(4, 5) == 0);
    CHECK(dmode_next(0, 1) == 0 && dmode_next(0, 0) == 0);

    /* E */
    CHECK(dmode_fit_is_fill("fill") && !dmode_fit_is_fill("fit"));
    CHECK(!dmode_fit_is_fill("") && !dmode_fit_is_fill(NULL) && !dmode_fit_is_fill("FILL") && !dmode_fit_is_fill("fil"));
    CHECK(!strcmp(dmode_fit_value(true), "fill") && !strcmp(dmode_fit_value(false), "fit"));
    CHECK(dmode_fit_is_fill(dmode_fit_value(true)) && !dmode_fit_is_fill(dmode_fit_value(false)));

    /* F */
    KmsConn ol[DOUT_MAX];
    const KmsConn two[] = { { "HDMI-A-1", 1 }, { "HDMI-A-2", 0 } };
    n = dout_build(ol, DOUT_MAX, two, 2);
    CHECK(n == 3 && !strcmp(ol[0].name, "auto") && ol[0].connected == 1);
    CHECK(!strcmp(ol[1].name, "HDMI-A-1") && ol[1].connected == 1 && !strcmp(ol[2].name, "HDMI-A-2") && ol[2].connected == 0);
    CHECK(dout_build(ol, DOUT_MAX, NULL, 0) == 1 && !strcmp(ol[0].name, "auto"));
    {
        const KmsConn mixed[] = { { "DSI-1", 1 }, { "HDMI-A-2", 1 }, { "Composite-1", 0 }, { "HDMI-A-", 1 }, { "HDMI-A-x", 1 },
                                  { "HDMI-A-01", 1 }, { "HDMI-A-1x", 1 }, { "HDMI-B-1", 1 }, { "", 1 }, { "HDMI-A-1", 0 } };
        n = dout_build(ol, DOUT_MAX, mixed, 10);
        CHECK(n == 3 && !strcmp(ol[1].name, "HDMI-A-2") && ol[1].connected == 1 && !strcmp(ol[2].name, "HDMI-A-1") && ol[2].connected == 0);   /* only HDMI-A-N, in card order */
    }
    CHECK(dout_build(ol, 2, two, 2) == 2 && !strcmp(ol[1].name, "HDMI-A-1"));                                            /* cut at max, Auto kept */
    CHECK(dout_build(ol, 1, two, 2) == 1 && !strcmp(ol[0].name, "auto"));
    CHECK(dout_build(ol, 0, two, 2) == 0);
    {
        KmsConn many[DOUT_RAW_MAX + 4];
        for (int i = 0; i < DOUT_RAW_MAX + 4; i++) {
            memset(&many[i], 0, sizeof many[i]);
            snprintf(many[i].name, sizeof many[i].name, "HDMI-A-%d", i + 1);
            many[i].connected = 1;
        }
        CHECK(dout_build(ol, DOUT_MAX, many, DOUT_RAW_MAX + 4) == DOUT_MAX);
    }
    CHECK(dout_hdmi_number("HDMI-A-1") == 1 && dout_hdmi_number("HDMI-A-12") == 12 && dout_hdmi_number("HDMI-A-99") == 99);
    CHECK(dout_hdmi_number("HDMI-A-100") == 0 && dout_hdmi_number("HDMI-A-0") == 0 && dout_hdmi_number("HDMI-A-") == 0);
    CHECK(dout_hdmi_number("DSI-1") == 0 && dout_hdmi_number("auto") == 0 && dout_hdmi_number(NULL) == 0);

    /* G */
    n = dout_build(ol, DOUT_MAX, two, 2);
    CHECK(dout_index(ol, n, "auto") == 0 && dout_index(ol, n, "HDMI-A-1") == 1 && dout_index(ol, n, "HDMI-A-2") == 2);
    CHECK(dout_index(ol, n, "HDMI-A-3") == 0 && dout_index(ol, n, "") == 0 && dout_index(ol, n, "hdmi-a-1") == 0 && dout_index(ol, n, NULL) == 0);
    CHECK(dout_index(ol, 1, "HDMI-A-1") == 0);                                 /* a list of Auto alone */
    for (int i = 0; i < n; i++) {
        dout_value(ol, n, i, o, sizeof o);
        CHECK(dout_index(ol, n, o) == i);                                      /* what is stored is what is read back */
    }
    dout_value(ol, n, 0, o, sizeof o);
    CHECK(!strcmp(o, "auto"));
    dout_value(ol, n, 2, o, sizeof o);
    CHECK(!strcmp(o, "HDMI-A-2"));
    dout_value(ol, n, -1, o, sizeof o);
    CHECK(!strcmp(o, "auto"));
    dout_value(ol, n, n, o, sizeof o);
    CHECK(!strcmp(o, "auto"));

    /* H */
    dout_label(ol, n, 0, o, sizeof o);
    CHECK(!strcmp(o, "AUTO"));
    dout_label(ol, n, 1, o, sizeof o);
    CHECK(!strcmp(o, "HDMI 1"));                                               /* HDMI-A-1, connected */
    dout_label(ol, n, 2, o, sizeof o);
    CHECK(!strcmp(o, "HDMI 2 (NO DISPLAY)"));                                  /* HDMI-A-2, nothing on it */
    dout_label(ol, n, -1, o, sizeof o);
    CHECK(!strcmp(o, "AUTO"));
    dout_label(ol, n, n, o, sizeof o);
    CHECK(!strcmp(o, "AUTO"));
    ol[2].connected = 1;
    dout_label(ol, n, 2, o, sizeof o);
    CHECK(!strcmp(o, "HDMI 2"));

    /* I */
    CHECK(dout_row_shown(true, 3) && dout_row_shown(true, 5));
    CHECK(!dout_row_shown(true, 2) && !dout_row_shown(true, 1) && !dout_row_shown(true, 0));   /* one HDMI connector, or none */
    CHECK(!dout_row_shown(false, 3) && !dout_row_shown(false, 2) && !dout_row_shown(false, 0)); /* no KMS display */

    printf("display_modes_test: %d of %d check(s) failed\n", fails, total);
    return fails != 0;
}
