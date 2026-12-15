/* arca_btlst <BD_ADDR> -- give one Bluetooth link a 2 s supervision timeout, once.
 *
 * Run by device-files/bluetooth when BlueZ says an input (HID) device connected.  Finds the
 * ACL link of the address on hci0, reads its timeout and writes common/bt_lst.h's value
 * only if it differs.  Prints one line and exits: 0 when set or already right, 1 when the
 * address has no link, 2 on an error or a bad argument.  Why: common/bt_lst.h.
 */
#include <stdio.h>

#include "common/bt_lst.h"

int main(int argc, char **argv) {
    uint8_t a[6];
    if (argc != 2 || !bt_lst_parse_addr(argv[1], a)) {
        fprintf(stderr, "usage: arca_btlst AA:BB:CC:DD:EE:FF\n");
        return 2;
    }
    switch (bt_lst_apply(0, a)) {
    case BT_LST_SET:
        printf("supervision timeout set to %d slots\n", BT_LST_SLOTS);
        return 0;
    case BT_LST_SAME:
        printf("supervision timeout already %d slots\n", BT_LST_SLOTS);
        return 0;
    case BT_LST_NOLINK:
        printf("no ACL link for that address\n");
        return 1;
    default:
        printf("HCI error, supervision timeout not set\n");
        return 2;
    }
}
