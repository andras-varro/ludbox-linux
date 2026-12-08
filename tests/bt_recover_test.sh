#!/bin/bash
#
# bt_recover_test.sh — regression for device-files/bluetooth "recover-watch" (wedged-controller recovery)
#
# Host-only, no device, no root. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/bt_recover_test.sh"
#
# WHAT IT COVERS: the real init script's recover-watch, run one-shot on a file of fake kernel
# records ("pri,seq,usec,flags;text") instead of /dev/kmsg, against a fake sysfs tree (hci0 ->
# parent device -> driver dir with plain unbind/bind files), a fake /proc/uptime and stubbed
# power / log commands, all injected through BT_* variables.
#   A  two tx timeouts within 30 s while powered: unbind, then bind, of the parent's id (not
#      hci0), in that order, plus a log line carrying the kernel line; "Opcode ... -110" counts
#   B  no timeout records, C adapter off on purpose, D no hci0, F one record only, G two
#      records 40 s apart, H stale records (replayed ring buffer): nothing written
#   E  a second pair after the recovery is ignored (one recovery); a recovery inside the
#      rate-limit gap does not happen
# NOT COVERED: the blocking read of the real /dev/kmsg (measure idle CPU on a device), the real
# unbind making hci0 vanish and return, bluetoothctl.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BT="${BT_SCRIPT:-$SCRIPT_DIR/../device-files/bluetooth}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok() { if [ "$2" = 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); echo "FAIL  $1"; fi; }
D="$T/w/sys/bus/serial/drivers/hci_uart_bcm"

mk() { # fresh world in $T/w: $1 = with hci0 (1/0), $2 = exit status of the powered stub
    rm -rf "$T/w"; mkdir -p "$D" "$T/w/sys/devices/serial0-0" "$T/w/sys/class/bluetooth" "$T/w/run"
    : > "$D/unbind"; : > "$D/bind"
    ln -s ../../bus/serial/drivers/hci_uart_bcm "$T/w/sys/devices/serial0-0/driver"
    if [ "$1" = 1 ]; then
        mkdir -p "$T/w/sys/devices/hci0x"
        ln -s ../../devices/serial0-0 "$T/w/sys/devices/hci0x/device"
        ln -s ../../devices/hci0x "$T/w/sys/class/bluetooth/hci0"
    fi
    : > "$T/w/log"; echo "1000.00 900.00" > "$T/w/uptime"
    printf '#!/bin/sh\necho "$*" >> %s/w/log\n' "$T" > "$T/w/logger"
    printf '#!/bin/sh\nexit %s\n' "${2:-0}" > "$T/w/powered"
    printf '#!/bin/sh\nexit 0\n' > "$T/w/poweron"
    chmod +x "$T/w/logger" "$T/w/powered" "$T/w/poweron"
    : > "$T/w/kmsg"
}
rec() { # seconds of kernel time, then the text
    printf '3,1,%d,-;%s\n' $(( $1 * 1000000 )) "$2" >> "$T/w/kmsg"
}
TO="Bluetooth: hci0: command 0x041f tx timeout"
run() {
    BT_SYSFS="$T/w/sys" BT_RECOVER_STATE="$T/w/run" BT_LOGGER="$T/w/logger" BT_POWERED_CMD="$T/w/powered" \
    BT_POWERON_CMD="$T/w/poweron" BT_KMSG="$T/w/kmsg" BT_UPTIME="$T/w/uptime" BT_ONESHOT=1 \
    BT_SLEEP=true BT_WAIT_TRIES=1 BT_NOW="${1:-5000}" sh "$BT" recover-watch >/dev/null 2>&1
}
wrote() { [ -s "$D/$1" ]; }
nrec() { grep -c 'rebinding' "$T/w/log"; }

# A (+ E: a later pair is ignored; Opcode lines count)
mk 1; rec 990 "$TO"; rec 995 "Bluetooth: hci0: Opcode 0x0c03 failed: -110"; rec 996 "$TO"; rec 997 "$TO"; run
[ "$(cat "$D/unbind")" = serial0-0 ]; ok "A unbind id" $?
[ "$(cat "$D/bind")" = serial0-0 ]; ok "A bind id" $?
[ "$(stat -c %Y "$D/unbind")" -le "$(stat -c %Y "$D/bind")" ]; ok "A order" $?
grep -q 'serial0-0.*hci_uart_bcm.*tx timeout' "$T/w/log"; ok "A log line" $?
[ "$(nrec)" = 1 ]; ok "E one recovery only" $?
# E: rate limit
mk 1; echo 4950 > "$T/w/run/last"; rec 990 "$TO"; rec 991 "$TO"; run 5000
! wrote unbind; ok "E rate limit" $?
# B
mk 1; rec 990 "Bluetooth: hci0: something else"; run
! wrote unbind; ok "B healthy" $?
# C
mk 1 1; rec 990 "$TO"; rec 991 "$TO"; run
! wrote unbind; ok "C off on purpose" $?
# D
mk 0; rec 990 "$TO"; rec 991 "$TO"; run
! wrote unbind; ok "D no hci0" $?
# F
mk 1; rec 990 "$TO"; run
! wrote unbind; ok "F single timeout" $?
# G
mk 1; rec 940 "$TO"; rec 990 "$TO"; run
! wrote unbind; ok "G 50 s apart" $?
# H
mk 1; rec 10 "$TO"; rec 11 "$TO"; run
! wrote unbind; ok "H stale replay" $?

echo "bt_recover_test: $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ] && [ "$PASS" -ge 11 ]
