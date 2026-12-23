#!/bin/bash
# arca-prof.sh - profile a running unit from the PC: CPU sampling with call stacks, V3D busy time, memory growth.
#
# Usage:
#   arca-prof.sh <ip> install [--perf FILE]
#   arca-prof.sh <ip> cpu  TARGET [--secs N] [--freq HZ] [--graph none|fp|dwarf[:BYTES]] [--event auto|cycles|cpu-clock]
#   arca-prof.sh <ip> wine TARGET [same options] [--moddir DIR]   a process inside the Wine Cellar chroot
#   arca-prof.sh <ip> gpu  [--secs N] [--interval S] [--trace]
#   arca-prof.sh <ip> mem  TARGET [--secs N] [--interval S]
#   arca-prof.sh report <run dir>                  report of a run that is already on the PC
#   arca-prof.sh diff <run A> <run B>              what changed in CPU load between two cpu runs
#
#   TARGET   --pid P[,P]   --comm NAME (exact command name)   --name TEXT (part of the command line)
#            --system (cpu only: all processes and the kernel)
#   Common   --out DIR (run directory; default <runs>/<timestamp>-<mode>)   --top N (rows per table, default 25)
#            --keep (leave the unit-side scratch in place)
#
# <ip> is the unit address; the login is root, and $ARCA_SSH (default: ssh) carries any ssh options.
# Results land under $ARCA_PROF_RUNS (default: $HOME/arca-prof, outside the repository); the unit keeps
# /tmp/arca-prof/<tag> while a run is in flight and the cached perf at /home/root/data/arca-prof/perf.
# The perf binary comes from $ARCA_PERF_BIN, else $HOME/arca-prof-build/out/perf (build-perf.sh), else the same
# path inside WSL.
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RUNS="${ARCA_PROF_RUNS:-$HOME/arca-prof}"
UNIT_BASE=/tmp/arca-prof
UNIT_PERF=/home/root/data/arca-prof/perf
UNIT_SH=$UNIT_BASE/arca-prof-unit.sh

die() {
    echo "arca-prof: $*" >&2
    exit 1
}

usage() {
    sed -n '2,/^set -u/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//' >&2
    exit 2
}

# ssh to the unit; $ARCA_SSH is a command with options, so it is split on purpose.
rssh() {
    # shellcheck disable=SC2086
    ${ARCA_SSH:-ssh} -o ConnectTimeout=20 "root@$IP" "$@"
}

shq() {
    printf "'%s'" "${1//\'/\'\\\'\'}"
}

