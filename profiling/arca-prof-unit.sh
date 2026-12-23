#!/bin/sh
# arca-prof-unit.sh - the unit half of arca-prof.sh. BusyBox sh; it collects raw data and leaves every calculation to
# the PC. Scratch is /tmp/arca-prof/<tag> (a target in a chroot also gets <root>/tmp/arca-prof/<tag>, where its own
# perf runs so paths and perf maps resolve as the process sees them); `clean` removes both.
# The only lasting file is the perf binary the front end puts at $ARCA_PROF_PERF.
#
# Usage: arca-prof-unit.sh cpu   --tag T (--pid P[,P] | --comm NAME | --name TEXT | --system) [--secs N] [--freq HZ]
#                                [--graph none|fp|dwarf[:BYTES]] [--event auto|cycles|cpu-clock]
#        arca-prof-unit.sh gpu   --tag T [--secs N] [--interval S] [--trace]
#        arca-prof-unit.sh mem   --tag T (--pid P[,P] | --comm NAME | --name TEXT) [--secs N] [--interval S]
#        arca-prof-unit.sh clean --tag T
# --comm matches /proc/<pid>/comm exactly, --name is a substring of the command line.
BASE=/tmp/arca-prof
PERF=${ARCA_PROF_PERF:-/home/root/data/arca-prof/perf}
TR=/sys/kernel/tracing
# The card number of the v3d device depends on whether the display driver registers first.
# shellcheck disable=SC2012  # one fixed glob pattern, names are plain
GPU_STATS=$(ls /sys/class/drm/card*/device/gpu_stats 2> /dev/null | head -1)

die() {
    echo "arca-prof-unit: $*" >&2
    exit 1
}

TAG=
PIDS=
COMMS=
NAMES=
SYSTEM=0
SECS=10
FREQ=99
GRAPH=none
EVENT=auto
INTERVAL=1
TRACE=0

sub=${1:-}
[ -n "$sub" ] || die "no subcommand"
shift
while [ "$#" -gt 0 ]; do
    case "$1" in
        --tag) TAG=${2:?}; shift 2 ;;
        --pid) PIDS=${2:?}; shift 2 ;;
        --comm) COMMS="$COMMS ${2:?}"; shift 2 ;;
        --name) NAMES="$NAMES|${2:?}"; shift 2 ;;
        --system) SYSTEM=1; shift ;;
        --secs) SECS=${2:?}; shift 2 ;;
        --freq) FREQ=${2:?}; shift 2 ;;
        --graph) GRAPH=${2:?}; shift 2 ;;
        --event) EVENT=${2:?}; shift 2 ;;
        --interval) INTERVAL=${2:?}; shift 2 ;;
        --trace) TRACE=1; shift ;;
        *) die "unknown argument $1" ;;
    esac
done
case "$TAG" in
    "" | *[!A-Za-z0-9._-]*) die "--tag must be [A-Za-z0-9._-]+" ;;
esac
case "$SECS$FREQ" in *[!0-9]*) die "--secs and --freq are whole numbers" ;; esac
D=$BASE/$TAG

# resolve_pids: the pids named by --pid, --comm and --name, without this script and its callers.
resolve_pids() {
    rp_out=$PIDS
    for rp_p in /proc/[0-9]*; do
        rp_pid=${rp_p#/proc/}
        [ "$rp_pid" != "$$" ] || continue
        rp_hit=0
        for rp_c in $COMMS; do
            [ "$(cat "$rp_p/comm" 2> /dev/null)" = "$rp_c" ] && rp_hit=1
        done
        if [ -n "$NAMES" ]; then
            rp_cl=$(tr '\0' ' ' < "$rp_p/cmdline" 2> /dev/null)
            case "$rp_cl" in *arca-prof-unit*) rp_cl= ;; esac
            rp_old=$IFS
            IFS='|'
            for rp_n in $NAMES; do
                [ -n "$rp_n" ] || continue
                case "$rp_cl" in *"$rp_n"*) rp_hit=1 ;; esac
            done
            IFS=$rp_old
        fi
        [ "$rp_hit" = 1 ] && rp_out="${rp_out:+$rp_out,}$rp_pid"
    done
    echo "$rp_out"
}

# thread_snapshot <pid>...: "<pid> <tid> <utime> <stime> <comm>" per thread, in clock ticks.
thread_snapshot() {
    for ts_pid in "$@"; do
        for ts_t in /proc/"$ts_pid"/task/*; do
            [ -r "$ts_t/stat" ] || continue
            ts_tid=${ts_t##*/}
            # The command name may hold spaces and parentheses, so the numbers are read after the last ")".
            echo "$ts_pid $ts_tid $(sed 's/.*) //' "$ts_t/stat" | cut -d' ' -f12,13) $(tr -c '[:alnum:]_.-\n' '_' < "$ts_t/comm")"
        done
    done
}

