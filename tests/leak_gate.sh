#!/bin/bash
#
# leak_gate.sh — refuse a release artifact that carries the build host.
#
#   ./tests/leak_gate.sh [--deny FILE] [--allow FILE] <artifact>...   # the real scan
#   ./tests/leak_gate.sh --check [--deny FILE]                        # can it judge? (release.sh preflight)
#   ./tests/leak_gate.sh --self-test                                  # the controls; needs no artifact
#
# Run it in WSL:  wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/leak_gate.sh --self-test"
#
# Exit codes:  0 clean   1 leak found   2 could not judge (missing deny file, missing tool,
#              empty or absent input).  2 is never a pass: release.sh refuses on it too.
#
# ── What it scans ───────────────────────────────────────────────────────────
# An artifact is a directory (every file under it, plus the file NAMES), a plain file, or a
# .tar/.gz/.xz/.bz2/.zst stream (or any combination: .tar.gz, .img.xz).  The format is read
# from the magic bytes, not the extension; a stream is decompressed and read once through
# `grep -a`, so a tar's headers (entry names, owner names) are scanned along with its bodies.
# NOT seen: a compressed member INSIDE a tar, and an ext4 image's compressed blocks.  One pass
# collects every match into a scratch file; the per-pattern counts come from that short list.
#
# ── What it looks for ───────────────────────────────────────────────────────
# Structural patterns, in this file (they name no person and no machine):
#   HOME_PATH   /home/<anything but a device home or a pax header name>  (device homes: /home/root and every home in
#               rootfs/board/arca/users.table; a build host account with one of those names is not caught)
#   USERS_PATH  /Users/<name>                    hard fail; the Jellyfin API words below are exempt
#   WIN_USERS   <drive>:\Users
#   WORK_DIR    <drive>:/work/  and the backslash form
#   MNT_PATH    /mnt/<drive letter>/  and /mnt/wsl
#   BUILD_TREE  the names of our out-of-repo build trees (br-pi, br-rw, ludbox-pi, rw-kbuild,
#               linux-7.3.4-src, rw-scratch, sanitize-work)
# Review only (printed, never a failure):  a bare `/Users/`, which is Jellyfin's
# URL template `/Users/` plus a format directive, and the AuthenticateByName path, in the jf_* binaries
# (measured: 16-22 hits per artifact).  `/Users/` followed by a real id is USERS_PATH, and the
# real id is in the deny file too, so a hit is caught twice.
#
# Secret tokens (user id, host name, company name, the e-mail domain, ...) live in a LOCAL,
# UNCOMMITTED deny file, because a file that lists them is itself the leak:
#   --deny FILE   default  ${ARCA_LEAK_DENY:-$HOME/.config/arca/leak-deny.txt}
#   format        one token per line, matched as a case-insensitive fixed string;
#                 `#` comments and blank lines ignored; `LABEL<TAB>token` names the token in
#                 the report (default label DENY1, DENY2, ...).  The report prints the label
#                 and the count, NEVER the token.
# The script refuses (exit 2) when that file is missing or holds no token.
#
# ── The allowlist: known false positives, with a ceiling ────────────────────
#   --allow FILE  default  ${ARCA_LEAK_ALLOW:-tests/leak-allow.txt} (committed; names and numbers, no token text)
#   format        `<artifact-basename-glob>  <NAME or LABEL>  <max count>`
# A count at or under the ceiling passes, over it FAILS.  A ceiling, not a global ban, so a
# vendor name inside a USB-ID table passes at today's size and a new real use of it does not.
#
# ── How it is graded ────────────────────────────────────────────────────────
# --self-test plants every pattern class into a tar, a tar.gz, a tar.xz, a plain xz, a gzip, a
# plain binary and a directory, in a temp dir outside the repo, with a FIXTURE deny file and
# a fixture allowlist (never the real ones), and requires FAIL on all of them.  Controls: a
# clean fixture passes; the known false positives pass; a count over the allow ceiling fails;
# the report never prints a token; exit 2 on a missing deny file, an empty deny file, an
# empty artifact and an absent one.  Read the gate's exit status from ${PIPESTATUS[0]}, not a
# pipeline tail.

