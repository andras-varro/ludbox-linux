#!/bin/bash
# selftest.sh - checks the report side of arca-prof.sh against generated runs with known answers (no unit needed):
# cpu report and diff, gpu busy percentages including an idle control, mem trend verdicts including a steady control.
# Usage: profiling/selftest.sh        exit status 0 when every check holds
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
T="$(mktemp -d)" || exit 1
PROF="$HERE/arca-prof.sh"
FAILED=0

check() {
    local what=$1 text=$2 want=$3
    # Column widths follow the data, so runs of blanks are squeezed before the comparison.
    if printf '%s\n' "$text" | tr -s ' ' | grep -qF -- "$(printf '%s' "$want" | tr -s ' ')"; then
        echo "ok    $what"
    else
        echo "FAIL  $what: expected \"$want\"" >&2
        FAILED=1
    fi
}

# emit <count> <tid> <frame>...   frames leaf first as "symbol|path"
emit() {
    local n=$1 tid=$2 i f
    shift 2
    for ((i = 0; i < n; i++)); do
        printf 'selftest   100/%d [000] %d.%06d:          1\n' "$tid" 10 "$i"
        for f in "$@"; do
            printf '\t   %8x %s+0x4 (%s)\n' 4096 "${f%%|*}" "${f##*|}"
        done
        printf '\n'
    done
}

cpu_run() {
    local dir=$1 hot=$2 helper=$3
    mkdir -p "$dir"
    {
        emit "$hot" 100 'hot_loop|/opt/app' 'work|/opt/app' 'main|/opt/app'
        emit "$helper" 100 'helper|/opt/app' 'main|/opt/app'
    } > "$dir/samples.txt"
    printf 'tag=t\nevent=cycles\nfreq=100\ngraph=dwarf\nsecs=10\ntarget=100\nroot=/\ncpus=4\nclk_tck=100\nrecord_rc=0\n' > "$dir/meta.txt"
}

gpu_run() {
    local dir=$1 busy_ns=$2 i
    mkdir -p "$dir"
    : > "$dir/gpu_stats.txt"
    for i in 0 1 2; do
        {
            printf -- '-- %d\nqueue\ttimestamp\tjobs\truntime\n' "$i"
            printf 'bin\t%d\t0\t0\n' $((i * 1000000000))
            printf 'render\t%d\t%d\t%d\n' $((i * 1000000000)) $((i * 10)) $((i * busy_ns))
        } >> "$dir/gpu_stats.txt"
    done
    printf 'tag=t\nkernel=k\nsecs=2\ninterval=1\ntrace=0\n' > "$dir/meta.txt"
}

mem_run() {
    local dir=$1 step=$2 i
    mkdir -p "$dir"
    printf 't_cs\tpid\tvmrss_kb\tvmdata_kb\trssanon_kb\trssfile_kb\trssshmem_kb\tthreads\tfds\n' > "$dir/mem.tsv"
    for i in 0 1 2 3 4 5 6 7 8 9; do
        printf '%d\t7\t%d\t%d\t%d\t100\t0\t1\t3\n' $((i * 200)) $((5000 + i * step)) $((6000 + i * step)) $((4800 + i * step)) >> "$dir/mem.tsv"
    done
    echo '7 selftest' > "$dir/pids.txt"
    printf 'tag=t\nkernel=k\nsecs=18\ninterval=2\n' > "$dir/meta.txt"
}

mkdir -p "$T" || exit 1
cpu_run "$T/cpuA" 60 40
cpu_run "$T/cpuB" 20 80
out=$("$PROF" report "$T/cpuA" 2>&1)
check "cpu: top self is the hot function at 60 %" "$out" "60.0 60 app!hot_loop"
check "cpu: inclusive time of the caller is all samples" "$out" "100.0 100 app!main"
check "cpu: folded stack line" "$(cat "$T/cpuA/folded.txt")" "selftest;app!main;app!work;app!hot_loop 60"
out=$("$PROF" diff "$T/cpuA" "$T/cpuB" 2>&1)
check "cpu diff: hot function lost 4 points of one core" "$out" "-4.00 6.00 2.00 app!hot_loop"
check "cpu diff: helper gained 4 points" "$out" "+4.00 4.00 8.00 app!helper"

gpu_run "$T/gpuBusy" 500000000
gpu_run "$T/gpuIdle" 0
out=$("$PROF" report "$T/gpuBusy" 2>&1)
check "gpu: half-busy render queue reads 50 %" "$out" "RESULT: busiest queue render at 50.0 %"
out=$("$PROF" report "$T/gpuIdle" 2>&1)
check "gpu: idle control reads idle" "$out" "RESULT: v3d idle"

mem_run "$T/memGrow" 120
mem_run "$T/memSteady" 0
out=$("$PROF" report "$T/memGrow" 2>&1)
check "mem: growing process is flagged" "$out" "VERDICT GROWING"
out=$("$PROF" report "$T/memSteady" 2>&1)
check "mem: steady control is not flagged" "$out" "VERDICT STEADY"

rm -rf "${T:?}"
if [ "$FAILED" = 0 ]; then
    echo "selftest passed"
else
    echo "selftest FAILED" >&2
fi
exit "$FAILED"