# set_now: NOW = seconds since boot in hundredths (the resolution of /proc/uptime).
set_now() {
    read -r sn_u _ < /proc/uptime
    NOW=${sn_u%.*}${sn_u#*.}
}

sys_state() {
    ss_f=/sys/devices/system/cpu/cpu0/cpufreq
    echo "$1 cpu_khz=$(cat $ss_f/scaling_cur_freq 2> /dev/null) governor=$(cat $ss_f/scaling_governor 2> /dev/null)" \
        "temp_mc=$(cat /sys/class/thermal/thermal_zone0/temp 2> /dev/null) load=$(cut -d' ' -f1-3 /proc/loadavg)"
}

cmd_cpu() {
    [ -x "$PERF" ] || die "no perf at $PERF (arca-prof.sh <ip> install)"
    if [ "$SYSTEM" = 1 ]; then
        pids=
    else
        pids=$(resolve_pids)
        [ -n "$pids" ] || die "no process matches"
    fi
    rm -rf "${D:?}"
    mkdir -p "$D"
    root=/
    if [ -n "$pids" ]; then
        root=$(readlink "/proc/${pids%%,*}/root" 2> /dev/null) || die "pid ${pids%%,*} is gone"
    fi
    run=
    out=$D
    if [ "$root" != / ]; then
        [ -d "$root/tmp" ] || die "$root/tmp is not there (is the chroot mounted?)"
        mkdir -p "$root$BASE/$TAG"
        cmp -s "$PERF" "$root$BASE/perf" 2> /dev/null || cp "$PERF" "$root$BASE/perf"
        chmod 755 "$root$BASE/perf"
        run="chroot $root"
        out=$root$BASE/$TAG
        pperf=$BASE/perf
    else
        pperf=$PERF
    fi

    event=$EVENT
    if [ "$event" = auto ]; then
        # Without a cpu PMU perf swaps cycles for cpu-clock on its own, so the event list of a probe run says which.
        $run "$pperf" record -q -e cycles -o "$BASE/$TAG/probe.data" -- true > /dev/null 2>&1
        case "$($run "$pperf" evlist -i "$BASE/$TAG/probe.data" 2> /dev/null)" in
            cycles*) event=cycles ;;
            *) event=cpu-clock ;;
        esac
        rm -f "$out/probe.data"
    fi
    gflag=
    case "$GRAPH" in
        none) ;;
        fp) gflag="--call-graph fp" ;;
        dwarf) gflag="--call-graph dwarf,8192" ;;
        dwarf:*) gflag="--call-graph dwarf,${GRAPH#dwarf:}" ;;
        *) die "bad --graph $GRAPH" ;;
    esac
    plist=$(echo "$pids" | tr ',' ' ')
    if [ -n "$pids" ]; then
        target="-p $pids"
    else
        target="-a"
    fi
    # shellcheck disable=SC2086  # pids is a comma list without blanks; $target, $gflag are option strings
    {
        sys_state before > "$D/sys.txt"
        head -1 /proc/stat > "$D/stat.0"
        thread_snapshot $plist > "$D/threads.0"
        for p in $plist; do
            cat "/proc/$p/maps" > "$D/maps.$p" 2> /dev/null
        done
        $run "$pperf" record -q -F "$FREQ" -e "$event" --sample-cpu $gflag $target -o "$BASE/$TAG/perf.data" -- sleep "$SECS" \
            > "$D/record.out" 2> "$D/record.err"
        echo $? > "$D/record.rc"
        sys_state after >> "$D/sys.txt"
        head -1 /proc/stat > "$D/stat.1"
        thread_snapshot $plist > "$D/threads.1"
    }
    # Every process that has samples, with its maps (the emulator's guest modules) and its perf map.
    $run "$pperf" script -i "$BASE/$TAG/perf.data" --no-inline -F comm,pid,tid,cpu,time,period,ip,sym,symoff,dso \
        > "$D/samples.txt" 2> "$D/script.err"
    seen=$(awk 'NF >= 2 && $0 !~ /^[ \t]/ {for (i = 1; i <= NF; i++) if ($i ~ /^[0-9]+\/[0-9]+$/) {split($i, a, "/"); print a[1]; break}}' \
        "$D/samples.txt" | sort -u | head -64)
    nmaps=0
    for p in $seen; do
        [ -r "/proc/$p/maps" ] || continue
        cat "/proc/$p/maps" >> "$D/maps.$p" 2> /dev/null
        if [ -f "/proc/$p/root/tmp/perf-$p.map" ]; then
            cp "/proc/$p/root/tmp/perf-$p.map" "$D/perfmap.$p"
            nmaps=$((nmaps + 1))
        fi
    done
    {
        echo "tag=$TAG"
        echo "date=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "kernel=$(uname -r)"
        echo "perf=$($run "$pperf" --version 2> /dev/null)"
        echo "event=$($run "$pperf" evlist -i "$BASE/$TAG/perf.data" 2> /dev/null | head -1)"
        echo "freq=$FREQ"
        echo "graph=$GRAPH"
        echo "secs=$SECS"
        echo "target=${pids:-system}"
        echo "root=$root"
        echo "perfmaps=$nmaps"
        echo "cpus=$(nproc)"
        echo "clk_tck=$(getconf CLK_TCK 2> /dev/null || echo 100)"
        echo "record_rc=$(cat "$D/record.rc")"
        echo "samples=$(grep -c '^[^[:space:]]' "$D/samples.txt")"
        echo "perf_data_bytes=$(wc -c < "$out/perf.data" 2> /dev/null)"
    } > "$D/meta.txt"
    [ "$root" = / ] || echo "chroot_dir=$out" >> "$D/meta.txt"
    echo "done $D"
}

