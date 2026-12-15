/* Host regression for common/bt_lst.c: the address parse, the HCI packet it builds and
 * the Command Complete it reads back, and the link lookup by address.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -o build/bt_lst_test \
 *       tests/bt_lst_test.c common/bt_lst.c && ./build/bt_lst_test
 *
 * NOT COVERED: bt_lst_apply() itself (raw HCI socket and the controller): a device check.
 */
#include <stdio.h>
#include <string.h>

#include "common/bt_lst.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

int main(void) {
    char a[18];
    uint8_t cmd[8], b[6];
    const uint8_t pad[6] = { 0x01, 0x00, 0x00, 0xD8, 0x17, 0xE4 };      /* E4:17:D8:00:00:01 */
    const uint8_t hs[6] = { 0x02, 0x00, 0x00, 0x58, 0x7A, 0x90 };       /* 90:7A:58:00:00:02 */

    bt_lst_fmt_addr(pad, a);
    CHECK(strcmp(a, "E4:17:D8:00:00:01") == 0);

    CHECK(bt_lst_parse_addr("E4:17:D8:00:00:01", b) && memcmp(b, pad, 6) == 0);
    CHECK(bt_lst_parse_addr("e4:17:d8:00:00:01", b) && memcmp(b, pad, 6) == 0);   /* lower case */
    CHECK(!bt_lst_parse_addr("E4:17:D8:00:00", b));                    /* short */
    CHECK(!bt_lst_parse_addr("E4:17:D8:00:00:01:", b));                /* long */
    CHECK(!bt_lst_parse_addr("E4-17-D8-00-00-01", b));                 /* separator */
    CHECK(!bt_lst_parse_addr("E4:17:D8:00:00:0G", b));                 /* not hex */
    CHECK(!bt_lst_parse_addr("", b) && !bt_lst_parse_addr(NULL, b));

    /* write: 01 37 0C 04 handle(2) slots(2) */
    CHECK(bt_lst_cmd(cmd, 12, BT_LST_SLOTS) == 8);
    CHECK(cmd[0] == 1 && cmd[1] == 0x37 && cmd[2] == 0x0C && cmd[3] == 4);
    CHECK(cmd[4] == 12 && cmd[5] == 0 && cmd[6] == 0x80 && cmd[7] == 0x0C);   /* 3200 = 0x0C80 */
    CHECK(bt_lst_cmd(cmd, 0x0123, 0) == 6);
    CHECK(cmd[1] == 0x36 && cmd[2] == 0x0C && cmd[3] == 2 && cmd[4] == 0x23 && cmd[5] == 0x01);

    uint8_t st = 9;
    uint16_t h = 0, to = 0;
    const uint8_t rd[] = { 4, 0x0E, 8, 1, 0x36, 0x0C, 0, 12, 0, 0x00, 0x7D };  /* 32000 */
    CHECK(bt_lst_parse_complete(rd, sizeof rd, false, &st, &h, &to));
    CHECK(st == 0 && h == 12 && to == 32000);
    CHECK(!bt_lst_parse_complete(rd, sizeof rd, true, &st, &h, &to));          /* other opcode */
    CHECK(!bt_lst_parse_complete(rd, 9, false, &st, &h, &to));                 /* truncated */
    const uint8_t wr[] = { 4, 0x0E, 6, 1, 0x37, 0x0C, 0x12, 12, 0 };
    CHECK(bt_lst_parse_complete(wr, sizeof wr, true, &st, &h, &to) && st == 0x12 && h == 12);

    BtLstLink links[2];
    memset(links, 0, sizeof links);
    links[0].handle = 11; memcpy(links[0].bdaddr, hs, 6);
    links[1].handle = 12; memcpy(links[1].bdaddr, pad, 6);
    CHECK(bt_lst_find(links, 2, pad) == 1);
    CHECK(bt_lst_find(links, 2, hs) == 0);
    CHECK(bt_lst_find(links, 1, pad) == -1);                  /* the audio link only */
    CHECK(bt_lst_find(links, 0, pad) == -1);

    printf("bt_lst_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