# shellcheck disable=SC2015,SC2126
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
DENY_FILE="${ARCA_LEAK_DENY:-$HOME/.config/arca/leak-deny.txt}"
ALLOW_FILE="${ARCA_LEAK_ALLOW:-$SCRIPT_DIR/leak-allow.txt}"
# Device homes (field 6 of the users table, which is the one home of the default accounts) are device paths,
# like /home/root: an image or update that carries /etc/passwd carries them.
USERS_TABLE="${ARCA_LEAK_USERS_TABLE:-$SCRIPT_DIR/../rootfs/board/arca/users.table}"
DEVICE_HOMES='^/home/root$'
# A pax-format tar names the extended header of /home/<x> "/home/PaxHeaders/<x>" (older GNU tar:
# "PaxHeaders.<pid>"); the rootfs tar carries them for the homes. A tar format name, not a host home.
DEVICE_HOMES="$DEVICE_HOMES|^/home/PaxHeaders(\\.[0-9]+)?\$"
if [[ -r "$USERS_TABLE" ]]; then
    while read -r h; do
        [[ "$h" =~ ^/home/[A-Za-z0-9._-]+$ ]] && DEVICE_HOMES="$DEVICE_HOMES|^${h//./\\.}\$"
    done < <(awk '!/^#/ && NF >= 6 && $1 != "-" { print $6 }' "$USERS_TABLE")
fi

# Structural ERE alternation, one piece per NAME (see header).
P_HOME='/home/[A-Za-z0-9._-]+'
P_USERS='/Users/[A-Za-z0-9._-]*'
P_WINUSERS='[A-Za-z]:\\+Users'
P_WORK='[A-Za-z]:[/\\]+work[/\\]'
P_MNT='/mnt/[a-z]/|/mnt/wsl'
P_BUILD='br-pi|br-rw|ludbox-pi|rw-kbuild|linux-7\.3\.4-src|rw-scratch|sanitize-work'
# Jellyfin API words that follow /Users/ in the shipped binaries, and the kernel.org wiki path
# /en/users/Drivers/ that the b43 and p54 Wi-Fi modules print in their firmware hints: not an account.
USERS_OK='^/Users/(AuthenticateByName|Public|Me|New)$|^/users/Drivers$'

die2() { echo "leak_gate: $*" >&2; exit 2; }

TMP=""
cleanup() { [[ -z "$TMP" ]] || rm -rf "$TMP"; }
trap cleanup EXIT

need() { command -v "$1" >/dev/null 2>&1 || die2 "required tool missing: $1"; }

# ── deny file ───────────────────────────────────────────────────────────────
# Fills DENY_LABEL[] and DENY_TOKEN[]; exit 2 when the file cannot judge.
DENY_LABEL=(); DENY_TOKEN=()
load_deny() {
    local f="$1" line label tok n=0
    [[ -f "$f" ]] || die2 "deny file not found: $f (set ARCA_LEAK_DENY or pass --deny; it is local and uncommitted)"
    DENY_LABEL=(); DENY_TOKEN=()
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"
        case "$line" in ''|'#'*) continue ;; esac
        n=$((n + 1))
        if [[ "$line" == *$'\t'* ]]; then label="${line%%$'\t'*}"; tok="${line#*$'\t'}"
        else label="DENY$n"; tok="$line"; fi
        [[ -n "$tok" ]] || continue
        DENY_LABEL+=("$label"); DENY_TOKEN+=("$tok")
    done < "$f"
    [[ ${#DENY_TOKEN[@]} -gt 0 ]] || die2 "deny file holds no token: $f"
}

esc_ere() { printf '%s' "$1" | sed 's/[][\.*^$+?(){}|/-]/\\&/g'; }

# ── magic-byte decompression ────────────────────────────────────────────────
magic() { head -c 6 "$1" 2>/dev/null | od -An -tx1 | tr -d ' \n'; }
decomp_for() {   # prints the decompressor command for a file, or "cat"
    local m; m="$(magic "$1")"
    case "$m" in
        1f8b*)         echo "gzip -dc" ;;
        fd377a585a00*) echo "xz -dc" ;;
        425a68*)       echo "bzip2 -dc" ;;
        28b52ffd*)     echo "zstd -dc" ;;
        *)             echo "cat" ;;
    esac
}

