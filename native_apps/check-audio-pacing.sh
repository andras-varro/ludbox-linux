#!/bin/bash
# Pre-deploy gate: an app that opens the audio stream must also FEED it.
#
# audio_init() opens the continuous stream with the mix bus on it — the library's
# only playback mode — and the app then owes two lines in its render loop:
#
#     audio_init(&audio);                       /* opens the stream          */
#     audio_pump(&audio);                       /* EVERY iteration           */
#     usleep((drew || audio_pump_active(&audio)) ? ACTIVE : IDLE);
#
# Miss the second and the stream is never serviced; miss the third and the loop
# drops to FRAME_DELAY_IDLE_US (100 ms) against a ~55 ms service ceiling and the
# device runs dry ~2.5 times a second.  ⚠️ **Neither mistake errors, and neither
# is visible in a screenshot** — the app runs, the panel looks right, and the
# sound has gaps in it (or, with no pump at all, no sound).  This is a rule
# nobody should have to remember, so it is arithmetic instead.
#
# ⚠️ "Opens the stream" is spelled `audio_init(&`, `audio_init_unchecked(&` or `audio_init_unchecked_pref(&` —
# with the `&` — so a comment that names audio_init() in prose (app_launcher.c
# has one) does not make a file a subject.  Fixture 4 is that control.
#
# Usage:
#   ./check-audio-pacing.sh              # scan this directory's app sources
#   ./check-audio-pacing.sh --self-test  # prove each check can FAIL
#   ./check-audio-pacing.sh --help
#
# Exit 0 = every converted app feeds its bus.  Exit 1 = do not deploy.
# The last line always carries the counts as PACING-SUMMARY.
#
# ── What it cannot see ───────────────────────────────────────────────────────
# It reads text, not control flow, so five real defects pass it:
#
#   - an `audio_pump()` placed INSIDE `if (needs_redraw) { … }`, which services
#     the stream only on frames that drew.  That is the shape the pacing rule
#     exists to prevent and the gate is blind to it; `starve` at exit is what
#     catches it (audio_close() prints it — one line, every app).
#   - a mention of the identifier in a COMMENT counts as a call.  Deliberate:
#     stripping comments from C with grep is a worse bug than this one, and the
#     failure direction is a false PASS on a file somebody was writing prose about.
#   - a sleep that is not spelled with the FRAME_DELAY_* constants at all.
#   - a file whose only servicing is audio_hold_serviced() is EXEMPT from the
#     pacing check, and that exemption is a hole rather than a derivation.  The
#     hold does pace itself (20 ms slices, `common/audio.c`), so a bus session
#     that lives entirely inside one is correctly paced — but a file could hold
#     once and then run a FRAME_DELAY_IDLE_US loop with the bus still open, and
#     this gate would pass it.  Nothing does today — no scanned file calls the
#     hold at all — but whether a caller closes the bus before its idle loop is a
#     SCOPE fact and the one thing a text reader cannot check.  `starve` at exit
#     is what would catch it.
#   - `ui_frame_service()` does NOT count as servicing, even though it resolves to
#     audio_pump() once audio_open() has registered it.  Deliberate: the
#     registration is a weak symbol resolved at link time, so "this file services
#     its bus" would depend on what else got linked — a worse thing to be wrong
#     about than the extra call this costs a caller that owns the screen.
#
# So this bounds the conversion, and the device's own counters judge it.
# ../boards/rw20/STOCK_SYSTEM.md#the-oss-shim-is-buggy-in-six-distinct-ways gotcha 5 has the 66 ms figure.
#
# ── Two more obligations, both of which SHIPPED broken ───────────────────────
# Same family — a rule about a game's audio that no counter and no screenshot
# can see, so it is arithmetic here instead of a rule somebody must remember.
#
#   4. **A bed must be serviced ABOVE the redraw block.**  SCREEN_GAME_OVER's
#      redraw calls gameover_update(), whose name entry is a BLOCKING sub-loop,
#      so a bed serviced *after* the block never sees the transition and plays
#      through the whole keyboard session — reported as "the end of game keeps
#      playing the music over the keyboard".  `want_play` was already correct;
#      only the POSITION was wrong, in all seven games at once, which is exactly
#      the kind of defect a per-file review keeps passing.  ⚠️ The check compares
#      the LAST `bed_service(` line against the first `if (needs_redraw) {` —
#      last, because platformer reaches the library through a wrapper whose
#      DEFINITION sits hundreds of lines above the loop and would otherwise
#      satisfy the check by accident.
#   5. **A game with a game-over screen must call audio_gameover().**  Six of the
#      seven played audio_fail() — the lost-a-LIFE sound — for the run ending
#      too, so nothing told a player which had happened.  Scoped to files calling
#      gameover_init(), which is exactly the seven games.
#      ⚠️ It CANNOT check the converse (that audio_fail() survives only where
#      lives exist): "has lives" is not a text property.  Today the invariant
#      holds — brick_breaker, frogger and platformer are the three with lives and
#      the only three still calling audio_fail() — but it is ear-and-review only.
#
# ── And one for a control_panel page ─────────────────────────────────────────
#
#   6. **A CpPage that opens the stream must answer .busy from audio_pump_active().**
#      A page does not own its loop: control_panel.c's main loop sleeps
#      FRAME_DELAY_IDLE_US unless the open page's busy() says otherwise, so the
#      pacing check above sees no idle sleep in the page's file and has nothing
#      to fail.  Without the hook the loop starves an open bus exactly as check 3
#      describes.  ⚠️ It reads text: it sees that .busy is SET and that the file
#      names audio_pump_active(, not that the one is computed from the other, and
#      not that the main loop still consults busy().

