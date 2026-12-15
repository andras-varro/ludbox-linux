#!/bin/bash
#
# overlay_delivery_test.sh — every file of the image's overlays and every link its post-build hook
# makes either reaches an UPDATED unit or says why it does not.
#
# An update carries only what device-files/provision-rules.conf names. Anything the card image gets
# from rootfs/board/*/overlay or from rootfs/board/arca/post-build.sh and no rule names reaches a
# newly built card only, and a change to it silently never reaches a unit already in the field.
#
#   A  each overlay file is the source of an `install` rule, OR a `file` record of
#      rootfs/board/overlay-card-only.list (the card-only reason) — not both (a stale list entry)
#   B  each link post-build.sh makes is the target of a `link`/`link-opt` rule, OR a `link` record
#      of the list — not both
#   C  every list record names something that exists, and is well formed
#   D  blind guard: the post-build parser found at least 20 links and none still carries a `$`
#
# Every group has a negative control: the same check against a fixture copy that breaks exactly one
# thing must FAIL (and name the thing), so a green run cannot be a vacuous one.
#
# Host-only, no device. Run it:
#   ./tests/overlay_delivery_test.sh          (from the repo root; in WSL on a Windows host)
# What it cannot see: whether a rule's install actually lands on a unit (arca_provision_test and
# commission_offline_test cover that), or whether a card-only reason is still true.

# shellcheck disable=SC2016  # the patterns carry a literal $ on purpose
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

LN_RE='^ln -s[a-z]* [^ ]+ "\$TARGET(/[^"]*)"$'
FOR_RE='^for lvl in ([^;]+);[ ]*do$'
MIN_LINKS=20

# post_build_links <post-build.sh>: one device path per line, for every link the hook makes
post_build_links() {
    local line kw dir name rest in_def=0 in_for=0 lvls="" l
    while IFS= read -r line || [ -n "$line" ]; do
        line="${line%$'\r'}"
        line="${line#"${line%%[![:space:]]*}"}"
        case "$line" in '#'*|'') continue ;; esac
        if [ "$in_def" = 1 ]; then
            [ "$line" = "}" ] && in_def=0
            continue
        fi
        case "$line" in 'link()'*) in_def=1; continue ;; esac
        if [[ $line =~ $FOR_RE ]]; then lvls="${BASH_REMATCH[1]}"; in_for=1; continue; fi
        if [ "$in_for" = 1 ] && [ "$line" = "done" ]; then in_for=0; lvls=""; continue; fi
        read -r kw dir name rest <<< "$line"
        if [ "$kw" = link ] && [ -n "$name" ]; then
            if [ "$dir" = '$lvl' ]; then
                for l in $lvls; do echo "/etc/$l/$name"; done
            else
                echo "/etc/$dir/$name"
            fi
        elif [[ $line =~ $LN_RE ]]; then
            echo "${BASH_REMATCH[1]}"
        fi
    done < "$1"
}