# scan_file <file> <matches-out> — one pass; appends every raw match to <matches-out>.
scan_file() {
    local f="$1" out="$2" d rc
    d="$(decomp_for "$f")"
    $d < "$f" 2>"$TMP/dec.err" | grep -aoiE -f "$TMP/combined.pat" >> "$out"
    local rcs=("${PIPESTATUS[@]}")
    rc="${rcs[1]}"
    # grep: 0 matched, 1 none; anything else is an error.  The decompressor must be clean.
    if [[ "${rcs[0]}" -ne 0 ]]; then die2 "could not read $f ($d failed: $(head -c 200 "$TMP/dec.err"))"; fi
    if [[ "$rc" -gt 1 ]]; then die2 "grep failed on $f (exit $rc)"; fi
}

# ── counting from the match list ────────────────────────────────────────────
cnt() { local n; n="$(grep -ciE "$2" "$1" || true)"; echo "${n:-0}"; }

# classify <matches> -> prints "NAME count" lines for NAME with count > 0, then "REVIEW_USERS n"
classify() {
    local m="$1" n i
    n="$(grep -iE '^/home/' "$m" | grep -viE "$DEVICE_HOMES" | wc -l)"; [[ "$n" -eq 0 ]] || echo "HOME_PATH $n"
    n="$(grep -iE '^/Users/.' "$m" | grep -vE "$USERS_OK" | wc -l)"; [[ "$n" -eq 0 ]] || echo "USERS_PATH $n"
    n="$(cnt "$m" '^[A-Za-z]:\\+Users')"; [[ "$n" -eq 0 ]] || echo "WIN_USERS $n"
    n="$(cnt "$m" '^[A-Za-z]:[/\\]+work[/\\]')"; [[ "$n" -eq 0 ]] || echo "WORK_DIR $n"
    n="$(cnt "$m" '^(/mnt/[a-z]/|/mnt/wsl)')"; [[ "$n" -eq 0 ]] || echo "MNT_PATH $n"
    n="$(cnt "$m" "^($P_BUILD)")"; [[ "$n" -eq 0 ]] || echo "BUILD_TREE $n"
    for i in "${!DENY_TOKEN[@]}"; do
        n="$(printf '%s\n' "${DENY_TOKEN[$i]}" > "$TMP/tok1"; grep -ciF -f "$TMP/tok1" "$m" || true)"
        [[ "${n:-0}" -eq 0 ]] || echo "${DENY_LABEL[$i]} $n"
    done
    n="$(grep -iE '^/Users/' "$m" | grep -cvE '^/Users/.' || true)"
    n2="$(grep -iE '^/Users/' "$m" | grep -cE "$USERS_OK" || true)"
    echo "REVIEW_USERS $(( ${n:-0} + ${n2:-0} ))"
}

# ceiling_for <artifact-basename> <NAME> -> echoes the allowed count (0 when none)
ceiling_for() {
    local base="$1" name="$2" g nm mx
    [[ -f "$ALLOW_FILE" ]] || { echo 0; return; }
    while read -r g nm mx _; do
        case "$g" in ''|'#'*) continue ;; esac
        [[ "$nm" == "$name" ]] || continue
        # shellcheck disable=SC2053
        [[ "$base" == $g ]] || continue
        echo "$mx"; return
    done < "$ALLOW_FILE"
    echo 0
}

# scan_artifact <path> -> 0 clean, 1 leak (prints the report lines)
scan_artifact() {
    local art="$1" matches="$TMP/matches" f cls name n cap rc=0 base
    : > "$matches"
    [[ -e "$art" ]] || die2 "artifact not found: $art"
    if [[ -d "$art" ]]; then
        [[ -n "$(find "$art" -type f -print -quit)" ]] || die2 "empty artifact (no file): $art"
        find "$art" -type f -o -type l | grep -aoiE -f "$TMP/combined.pat" >> "$matches" || true
        while IFS= read -r f; do
            [[ -s "$f" ]] || continue
            scan_file "$f" "$matches"
        done < <(find "$art" -type f)
    else
        [[ -s "$art" ]] || die2 "empty artifact: $art"
        scan_file "$art" "$matches"
    fi
    base="$(basename "$art")"
    cls="$(classify "$matches")"
    while read -r name n; do
        [[ -n "$name" ]] || continue
        if [[ "$name" == REVIEW_USERS ]]; then
            [[ "$n" -eq 0 ]] || echo "  review  $art  bare /Users/ (API path templates): $n"
            continue
        fi
        cap="$(ceiling_for "$base" "$name")"
        if [[ "$n" -gt "$cap" ]]; then
            echo "  LEAK    $art  $name  count=$n  allowed=$cap"
            rc=1
        else
            echo "  allowed $art  $name  count=$n  ceiling=$cap"
        fi
    done <<< "$cls"
    return $rc
}