set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage() {
    sed -n '2,92p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

# Scan one tree.  Prints a FAIL line per defect on stdout and echoes the three
# counts as the last line.  Kept a function so --self-test can drive it over a
# fixture directory rather than over the repo — a gate whose negative control
# runs a different code path proves nothing about the gate.
scan_dir() {
    local root=$1
    local f enable service active idle hold converted=0 ok=0 fail=0 unchecked=0

    while IFS= read -r f; do
        enable=$(grep -c 'audio_init(&\|audio_init_unchecked(&\|audio_init_unchecked_pref(&' "$f")
        service=$(grep -c 'audio_pump(' "$f")
        active=$(grep -c 'audio_pump_active(' "$f")
        idle=$(grep -c 'FRAME_DELAY_IDLE_US' "$f")
        hold=$(grep -c 'audio_hold_serviced(' "$f")

        # Opens no stream: nothing to feed.  (A file that pumps an Audio it was
        # HANDED is legitimate — there is no opt-in any more for it to have missed.)
        if [ "$enable" -eq 0 ]; then
            continue
        fi

        converted=$((converted + 1))
        local bad=0
        # ⚠️ audio_hold_serviced() counts as servicing, and it is not a courtesy:
        # it pumps in 20 ms slices for its whole duration and again on the way out
        # (common/audio.c), which is the obligation, discharged by the library
        # instead of by the caller's loop.  It is for a helper with no loop to put
        # an audio_pump() in — a tone, a wait and a close.  A screen with a loop
        # holds the bus for its lifetime and pumps instead (control_panel's Audio page).
        if [ "$service" -eq 0 ] && [ "$hold" -eq 0 ]; then
            echo "FAIL ${f#$root/}: opens the audio stream and never services it (no audio_pump(), no audio_hold_serviced())"
            bad=1
        fi
        # ⚠️ The hold also exempts the PACING check, and that is a real hole rather
        # than a derivation — see the fourth bullet of "What it cannot see".
        if [ "$idle" -gt 0 ] && [ "$active" -eq 0 ] && [ "$hold" -eq 0 ]; then
            echo "FAIL ${f#$root/}: sleeps FRAME_DELAY_IDLE_US with no audio_pump_active() in the pacing"
            bad=1
        fi

        # ── 4. a bed must be serviced ABOVE the redraw block ──────────────────
        # ⚠️ LAST match, not first: platformer reaches the library through a
        # bed_service() wrapper whose DEFINITION sits ~1600 lines above the loop,
        # and a first-match read would score that definition and pass the file
        # however badly the real call site was placed.
        local bedline rdrline
        bedline=$(grep -n 'bed_service(' "$f" | tail -1 | cut -d: -f1)
        if [ -n "$bedline" ]; then
            rdrline=$(grep -n 'if (needs_redraw) {' "$f" | head -1 | cut -d: -f1)
            if [ -z "$rdrline" ]; then
                # Not a pass and not a failure: the file has a bed and this gate
                # has no landmark to order it against.  Counted and printed, so a
                # skip cannot read as a green.
                echo "UNCHECKED ${f#$root/}: has a bed, but no 'if (needs_redraw) {' to order it against"
                unchecked=$((unchecked + 1))
            elif [ "$bedline" -gt "$rdrline" ]; then
                echo "FAIL ${f#$root/}: bed serviced at line $bedline, BELOW the redraw block at line $rdrline — the game-over screen's blocking name entry plays over the music"
                bad=1
            fi
        fi

        # ── 5. a game-over screen owes audio_gameover() ───────────────────────
        if grep -q 'gameover_init(' "$f" && ! grep -q 'audio_gameover(' "$f"; then
            echo "FAIL ${f#$root/}: has a game-over screen and never calls audio_gameover() — the RUN ending sounds like losing one life"
            bad=1
        fi

        # ── 6. a control_panel page owes a busy() built on audio_pump_active() ─
        if grep -q '^const CpPage ' "$f" &&
           { ! grep -q '\.busy *=' "$f" || [ "$active" -eq 0 ]; }; then
            echo "FAIL ${f#$root/}: a CpPage opens the audio stream with no .busy answered from audio_pump_active() — control_panel's loop sleeps FRAME_DELAY_IDLE_US over the open bus"
            bad=1
        fi

        if [ "$bad" -eq 0 ]; then ok=$((ok + 1)); else fail=$((fail + 1)); fi
    done <<EOF
$(find "$root" -name '*.c' \
      -not -path '*/common/*' -not -path '*/tests/*' \
      -not -path '*/arm-deps/*' -not -path '*/build/*' \
      -not -path '*/sounds/*' | sort)
EOF

    echo "COUNTS $converted $ok $fail $unchecked"
}

self_test() {
    local tmp rc=0 out
    tmp=$(mktemp -d) || return 1
    trap "rm -rf '$tmp'" EXIT

    mkdir -p "$tmp/good" "$tmp/nopump" "$tmp/nopace" "$tmp/plain" \
             "$tmp/bedlate" "$tmp/nogover" "$tmp/wrapper" "$tmp/wraplate" "$tmp/noland" \
             "$tmp/hold" "$tmp/prefopen" "$tmp/pagenobusy" "$tmp/pagebusy"

    # 1. correct conversion — must PASS
    cat > "$tmp/good/good.c" <<'EOC'
int main(void){ audio_init(&a);
  while(1){ audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 2. stream opened, never serviced — must FAIL
    cat > "$tmp/nopump/nopump.c" <<'EOC'
int main(void){ audio_init(&a);
  while(1){ usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 3. serviced, but the loop still idles at 100 ms — must FAIL
    cat > "$tmp/nopace/nopace.c" <<'EOC'
int main(void){ audio_init(&a);
  while(1){ audio_pump(&a);
    usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 4. an app that names audio_init() only in PROSE — must PASS, and must not
    #    even count as a subject.  ⚠️ The control for the `(&` in the subject
    #    pattern: app_launcher.c has exactly this comment and no Audio at all, and
    #    a gate that failed it would be switched off rather than obeyed.  Paired
    #    with fixture 2, which is the same idle loop WITH a real audio_init(&a).
    cat > "$tmp/plain/plain.c" <<'EOC'
/* music_on is read once by audio_init() — this file opens no stream */
int main(void){
  while(1){ usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 6. the bed serviced BELOW the redraw block — must FAIL.  This is the shape
    #    that shipped in all seven games; note it is otherwise a CORRECT
    #    conversion, so it fails on the ordering alone.
    cat > "$tmp/bedlate/bedlate.c" <<'EOC'
int main(void){ audio_init(&a); gameover_init(&g); audio_gameover(&a);
  while(1){
    if (needs_redraw) { draw_all(); fb_swap(&fb); }
    audio_bed_service(&bed, playing, paused);
    audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 7. a game-over screen with no audio_gameover() — must FAIL.  Six of seven
    #    games looked exactly like this, calling audio_fail() for the run.
    cat > "$tmp/nogover/nogover.c" <<'EOC'
int main(void){ audio_init(&a); gameover_init(&g); audio_fail(&a);
  while(1){
    audio_bed_service(&bed, playing, paused);
    if (needs_redraw) { draw_all(); fb_swap(&fb); }
    audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 8. the wrapper case — must PASS.  ⚠️ The control for check 4's tail -1: the
    #    bed_service() DEFINITION is above the loop and the real call site is
    #    correctly placed, so a first-match read passes this for the wrong reason
    #    while a tail read passes it for the right one.  It is paired with
    #    fixture 9, which the first-match read gets WRONG.
    cat > "$tmp/wrapper/wrapper.c" <<'EOC'
static void bed_service(void){ audio_bed_service(&bed, playing, paused); }
int main(void){ audio_init(&a); gameover_init(&g); audio_gameover(&a);
  while(1){
    bed_service();
    if (needs_redraw) { draw_all(); fb_swap(&fb); }
    audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 9. the wrapper case, MISPLACED — must FAIL.  A first-match read scores the
    #    definition on line 1 and calls this correct; only tail -1 sees it.
    cat > "$tmp/wraplate/wraplate.c" <<'EOC'
static void bed_service(void){ audio_bed_service(&bed, playing, paused); }
int main(void){ audio_init(&a); gameover_init(&g); audio_gameover(&a);
  while(1){
    if (needs_redraw) { draw_all(); fb_swap(&fb); }
    bed_service();
    audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC
    # 10. a bed with NO redraw block — must be UNCHECKED, neither pass nor fail.
    cat > "$tmp/noland/noland.c" <<'EOC'
int main(void){ audio_init(&a);
  while(1){
    audio_bed_service(&bed, playing, paused);
    audio_pump(&a);
    usleep((drew || audio_pump_active(&a)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC

    # 11. serviced ONLY through audio_hold_serviced() — must PASS.  This is the
    #     shape of a loop-less helper: no loop to hang an audio_pump() on,
    #     and FRAME_DELAY_IDLE_US present in a DIFFERENT loop that the bus is
    #     already closed before reaching.  ⚠️ Its negative control is fixture 3
    #     (nopace), which is the same defect WITHOUT the hold and must still FAIL —
    #     so the exemption is proven to require the hold rather than to be blanket.
    cat > "$tmp/hold/hold.c" <<'EOC'
static void do_audio_test(void){ audio_init(&a);
  audio_tone(&a,880,200); audio_hold_serviced(&a,250); audio_close(&a); }
int main(void){ while(1){ usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC

    # 12. fixture 2's defect behind the THIRD spelling of an open — must FAIL.
    #     control_panel's Audio page opens only this way, and a subject pattern
    #     that knew two spellings would not count the file at all.
    cat > "$tmp/prefopen/prefopen.c" <<'EOC'
int main(void){ audio_init_unchecked_pref(&a, "usb");
  while(1){ usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US); } }
EOC

    # 13. a control_panel page shaped like audio_page.c — must PASS: opens,
    #     pumps from input(), and answers .busy from audio_pump_active().
    cat > "$tmp/pagebusy/pagebusy.c" <<'EOC'
static void enter(void){ audio_init_unchecked_pref(&a, "usb"); }
static int input(void){ audio_pump(&a); return 0; }
static bool busy(void){ return audio_pump_active(&a); }
const CpPage p = { .enter = enter, .input = input,
    .busy           = busy,
};
EOC
    # 14. fixture 13 with its .busy line deleted and nothing else — must FAIL.
    #     No other check sees it: the file pumps, and has no idle sleep of its own.
    cat > "$tmp/pagenobusy/pagenobusy.c" <<'EOC'
static void enter(void){ audio_init_unchecked_pref(&a, "usb"); }
static int input(void){ audio_pump(&a); return 0; }
static bool busy(void){ return audio_pump_active(&a); }
const CpPage p = { .enter = enter, .input = input,
};
EOC

    out=$(scan_dir "$tmp")
    local expect_fail="nopump/nopump.c nopace/nopace.c bedlate/bedlate.c nogover/nogover.c wraplate/wraplate.c prefopen/prefopen.c pagenobusy/pagenobusy.c"
    local expect_pass="good/good.c plain/plain.c wrapper/wrapper.c hold/hold.c pagebusy/pagebusy.c"

    echo "── self-test ────────────────────────────────────────────────────"
    for c in $expect_fail; do
        if echo "$out" | grep -q "FAIL $c"; then
            echo "  caught:     $c"
        else
            echo "  NOT CAUGHT: $c   <-- the gate has a hole"; rc=1
        fi
    done
    for c in $expect_pass; do
        if echo "$out" | grep -q "FAIL $c"; then
            echo "  FALSE HIT:  $c   <-- the gate is hostile"; rc=1
        else
            echo "  passed:     $c"
        fi
    done
    local counts
    counts=$(echo "$out" | grep '^COUNTS ')
    if echo "$out" | grep -q "UNCHECKED noland/noland.c"; then
        echo "  unchecked:  noland/noland.c (bed with no redraw landmark — reported, not passed)"
    else
        echo "  NOT REPORTED: noland/noland.c   <-- a skipped check is reading as a pass"; rc=1
    fi
    echo "  fixture counts: $counts"
    [ "$counts" = "COUNTS 12 5 7 1" ] || { echo "  counts wrong <-- expected 'COUNTS 12 5 7 1'"; rc=1; }
    echo "── self-test $([ $rc -eq 0 ] && echo PASSED || echo FAILED) ─────────────────────────────────"
    return $rc
}

case "${1:-}" in
    --help|-h) usage; exit 0 ;;
    --self-test) self_test; exit $? ;;
    "") ;;
    *) echo "Unknown argument: $1"; usage; exit 2 ;;
esac

out=$(scan_dir "$HERE")
echo "$out" | grep '^UNCHECKED ' || true
echo "$out" | grep '^FAIL ' && rc=1 || rc=0
read -r _ converted ok fail unchecked <<EOF2
$(echo "$out" | grep '^COUNTS ')
EOF2
if [ "$rc" -eq 0 ]; then
    # ⚠️ "feed their bus" is no longer the whole of what passed — the same $ok
    # also carries the bed ordering and the game-over sound, so the wording says
    # obligations rather than naming one of them.
    echo "  ✓ Audio pacing: $ok/$converted converted app(s) meet every audio obligation"
else
    echo "  ✗ Audio pacing: $fail of $converted converted app(s) fail an audio obligation"
fi
echo "PACING-SUMMARY converted=$converted ok=$ok fail=$fail unchecked=$unchecked"
exit $rc
