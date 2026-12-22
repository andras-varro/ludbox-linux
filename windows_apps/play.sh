#!/bin/sh
# play.sh - run one Windows program on the panel from a shell, outside the launcher: stop the unit's app,
# run a session (winsession run in the lab chroot), and when it ends start the unit's app again. setup.sh
# installs it as <lab>/play.sh. WINLAB names the lab directory (default /home/root/winlab). The program's
# output goes to session.log in the wine home.
# Usage: play.sh <directory under C:\> <program>.exe [<argument>...]
LAB="${WINLAB:-/home/root/winlab}"
if [ $# -lt 2 ]; then
    echo "usage: play.sh <directory under C:\\> <program>.exe [<argument>...]" >&2
    exit 2
fi

# Each argument single-quoted for the chroot's shell.
cmd="winsession run"
for a in "$@"; do
    cmd="$cmd '$(printf '%s' "$a" | sed "s/'/'\\\\''/g")'"
done

# A Control Panel job is running: refuse before the launcher is stopped and before the restore trap below.
"$LAB/run.sh" --job-busy || exit $?

restore() {
    "$LAB/run.sh" --xstop "winsession stop"
    "$LAB/run.sh" --cd eject
    /etc/init.d/arca-app start
}
trap restore EXIT
trap 'exit 130' INT TERM HUP

/etc/init.d/arca-app stop
"$LAB/run.sh" --cd drives
"$LAB/run.sh" --x "$cmd"
