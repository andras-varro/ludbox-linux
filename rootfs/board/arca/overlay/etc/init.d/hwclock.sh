#!/bin/sh
# System clock from the RTC at start, RTC from the system clock at stop. The RTC holds UTC.
# rw20 only: the Raspberry Pi has no RTC.
# shellcheck source=/dev/null
. "${ARCA_BOARD_LIB:-/usr/lib/arca/arca-board.sh}"
arca_board_only rw20 hwclock || { [ $? -eq 1 ] && exit 0; exit 1; }
case "$1" in
    start)
        hwclock -s -u
        ;;
    stop)
        hwclock -w -u
        ;;
    restart|reload) ;;
    *) echo "Usage: $0 {start|stop|restart|reload}" >&2; exit 1 ;;
esac
exit 0