# check_root <root>: prints one "FAIL ..." line per defect; returns 1 if there is any.
# The root holds rootfs/board/** and device-files/provision-rules.conf.
check_root() {
    local root="$1" rules pb list n=0 f t k p
    rules="$root/device-files/provision-rules.conf"
    pb="$root/rootfs/board/arca/post-build.sh"
    list="$root/rootfs/board/overlay-card-only.list"
    if ! { [ -f "$rules" ] && [ -f "$pb" ] && [ -f "$list" ]; }; then echo "FAIL input missing (rules, post-build.sh or the list)"; return 1; fi

    local srcs="$TMP/srcs.$$" ltargets="$TMP/lt.$$" links="$TMP/links.$$" lf="$TMP/lfile.$$" ll="$TMP/llink.$$"
    awk -F'\t' '/^#/ || NF < 5 {next} $1=="install" {print $5}' "$rules" | sort -u > "$srcs"
    awk -F'\t' '/^#/ || NF < 5 {next} $1=="link" || $1=="link-opt" {print $4}' "$rules" | sort -u > "$ltargets"
    post_build_links "$pb" | sort -u > "$links"

    # D: the parser must not be blind
    local nl; nl=$(wc -l < "$links")
    if [ "$nl" -lt "$MIN_LINKS" ]; then echo "FAIL post-build.sh parsed to $nl link targets, fewer than $MIN_LINKS (parser blind)"; n=$((n + 1)); fi
    while IFS= read -r t; do
        case "$t" in *'$'*) echo "FAIL post-build link target not expanded: $t"; n=$((n + 1)) ;; esac
    done < "$links"

    # C: the list, record by record; collect its file and link paths
    : > "$lf"; : > "$ll"
    awk -F'\t' '
        /^[ \t]*#/ || /^[ \t]*$/ {next}
        { bad = (NF != 3); for (i = 1; i <= NF; i++) if ($i == "") bad = 1
          if (!bad && $1 != "file" && $1 != "link") bad = 1
          if (bad) printf "BAD %d\n", NR
          else printf "%s %s\n", $1, $2 }' "$list" > "$TMP/parsed.$$"
    while read -r k p; do
        case "$k" in
            BAD) echo "FAIL overlay-card-only.list:$p: malformed record (need: file|link TAB path TAB reason)"; n=$((n + 1)) ;;
            file) echo "$p" >> "$lf"
                  [ -f "$root/$p" ] || { echo "FAIL overlay-card-only.list names a file that does not exist: $p"; n=$((n + 1)); } ;;
            link) echo "$p" >> "$ll"
                  grep -qxF "$p" "$links" || { echo "FAIL overlay-card-only.list names a link post-build.sh does not make: $p"; n=$((n + 1)); } ;;
        esac
    done < "$TMP/parsed.$$"

    # A: overlay files
    while IFS= read -r f; do
        f="${f#"$root"/}"
        local d=0 l=0
        grep -qxF "$f" "$srcs" && d=1
        grep -qxF "$f" "$lf" && l=1
        if [ $d = 0 ] && [ $l = 0 ]; then echo "FAIL overlay file neither delivered nor listed card-only: $f"; n=$((n + 1)); fi
        if [ $d = 1 ] && [ $l = 1 ]; then echo "FAIL overlay file both delivered and listed card-only (stale list entry): $f"; n=$((n + 1)); fi
    done < <(find "$root"/rootfs/board/*/overlay -type f 2>/dev/null | sort)

    # B: post-build links
    while IFS= read -r t; do
        local d=0 l=0
        grep -qxF "$t" "$ltargets" && d=1
        grep -qxF "$t" "$ll" && l=1
        if [ $d = 0 ] && [ $l = 0 ]; then echo "FAIL post-build link neither delivered nor listed card-only: $t"; n=$((n + 1)); fi
        if [ $d = 1 ] && [ $l = 1 ]; then echo "FAIL post-build link both delivered and listed card-only (stale list entry): $t"; n=$((n + 1)); fi
    done < "$links"

    rm -f "$srcs" "$ltargets" "$links" "$lf" "$ll" "$TMP/parsed.$$"
    [ "$n" -eq 0 ]
}

# fixture <dir>: a copy of the parts check_root reads
fixture() {
    rm -rf "$1"; mkdir -p "$1/device-files" "$1/rootfs"
    cp -R "$REPO_DIR/rootfs/board" "$1/rootfs/board"
    cp "$REPO_DIR/device-files/provision-rules.conf" "$1/device-files/provision-rules.conf"
}

# control <description> <expected text in the output> <dir>: check_root on the (already broken) fixture must fail
control() {
    local d="$1" want="$2" dir="$3" out rc
    out=$(check_root "$dir" 2>&1); rc=$?
    if [ $rc -ne 0 ] && grep -qF -- "$want" <<< "$out"; then
        ok "control: $d -> $(grep -F -- "$want" <<< "$out" | head -1)"
    elif [ $rc -ne 0 ]; then
        bad "control: $d failed, but not for the expected reason ($want); got: $(head -1 <<< "$out")"
    else
        bad "control: $d (the check passed against a decoy)"
    fi
}

echo "overlay delivery"

# The real tree
out=$(check_root "$REPO_DIR" 2>&1); rc=$?
if [ $rc -eq 0 ]; then
    CHECK_LINKS=$(post_build_links "$REPO_DIR/rootfs/board/arca/post-build.sh" | sort -u | wc -l)
    nf=$(find "$REPO_DIR"/rootfs/board/*/overlay -type f | wc -l)
    lf_n=$(awk -F'\t' '$1=="file"' "$REPO_DIR/rootfs/board/overlay-card-only.list" | wc -l)
    ll_n=$(awk -F'\t' '$1=="link"' "$REPO_DIR/rootfs/board/overlay-card-only.list" | wc -l)
    ok "real tree: $nf overlay files ($lf_n card-only), $CHECK_LINKS post-build links ($ll_n card-only)"