# --- Python on the PC: native when there is one, else the one in WSL (paths mapped to /mnt/<drive>) -----------------
PY_MODE=
to_wsl() {
    local p=$1
    case $p in
        [A-Za-z]:[/\\]*)
            p=${p//\\//}
            echo "/mnt/$(echo "${p:0:1}" | tr '[:upper:]' '[:lower:]')${p:2}"
            ;;
        /[a-zA-Z]/*) echo "/mnt/${p:1:1}${p:2}" ;;
        *) echo "$p" ;;
    esac
}

run_py() {
    local script=$1
    shift
    if [ -z "$PY_MODE" ]; then
        if python3 -c 'import sys' > /dev/null 2>&1; then
            PY_MODE=native
        elif command -v wsl.exe > /dev/null 2>&1 && MSYS_NO_PATHCONV=1 wsl.exe -e python3 -c 'import sys' > /dev/null 2>&1; then
            PY_MODE=wsl
        else
            die "no python3 (native or in WSL)"
        fi
    fi
    if [ "$PY_MODE" = native ]; then
        python3 -B "$HERE/$script" "$@"
        return
    fi
    local args=() a
    for a in "$@"; do
        args+=("$(to_wsl "$a")")
    done
    MSYS_NO_PATHCONV=1 wsl.exe -e python3 -B "$(to_wsl "$HERE/$script")" "${args[@]}"
}

# --- perf on the unit ---------------------------------------------------------------------------------------------------
local_perf() {
    local c
    for c in "${ARCA_PERF_BIN:-}" "$HOME/arca-prof-build/out/perf"; do
        if [ -n "$c" ] && [ -f "$c" ]; then
            echo "$c"
            return 0
        fi
    done
    if command -v wsl.exe > /dev/null 2>&1; then
        mkdir -p "$RUNS"
        if MSYS_NO_PATHCONV=1 wsl.exe -e bash -c "cat \"\$HOME/arca-prof-build/out/perf\"" > "$RUNS/perf-armhf" 2> /dev/null &&
            [ -s "$RUNS/perf-armhf" ]; then
            echo "$RUNS/perf-armhf"
            return 0
        fi
        rm -f "$RUNS/perf-armhf"
    fi
    return 1
}

ensure_perf() {
    local want have f
    f=$(local_perf) || f=
    if [ -z "$f" ]; then
        rssh "$UNIT_PERF --version" > /dev/null 2>&1 || die "no perf for the unit: run build-perf.sh (or set ARCA_PERF_BIN)"
        return 0
    fi
    want=$(md5sum < "$f" | cut -d' ' -f1)
    have=$(rssh "md5sum $UNIT_PERF 2> /dev/null" | cut -d' ' -f1)
    if [ "$want" != "$have" ]; then
        echo "arca-prof: installing perf on the unit ($UNIT_PERF)" >&2
        rssh "mkdir -p $(dirname "$UNIT_PERF") && cat > $UNIT_PERF.part && chmod 755 $UNIT_PERF.part && mv $UNIT_PERF.part $UNIT_PERF" < "$f" ||
            die "copy of perf failed"
        have=$(rssh "md5sum $UNIT_PERF" | cut -d' ' -f1)
        [ "$want" = "$have" ] || die "perf on the unit differs after the copy"
    fi
    rssh "$UNIT_PERF --version" || die "perf does not run on the unit"
}

push_unit() {
    rssh "mkdir -p $UNIT_BASE && cat > $UNIT_SH.part && chmod 755 $UNIT_SH.part && mv $UNIT_SH.part $UNIT_SH" \
        < "$HERE/arca-prof-unit.sh" || die "copy of arca-prof-unit.sh failed"
}

# --- one run ---------------------------------------------------------------------------------------------------------------
TAG=
cleanup() {
    if [ -n "$TAG" ] && [ "$KEEP" = 0 ]; then
        rssh "$UNIT_SH clean --tag $TAG" > /dev/null 2>&1
    fi
}

# unit_run <mode> <unit args...>: collect on the unit into $OUT.
unit_run() {
    local mode=$1
    shift
    if [ -z "$OUT" ]; then
        OUT="$RUNS/$(date +%Y%m%d-%H%M%S)-$mode"
    fi
    if [ -e "$OUT" ] && [ -n "$(ls -A "$OUT" 2> /dev/null)" ]; then
        die "$OUT is not empty"
    fi
    mkdir -p "$OUT" || die "cannot create $OUT"
    TAG="arca-$(date +%H%M%S)-$$"
    trap cleanup EXIT
    trap 'exit 130' INT TERM
    push_unit
    local cmd="$UNIT_SH $mode --tag $TAG" a
    for a in "$@"; do
        cmd="$cmd $(shq "$a")"
    done
    echo "arca-prof: $mode on $IP, run directory $OUT" >&2
    rssh "$cmd" || die "the unit run failed"
    rssh "cd $UNIT_BASE/$TAG && tar -cf - \$(ls | grep -v '^perf.data\$')" | tar -xf - -C "$OUT" || die "cannot fetch the run"
}

fetch_modules() {
    local root p paths=() cmd
    root=$(sed -n 's/^root=//p' "$OUT/meta.txt")
    while IFS= read -r p; do
        [ -z "$p" ] || paths+=("$p")
    done < <(run_py prof_cpu.py modules "$OUT" | tr -d '\r')
    [ "${#paths[@]}" -gt 0 ] || return 0
    cmd="tar -h -C $(shq "$root") -cf -"
    for p in "${paths[@]}"; do
        cmd="$cmd $(shq "${p#/}")"
    done
    mkdir -p "$OUT/mods"
    rssh "$cmd" 2> /dev/null | tar -xf - -C "$OUT/mods" 2> /dev/null
    echo "arca-prof: fetched $(find "$OUT/mods" -type f | wc -l) of ${#paths[@]} guest modules for symbols" >&2
}

report_cpu() {
    local md=()
    [ ! -d "$1/mods" ] || md=(--moddir "$1/mods")
    run_py prof_cpu.py report "$1" --top "$TOP" "${md[@]}"
}

report_run() {
    local d=$1
    if [ -f "$d/samples.txt" ]; then
        report_cpu "$d"
    elif [ -f "$d/gpu_stats.txt" ]; then
        run_py prof_gpu.py report "$d"
    elif [ -f "$d/mem.tsv" ]; then
        run_py prof_mem.py report "$d"
    else
        die "$d holds no cpu, gpu or mem run"
    fi
}

# --- command line ----------------------------------------------------------------------------------------------------------
[ "$#" -ge 1 ] || usage
case "$1" in
    -h | --help) usage ;;
    report)
        [ "$#" -ge 2 ] || usage
        TOP=25
        KEEP=1
        report_run "$2"
        exit $?
        ;;
    diff)
        [ "$#" -ge 3 ] || usage
        TOP=25
        shift
        A=$1
        B=$2
        shift 2
        if [ "${1:-}" = --top ]; then
            TOP=${2:?}
        fi
        for d in "$A" "$B"; do
            [ -f "$d/profile.json" ] || report_cpu "$d" > /dev/null || die "cannot read run $d"
        done
        run_py prof_cpu.py diff "$A" "$B" --top "$TOP"
        exit $?
        ;;
esac

IP=$1
MODE=${2:-}
[ "$#" -ge 2 ] || usage
shift 2
OUT=
TOP=25
KEEP=0
PERF_FILE=
UARGS=()
SECS_SET=0
INTERVAL_SET=0
while [ "$#" -gt 0 ]; do
    case "$1" in
        --pid | --comm | --name | --secs | --freq | --graph | --event | --interval)
            [ "$#" -ge 2 ] || die "$1 needs a value"
            case "$1" in
                --secs) SECS_SET=1 ;;
                --interval) INTERVAL_SET=1 ;;
            esac
            UARGS+=("$1" "$2")
            shift 2
            ;;
        --system | --trace)
            UARGS+=("$1")
            shift
            ;;
        --out)
            OUT=${2:?}
            shift 2
            ;;
        --top)
            TOP=${2:?}
            shift 2
            ;;
        --moddir)
            MODDIR=${2:?}
            shift 2
            ;;
        --perf)
            PERF_FILE=${2:?}
            shift 2
            ;;
        --keep)
            KEEP=1
            shift
            ;;
        *) die "unknown argument $1" ;;
    esac
done
case "$IP" in
    "" | *[!0-9A-Za-z.:-]*) die "bad address $IP" ;;
esac
[ -z "$PERF_FILE" ] || export ARCA_PERF_BIN=$PERF_FILE

case "$MODE" in
    install)
        ensure_perf
        ;;
    cpu | wine)
        ensure_perf > /dev/null
        unit_run cpu "${UARGS[@]}"
        if [ "$(sed -n 's/^samples=//p' "$OUT/meta.txt")" = 0 ]; then
            echo "arca-prof: no samples; record said: $(head -c 300 "$OUT/record.err" 2> /dev/null)" >&2
        fi
        if [ "$MODE" = wine ]; then
            if [ "$(sed -n 's/^root=//p' "$OUT/meta.txt")" = / ]; then
                echo "arca-prof: the target does not run in a chroot; guest symbols need the Wine Cellar process" >&2
            elif [ "$(sed -n 's/^perfmaps=//p' "$OUT/meta.txt")" = 0 ]; then
                echo "arca-prof: no perf map: start the program with BOX86_PERFMAP=1 in its environment to get guest function names" >&2
            fi
            if [ -n "${MODDIR:-}" ]; then
                mkdir -p "$OUT/mods" && cp -R "$MODDIR"/. "$OUT/mods"/
            else
                fetch_modules
            fi
        fi
        report_cpu "$OUT"
        ;;
    gpu)
        unit_run gpu "${UARGS[@]}"
        run_py prof_gpu.py report "$OUT"
        ;;
    mem)
        if [ "$SECS_SET" = 0 ]; then
            UARGS+=(--secs 60)
        fi
        if [ "$INTERVAL_SET" = 0 ]; then
            UARGS+=(--interval 2)
        fi
        unit_run mem "${UARGS[@]}"
        run_py prof_mem.py report "$OUT"
        ;;
    *) usage ;;
esac