tr_restore() {
    if [ -n "${TR_PID:-}" ]; then
        kill "$TR_PID" 2> /dev/null
        wait "$TR_PID" 2> /dev/null
        TR_PID=
    fi
    if [ -n "${TR_INST:-}" ] && [ -d "$TR_INST" ]; then
        echo 0 > "$TR_INST/events/v3d/enable"
        rmdir "$TR_INST"
        TR_INST=
    fi
    if [ "${TR_MOUNTED:-0}" = 1 ]; then
        umount $TR
        TR_MOUNTED=0
    fi
}

# The trace runs in an instance of its own (own buffer, clock and event switches), so the global tracing state of
# the unit is never touched; the instance is removed again, and tracefs unmounted when it was mounted here.
tr_begin() {
    TR_MOUNTED=0
    TR_INST=
    grep -q " $TR tracefs " /proc/mounts || { mount -t tracefs nodev $TR || die "cannot mount tracefs"; TR_MOUNTED=1; }
    trap 'tr_restore' EXIT INT TERM
    [ -d $TR/events/v3d ] || die "no v3d trace events in this kernel"
    TR_INST=$TR/instances/arca-prof-$TAG
    mkdir "$TR_INST" || die "cannot create the trace instance $TR_INST"
    # The monotonic clock is the one gpu_stats stamps with, and it is comparable across cpus.
    echo mono > "$TR_INST/trace_clock"
    cat "$TR_INST/trace_pipe" > "$D/trace.txt" &
    TR_PID=$!
    echo 1 > "$TR_INST/events/v3d/enable"
    echo 1 > "$TR_INST/tracing_on"
}