else
    while IFS= read -r line; do bad "real tree: ${line#FAIL }"; done <<< "$out"
fi

# Baseline fixture copy must pass whenever the real tree does
B="$TMP/base"; fixture "$B"
out=$(check_root "$B" 2>&1); rc=$?
if [ $rc -eq 0 ]; then ok "baseline fixture copy passes"; else bad "baseline fixture copy fails: $(head -1 <<< "$out")"; fi

# A: an undelivered overlay file
D="$TMP/c1"; fixture "$D"; echo x > "$D/rootfs/board/arca/overlay/etc/zz-undelivered"
control "undelivered overlay file" "rootfs/board/arca/overlay/etc/zz-undelivered" "$D"

# B: a new link nobody delivers or lists
D="$TMP/c2"; fixture "$D"; echo 'link rcS.d S09probe probe' >> "$D/rootfs/board/arca/post-build.sh"
control "appended link rcS.d S09probe" "/etc/rcS.d/S09probe" "$D"

# C: list record for a missing file
D="$TMP/c3"; fixture "$D"
printf 'file\trootfs/board/arca/overlay/etc/not-there\ta reason\n' >> "$D/rootfs/board/overlay-card-only.list"
control "list record for a missing file" "not-there" "$D"

# C: a 2-field record
D="$TMP/c4"; fixture "$D"
printf 'file\trootfs/board/arca/overlay/etc/fstab\n' >> "$D/rootfs/board/overlay-card-only.list"
control "2-field list record" "overlay-card-only.list:" "$D"

# D: post-build with its links removed (blind)
D="$TMP/c5"; fixture "$D"; sed -i -e '/^[[:space:]]*link /d' -e '/^ln -s/d' "$D/rootfs/board/arca/post-build.sh"
control "post-build with its links removed" "parser blind" "$D"

# A: delivered and listed (the watchdog file; the fixture is given its install record if the real rules lack it)
D="$TMP/c6"; fixture "$D"
if ! awk -F'\t' '$1=="install" && $5=="rootfs/board/arca/overlay/etc/init.d/watchdog"' "$D/device-files/provision-rules.conf" | grep -q .; then
    printf 'install\tbase\t0755\t/etc/init.d/watchdog\trootfs/board/arca/overlay/etc/init.d/watchdog\tfixture\n' >> "$D/device-files/provision-rules.conf"
fi
printf 'file\trootfs/board/arca/overlay/etc/init.d/watchdog\tfixture\n' >> "$D/rootfs/board/overlay-card-only.list"
control "watchdog file both delivered and listed" "both delivered and listed card-only (stale list entry): rootfs/board/arca/overlay/etc/init.d/watchdog" "$D"

# B: a link both delivered and listed
D="$TMP/c7"; fixture "$D"
printf 'link\t/etc/rcS.d/S02clockkeep\tfixture\n' >> "$D/rootfs/board/overlay-card-only.list"
control "link both delivered and listed" "/etc/rcS.d/S02clockkeep" "$D"

echo
echo "passed: $PASS   failed: $FAIL"
[ "$FAIL" -eq 0 ]