build_patterns() {   # writes $TMP/combined.pat from the structural pieces and the deny tokens
    local t pat="$TMP/combined.pat"
    {
        printf '%s\n' "$P_HOME" "$P_USERS" "$P_WINUSERS" "$P_WORK" "$P_MNT" "$P_BUILD"
        for t in "${DENY_TOKEN[@]}"; do esc_ere "$t"; printf '\n'; done
    } > "$pat"
}

prepare() {   # tools + deny file + scratch dir
    need grep; need od; need head; need sed; need find; need mktemp
    TMP="$(mktemp -d "${TMPDIR:-/tmp}/leak-gate.XXXXXX")"
    case "$TMP" in "$SCRIPT_DIR"/*|"$SCRIPT_DIR/../"*) die2 "scratch dir is inside the repo: $TMP" ;; esac
}

need_for_artifacts() {
    local a d
    for a in "$@"; do
        [[ -f "$a" ]] || continue
        d="$(decomp_for "$a")"; need "${d%% *}"
    done
}

run_scan() {
    local a rc=0 r
    for a in "$@"; do
        r=0; scan_artifact "$a" || r=$?
        [[ "$r" -le 1 ]] || exit "$r"
        if [[ "$r" -eq 1 ]]; then rc=1; else echo "  clean   $a"; fi
    done
    return $rc
}

# ═══════════════════════════════════════════════════════════════════════════
# self-test
# ═══════════════════════════════════════════════════════════════════════════
ST_PASS=0; ST_FAIL=0
st_ok()  { ST_PASS=$((ST_PASS + 1)); echo "  pass  $1"; }
st_bad() { ST_FAIL=$((ST_FAIL + 1)); echo "  FAIL  $1"; }

# gate <args...>: runs THIS script as a program (not the functions), sets G_RC and G_OUT
G_RC=0; G_OUT=""
gate() { G_OUT="$(ARCA_LEAK_ALLOW="$FX/allow.txt" ARCA_LEAK_DENY="$FX/deny.txt" bash "$SCRIPT_DIR/leak_gate.sh" "$@" 2>&1)"; G_RC=$?; }

self_test() {
    need tar; need gzip; need xz
    prepare
    FX="$TMP/fx"; mkdir -p "$FX"
    # fixture deny file: one plain token, one labelled "vendor" token that the fixture allowlist covers
    local tok_a="zq9fixture-secret" tok_v="vendorfixname"
    printf '# fixture, not the real file\n%s\nVENDOR\t%s\n' "$tok_a" "$tok_v" > "$FX/deny.txt"
    printf '# fixture allowlist\n*ok-vendor* VENDOR 3\n' > "$FX/allow.txt"
    ALLOW_FILE="$FX/allow.txt"

    # the plant strings, built from pieces so this file never holds a whole host path
    local u="Use""rs" h="ho""me" classes=(HOME_PATH USERS_PATH WIN_USERS WORK_DIR MNT_PATH BUILD_TREE DENY1)
    declare -A PLANT
    PLANT[HOME_PATH]="/$h/bob/proj"
    PLANT[USERS_PATH]="/$u/bob/proj"
    PLANT[WIN_USERS]="C:\\$u\\bob"
    PLANT[WORK_DIR]="c:/wo""rk/thing"
    PLANT[MNT_PATH]="/mnt/""c/thing"
    PLANT[BUILD_TREE]="/opt/br-""pi/host"
    PLANT[DENY1]="x $tok_a x"

    echo "leak_gate self-test (fixtures in $FX, outside the repo)"
    local cls carrier d f
    for cls in "${classes[@]}"; do
        d="$FX/c-$cls"; mkdir -p "$d"
        printf 'clean prefix\0\0\0%s\0\0trailing\n' "${PLANT[$cls]}" > "$d/payload.bin"
        # plain binary
        cp "$d/payload.bin" "$FX/$cls.bin"
        # tar, tar.gz, tar.xz, bare gzip, bare xz
        ( cd "$d" && tar -cf "$FX/$cls.tar" payload.bin )
        ( cd "$d" && tar -czf "$FX/$cls.tar.gz" payload.bin )
        ( cd "$d" && tar -cJf "$FX/$cls.tar.xz" payload.bin )
        gzip -c "$d/payload.bin" > "$FX/$cls.gz"
        xz -c "$d/payload.bin" > "$FX/$cls.xz"
        for carrier in "$cls.bin" "$cls.tar" "$cls.tar.gz" "$cls.tar.xz" "$cls.gz" "$cls.xz" "c-$cls"; do
            gate "$FX/$carrier"
            if [[ "$G_RC" -eq 1 ]] && printf '%s\n' "$G_OUT" | grep -q "LEAK.*$cls"; then
                st_ok "FAIL on $cls in $carrier"
            else st_bad "$cls in $carrier must exit 1 and name $cls (exit $G_RC)"; fi
        done
    done

    # the report never prints a token
    gate "$FX/DENY1.tar.gz"
    if printf '%s\n' "$G_OUT" | grep -qF "$tok_a"; then st_bad "the report printed a deny token"
    else st_ok "the report names the label and never the token"; fi

    # clean fixture + decoys (the known false positives), in every carrier shape
    d="$FX/clean"; mkdir -p "$d"
    {
        printf 'plain text, no host\0'
        printf '/%s/root/data /%s/%%s/Items /%s/AuthenticateByName\n' "$h" "$u" "$u"
        printf '/%s/PaxHeaders/wine\0/%s/PaxHeaders.123/arca\0' "$h" "$h"
        printf 'usage: ssh [user@]hostname\n'
    } > "$d/decoy.bin"
    ( cd "$d" && tar -czf "$FX/clean.tar.gz" decoy.bin ); xz -c "$d/decoy.bin" > "$FX/clean.xz"
    for carrier in clean/decoy.bin clean.tar.gz clean.xz clean; do
        gate "$FX/$carrier"
        [[ "$G_RC" -eq 0 ]] && st_ok "clean fixture and known false positives PASS in $carrier" \
            || { st_bad "clean fixture must exit 0 in $carrier (exit $G_RC)"; printf '%s\n' "$G_OUT" | sed 's/^/        /'; }
    done
    # decoy control: the review line must have been seen (the false positives are really there)
    gate "$FX/clean.tar.gz"
    printf '%s\n' "$G_OUT" | grep -q 'review.*bare /Users/' && st_ok "decoy control: the Jellyfin path was seen and held to review" \
        || st_bad "decoy control: the bare /Users/ decoy was not seen at all (harness blind)"

    # allowlist ceiling: 2 under 3 passes, 5 over fails, and the same count in an artifact the glob does not cover fails
    printf '%s %s\n' "$tok_v" "$tok_v" > "$FX/ok-vendor-2.bin"
    gate "$FX/ok-vendor-2.bin"; [[ "$G_RC" -eq 0 ]] && st_ok "allowlisted token under its ceiling PASSES" || st_bad "allowlisted 2 <= 3 must pass (exit $G_RC)"
    printf '%s %s %s %s %s\n' "$tok_v" "$tok_v" "$tok_v" "$tok_v" "$tok_v" > "$FX/ok-vendor-5.bin"
    gate "$FX/ok-vendor-5.bin"; [[ "$G_RC" -eq 1 ]] && st_ok "allowlisted token over its ceiling FAILS" || st_bad "allowlisted 5 > 3 must fail (exit $G_RC)"
    cp "$FX/ok-vendor-2.bin" "$FX/other.bin"
    gate "$FX/other.bin"; [[ "$G_RC" -eq 1 ]] && st_ok "the allowlist is per artifact: an uncovered name FAILS" || st_bad "uncovered artifact must fail (exit $G_RC)"
    gate "$FX/ok-vendor-5.bin"
    if printf '%s\n' "$G_OUT" | grep -qF "$tok_v"; then st_bad "the report printed the allowlisted token"; else st_ok "the report never prints a labelled token either"; fi

    # could-not-judge cases, each exit 2
    G_OUT="$(ARCA_LEAK_DENY="$FX/absent.txt" bash "$SCRIPT_DIR/leak_gate.sh" "$FX/clean.xz" 2>&1)"; G_RC=$?
    [[ "$G_RC" -eq 2 ]] && st_ok "missing deny file: exit 2" || st_bad "missing deny file must exit 2 (exit $G_RC)"
    G_OUT="$(ARCA_LEAK_DENY="$FX/absent.txt" bash "$SCRIPT_DIR/leak_gate.sh" --check 2>&1)"; G_RC=$?
    [[ "$G_RC" -eq 2 ]] && st_ok "--check with a missing deny file: exit 2" || st_bad "--check must exit 2 (exit $G_RC)"
    printf '# only a comment\n\n' > "$FX/deny-empty.txt"
    G_OUT="$(ARCA_LEAK_DENY="$FX/deny-empty.txt" bash "$SCRIPT_DIR/leak_gate.sh" "$FX/clean.xz" 2>&1)"; G_RC=$?
    [[ "$G_RC" -eq 2 ]] && st_ok "deny file with no token: exit 2" || st_bad "empty deny file must exit 2 (exit $G_RC)"
    : > "$FX/zero.bin"; gate "$FX/zero.bin"
    [[ "$G_RC" -eq 2 ]] && st_ok "zero-byte artifact: exit 2" || st_bad "zero-byte artifact must exit 2 (exit $G_RC)"
    gate "$FX/no-such-artifact"
    [[ "$G_RC" -eq 2 ]] && st_ok "absent artifact: exit 2" || st_bad "absent artifact must exit 2 (exit $G_RC)"
    gate
    [[ "$G_RC" -eq 2 ]] && st_ok "no artifact given: exit 2" || st_bad "no artifact must exit 2 (exit $G_RC)"
    gate --check
    [[ "$G_RC" -eq 0 ]] && st_ok "--check with a good deny file: exit 0" || st_bad "--check must exit 0 (exit $G_RC)"
    printf 'truncated' > "$FX/trunc.gz"; head -c 40 "$FX/DENY1.gz" > "$FX/trunc2.gz"
    gate "$FX/trunc2.gz"
    [[ "$G_RC" -eq 2 ]] && st_ok "truncated gzip stream: exit 2 (not a silent pass)" || st_bad "truncated gzip must exit 2 (exit $G_RC)"

    echo ""
    echo "  $ST_PASS passed, $ST_FAIL failed"
    # a harness that ran too little proves nothing
    local want=$(( ${#classes[@]} * 7 ))
    if [[ $((ST_PASS + ST_FAIL)) -lt $want ]]; then echo "  harness ran too few cases"; exit 1; fi
    [[ "$ST_FAIL" -eq 0 ]] || exit 1
    exit 0
}

# ═══════════════════════════════════════════════════════════════════════════
# main
# ═══════════════════════════════════════════════════════════════════════════
MODE=scan; ARTS=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --self-test) MODE=self; shift ;;
        --check)     MODE=check; shift ;;
        --deny)      DENY_FILE="${2:-}"; [[ -n "$DENY_FILE" ]] || die2 "--deny needs a value"; shift 2 ;;
        --allow)     ALLOW_FILE="${2:-}"; [[ -n "$ALLOW_FILE" ]] || die2 "--allow needs a value"; shift 2 ;;
        -h|--help)   sed -n '2,70p' "$0"; exit 0 ;;
        --) shift; ARTS+=("$@"); break ;;
        -*) die2 "unknown option: $1" ;;
        *)  ARTS+=("$1"); shift ;;
    esac
done

case "$MODE" in
    self) self_test ;;
    check)
        load_deny "$DENY_FILE"; need grep; need gzip; need xz; need tar
        echo "leak_gate: can judge (${#DENY_TOKEN[@]} deny tokens)"; exit 0 ;;
esac

[[ ${#ARTS[@]} -gt 0 ]] || die2 "no artifact given"
load_deny "$DENY_FILE"
prepare
build_patterns
need_for_artifacts "${ARTS[@]}"
echo "leak_gate: ${#ARTS[@]} artifact(s), ${#DENY_TOKEN[@]} deny tokens"
rc=0
run_scan "${ARTS[@]}" || rc=$?
if [[ "$rc" -eq 0 ]]; then echo "leak_gate: CLEAN"; else echo "leak_gate: LEAK FOUND"; fi
exit "$rc"