# fd_list: "pid fd" of every descriptor that points at a DRM node and belongs to the v3d driver (slow: walks /proc).
fd_list() {
    # shellcheck disable=SC2012  # the long listing format is what the awk below reads
    ls -l /proc/[0-9]*/fd 2> /dev/null | awk '
        /^\/proc\/[0-9]+\/fd:/ {p = $0; sub(/^\/proc\//, "", p); sub(/\/.*/, "", p)}
        / -> .*\/dev\/dri\// {print p, $(NF - 2)}' | while read -r fl_p fl_fd; do
        grep -q '^drm-driver:[[:space:]]*v3d' "/proc/$fl_p/fdinfo/$fl_fd" 2> /dev/null && echo "$fl_p $fl_fd"
    done
}

# fd_read: the fdinfo of the "pid fd" pairs on stdin (fast, so a before and an after read bracket the window tightly).
fd_read() {
    while read -r fr_p fr_fd; do
        [ -r "/proc/$fr_p/fdinfo/$fr_fd" ] || continue
        echo "== pid $fr_p $(cat "/proc/$fr_p/comm" 2> /dev/null) fd $fr_fd"
        grep '^drm-' "/proc/$fr_p/fdinfo/$fr_fd"
    done
}

cmd_gpu() {
    [ -r "$GPU_STATS" ] || die "no v3d gpu_stats under /sys/class/drm (the v3d driver is not bound)"
    rm -rf "${D:?}"
    mkdir -p "$D"
    sys_state before > "$D/sys.txt"
    fds=$(fd_list)
    [ "$TRACE" = 0 ] || tr_begin
    echo "$fds" | fd_read > "$D/fdinfo.0" 2> /dev/null
    : > "$D/gpu_stats.txt"
    set_now
    t0=$NOW
    n=0
    while :; do
        echo "-- $n" >> "$D/gpu_stats.txt"
        cat "$GPU_STATS" >> "$D/gpu_stats.txt"
        set_now
        [ $((NOW - t0)) -lt $((SECS * 100)) ] || break
        n=$((n + 1))
        sleep "$INTERVAL"
    done
    echo "$fds" | fd_read > "$D/fdinfo.1" 2> /dev/null
    # Clients opened during the window count from zero.
    fd_list | while read -r nw_p nw_fd; do
        echo "$fds" | grep -qx "$nw_p $nw_fd" || echo "$nw_p $nw_fd"
    done | fd_read >> "$D/fdinfo.1" 2> /dev/null
    if [ "$TRACE" = 1 ]; then
        sleep 0.3
        tr_restore
        trap - EXIT INT TERM
    fi
    sys_state after >> "$D/sys.txt"
    {
        echo "tag=$TAG"
        echo "date=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "kernel=$(uname -r)"
        echo "secs=$SECS"
        echo "interval=$INTERVAL"
        echo "trace=$TRACE"
    } > "$D/meta.txt"
    echo "done $D"
}

# fd_kinds <pid>: open descriptors by kind (socket, pipe, anon_inode:<name>, /dev/..., file).
fd_kinds() {
    # shellcheck disable=SC2012  # the long listing format is what the awk below reads
    ls -l "/proc/$1/fd" 2> /dev/null | awk '/->/ {
        t = $0; sub(/.* -> /, "", t)
        if (t ~ /^socket:/) { k = "socket" } else if (t ~ /^pipe:/) { k = "pipe" } else if (t ~ /^anon_inode:/) { k = t }
        else if (t ~ /^\/dev\//) { k = t } else { k = "file" }
        n[k]++
    } END { for (k in n) printf "%d %s\n", n[k], k }' | sort -rn
}

mem_row() {
    mr_s=/proc/$1/status
    [ -r "$mr_s" ] || return 1
    mr_t=$(cut -d' ' -f1 /proc/uptime | tr -d '.')
    # shellcheck disable=SC2012  # counting entries of /proc/<pid>/fd
    mr_f=$(ls "/proc/$1/fd" 2> /dev/null | wc -l)
    awk -v t="$mr_t" -v p="$1" -v f="$mr_f" '
        $1 == "VmRSS:" {rss = $2} $1 == "VmData:" {data = $2} $1 == "RssAnon:" {anon = $2}
        $1 == "RssFile:" {file = $2} $1 == "RssShmem:" {shm = $2} $1 == "Threads:" {th = $2}
        END {printf "%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", t, p, rss, data, anon, file, shm, th, f}' "$mr_s"
}

cmd_mem() {
    pids=$(resolve_pids)
    [ -n "$pids" ] || die "no process matches"
    plist=$(echo "$pids" | tr ',' ' ')
    rm -rf "${D:?}"
    mkdir -p "$D"
    printf 't_cs\tpid\tvmrss_kb\tvmdata_kb\trssanon_kb\trssfile_kb\trssshmem_kb\tthreads\tfds\n' > "$D/mem.tsv"
    for p in $plist; do
        fd_kinds "$p" > "$D/fdkinds.$p.0"
        echo "$p $(tr '\0' ' ' < "/proc/$p/cmdline" | cut -c1-120)" >> "$D/pids.txt"
    done
    set_now
    t0=$NOW
    while :; do
        for p in $plist; do
            mem_row "$p" >> "$D/mem.tsv" || echo "gone $p" >> "$D/events.txt"
        done
        set_now
        [ $((NOW - t0)) -lt $((SECS * 100)) ] || break
        sleep "$INTERVAL"
    done
    for p in $plist; do
        fd_kinds "$p" > "$D/fdkinds.$p.1"
    done
    {
        echo "tag=$TAG"
        echo "date=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "kernel=$(uname -r)"
        echo "secs=$SECS"
        echo "interval=$INTERVAL"
    } > "$D/meta.txt"
    echo "done $D"
}

cmd_clean() {
    cc_root=
    [ ! -f "$D/meta.txt" ] || cc_root=$(sed -n 's/^chroot_dir=//p' "$D/meta.txt")
    case "$cc_root" in
        */tmp/arca-prof/"$TAG")
            rm -rf "$cc_root"
            rm -f "${cc_root%/*}/perf"
            ;;
    esac
    rm -rf "${D:?}"
}

case "$sub" in
    cpu) cmd_cpu ;;
    gpu) cmd_gpu ;;
    mem) cmd_mem ;;
    clean) cmd_clean ;;
    *) die "unknown subcommand $sub" ;;
esac
