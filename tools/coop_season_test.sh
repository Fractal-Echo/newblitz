#!/bin/bash
# Co-op Season in the app, without anyone holding controllers (docs/COOP_SEASON.md): a Modern build, two virtual pads
# (BLITZ_VIRTUAL_PADS=2, real controllers left alone), driven through tools/live.sh's live commands and checked in RAM
# (PEEK) and the app's log, with the game's own screenshots (SHOT) as evidence. A throwaway app folder each run, never
# yours.
#
#   tools/coop_season_test.sh            (about 6 minutes; prints PASS/FAIL per check, exit 1 if any failed)
#
#   a. Setting off: PLAY goes straight to the game, humans 1; player 2's START during a play joins nothing.
#   b. Setting on, two pads: Controller Select before the game, player 2 can't go right; both left + A: humans 3,
#      four players 1; player 2's stick moves player 2's man (his player record moves, player 1's doesn't).
#   d. Back on that Controller Select: one player (humans 1), the game goes on.
#   e. Then player 2's controller unplugged (PAD -2): he drops out (humans 1, his man the CPU's, his START handler the
#      join's again); plugged back in (PAD +2), his START joins him again.
#      No player 1 notice for player 2's controller.
#   f. Guide opens no Settings, a Select tap does.
#   Each kickoff (a, b, d) must be in view: the shutters open once it's live (kickoff_seen; RAM and a clip's stills).
#   c. In that one-player game, player 2's START during a play opens Controller Select over the game: right blocked,
#      left + A: humans 3, a "[coop] player 2 joins" line and the toast "Player 2 is in: you'll get your player from the
#      next play", and no man of his in the play he joined in (he gets one as the next play lines up).
#   p. Player 1's controller unplugged (PAD -1): at the pre-game screen only a toast; in a live play the game holds under
#      the notice "Player 1's controller disconnected" (nobody moves); plugged back in (PAD +1) the notice goes and the
#      game's pause menu is up. Unplugged again: Open Settings opens Settings on the Players tab, closing it brings the
#      notice back, Back (Continue) lets the game go on; plugged back in.
#   Toasts and the notice are app UI, not in the game's own screenshots: those shots (*_win.png) are of the window.
#
# TEMPLATE=<app folder> is copied for the art, rosters and paks (default build/appdata2026; saves, save states and
# logs are left out). OUT=<dir> keeps the run (default build/coop_season_test/<time>): data/, live/app.log, shots/.
# BLITZ_APP=<build dir> (default build/app_modern). The window opens small on the built-in display
# (BLITZ_WINDOW_DISPLAY=<index or name part> to change), muted. Not while another New Blitz runs, unless FORCE=1.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TEMPLATE="${TEMPLATE:-$ROOT/build/appdata2026}"
OUT="${OUT:-$ROOT/build/coop_season_test/$(date +%Y%m%d-%H%M%S)}"
export BLITZ_FLAVOUR=2026 BLITZ_APP="${BLITZ_APP:-$ROOT/build/app_modern}" BLITZ_DATA="$OUT/data" BLITZ_LIVE_DIR="$OUT/live"
LIVE="$ROOT/tools/live.sh"
CMDS="$OUT/live/input.txt"
LOG="$OUT/live/app.log"
SHOTS="$OUT/shots"

if pgrep -f BlitzRecompiled > /dev/null && [ "${FORCE:-}" != 1 ]; then
    echo "New Blitz is already running: close it first (or FORCE=1; this test only uses virtual pads)."; exit 1
fi
[ -d "$TEMPLATE" ] || { echo "no app folder to copy at $TEMPLATE (TEMPLATE=<dir>)"; exit 1; }
mkdir -p "$OUT/data" "$SHOTS/raw"
rsync -a --exclude savestates --exclude saves --exclude recordings --exclude replays --exclude dumps --exclude Screenshots \
    --exclude '*.log' --exclude '*.bak' --exclude 'blitz2000.teamplus*' "$(cd "$TEMPLATE" && pwd -P)/" "$OUT/data/"
# Known settings: no intros or hints, Advanced season without its question, NFL, Co-op Season off to start.
python3 - "$OUT/data" <<'EOF'
import json, os, sys
d = sys.argv[1]
def patch(name, values):
    p = os.path.join(d, name)
    j = json.load(open(p)) if os.path.exists(p) else {}
    j.update(values)
    json.dump(j, open(p, "w"), indent=4)
patch("general.json", {"skip_intros": True, "hints": False, "welcomed": True, "launcher_at_start": False,
                       "content_ask_done": True, "setup_season_asked": True, "setup_updates_asked": True,
                       "cloud_ask_never": True, "save_sync": False, "phone_controllers": False})
patch("season.json", {"season_coop": False, "season_mode": "Advanced", "season_ask_skip": True, "league": ""})
EOF

results=()
fails=0
check() {  # check NAME OK DETAIL
    if [ "$2" = 1 ]; then results+=("PASS  $1: $3"); else results+=("FAIL  $1: $3"); fails=$((fails + 1)); fi
}
cmd() { for x in "$@"; do echo "$x" >> "$CMDS"; sleep 0.4; done; }
press() { "$LIVE" press "$@" > /dev/null; }
lines() { wc -l < "$LOG" | tr -d ' '; }
# wait_log PATTERN SECONDS [FROM_LINE]: true once the log (after FROM_LINE) has the pattern
wait_log() {
    local from="${3:-0}" end=$(($(date +%s) + $2))
    while [ "$(date +%s)" -lt "$end" ]; do
        tail -n +"$((from + 1))" "$LOG" | grep -q -- "$1" && return 0
        sleep 0.3
    done
    return 1
}
# peek ADDR COUNT: the words, as the log prints them (lower case hex, space separated)
peek() {
    local n0 a
    n0=$(lines)
    a=$(printf '%08X' "$1")
    echo "PEEK $1 $2" >> "$CMDS"
    for _ in $(seq 1 20); do
        sleep 0.2
        local l
        l=$(tail -n +"$((n0 + 1))" "$LOG" | grep "^\[peek\] $a:" | tail -1)
        [ -n "$l" ] && { echo "${l#*: }" | tr 'A-F' 'a-f'; return 0; }
    done
    echo "?"
}
shot() {  # shot NAME: the game's own screenshot (capture.cpp) as shots/NAME.png
    local before n
    before=$(ls -t "$SHOTS/raw" | head -1)
    echo "SHOT" >> "$CMDS"
    for _ in $(seq 1 30); do
        sleep 0.2
        n=$(ls -t "$SHOTS/raw" | head -1)
        [ -n "$n" ] && [ "$n" != "$before" ] && { sleep 0.3; mv "$SHOTS/raw/$n" "$SHOTS/$1.png"; return 0; }
    done
}
winshot() {  # winshot NAME: the window as it is on screen (the app's toasts and prompts included) as shots/NAME_win.png
    local wid
    wid=$("$ROOT/build/tools/winid" BlitzRecompiled "$(cat "$OUT/live/pid")" 2>/dev/null) && screencapture -x -o -l "$wid" "$SHOTS/$1_win.png"
}
# allpos: every player record's x and z (14 lines), to tell a held game (nothing moves) from a running one
allpos() {
    local i a n0
    n0=$(lines)
    for i in $(seq 0 13); do printf 'PEEK 0x%X 3\n' $((0x802D1590 + i * 0xB98)) >> "$CMDS"; done
    sleep 1
    tail -n +"$((n0 + 1))" "$LOG" | grep '^\[peek\] 802[DE]' | awk '{print $3, $5}'
}
phase() { peek 0x802EA4A8 1; }   # 1 at the line, 2 live, 3 after the whistle
kind() { peek 0x802EA508 1; }    # 0 scrimmage, 1 kickoff
# play_until PHASE SECONDS: press A every ~1.5 s (hint cards, play select, the snap) until the play phase is PHASE on a
# scrimmage play
play_until() {
    local end=$(($(date +%s) + $2)) t=0
    while [ "$(date +%s)" -lt "$end" ]; do
        if [ "$(phase)" = "0000000$1" ] && [ "$(kind)" = "00000000" ]; then return 0; fi
        t=$((t + 1))
        [ $((t % 3)) = 0 ] && echo "A 0.15" >> "$CMDS"
        sleep 0.3
    done
    return 1
}
# The player each controller slot runs: "slot record x y z" lines from the 14 player records (receiver_targets.cpp's
# layout: x y z at +0, the controlling slot at +0xB20), read in one go.
players() {
    local i a n0
    n0=$(lines)
    for i in $(seq 0 13); do
        a=$((0x802D1590 + i * 0xB98))
        printf 'PEEK 0x%X 3\nPEEK 0x%X 1\n' $a $((a + 0xB20)) >> "$CMDS"
    done
    sleep 1.2
    tail -n +"$((n0 + 1))" "$LOG" | grep '^\[peek\] 802[DE]' | python3 -c '
import sys
rows = [l.split() for l in sys.stdin]
for i in range(0, len(rows) - 1, 2):
    xyz, slot = rows[i][2:5], rows[i + 1][2]
    if slot in ("00000000", "00000001"): print(int(slot, 16), i // 2, *xyz)
'
}
# moved: hold player 2's stick for 0.8 s at the line; true if player 2's man moved and player 1's didn't
moved() {
    local before after
    before=$(players)
    echo "P2:STICK ${1:-1,0} 0.8" >> "$CMDS"
    sleep 0.9
    after=$(players)
    python3 - "$before" "$after" <<'EOF'
import struct, sys
def parse(t):
    out = {}
    for l in t.strip().splitlines():
        f = l.split()
        if len(f) < 5: continue
        x, z = (struct.unpack(">f", bytes.fromhex(w))[0] for w in (f[2], f[4]))
        out[int(f[0])] = (int(f[1]), x, z)
    return out
b, a = parse(sys.argv[1]), parse(sys.argv[2])
if 0 not in b or 1 not in b or 0 not in a or 1 not in a: print("no player for slot 0 or 1"); sys.exit(1)
d = lambda s: ((a[s][1] - b[s][1]) ** 2 + (a[s][2] - b[s][2]) ** 2) ** 0.5
same = b[1][0] == a[1][0]
print(f"player 2's man (record {b[1][0]}) moved {d(1):.0f}, player 1's (record {b[0][0]}) {d(0):.0f}")
sys.exit(0 if same and d(1) > 20 and d(0) < 5 else 1)
EOF
}
# kickoff_seen NAME: at the opening kickoff, once it's live, the shutters must be open (plates_on 0x8028BF50 == 0, the
# four plate objects at 0x8028BF68 gone), the way Season leaves them with the setting off. Co-op Season's Controller
# Select once left them open, so the VS screen stayed covered and the game's own open at the first play closed them over
# the kickoff (team, 2026-12-12). Records the stretch from now to the kickoff (RECORD; the clip is kept in data/recordings
# and a strip of stills from it goes to shots/NAME_strip.png) and screenshots the kickoff (shots/NAME.png).
kickoff_seen() {
    local end=$(($(date +%s) + 90)) t=0 live=0
    while [ "$(date +%s)" -lt "$end" ]; do
        if [ "$(phase)" = 00000002 ] && [ "$(kind)" = 00000001 ]; then live=1; break; fi
        t=$((t + 1))
        [ $((t % 5)) = 0 ] && echo "A 0.15" >> "$CMDS"
        sleep 0.3
    done
    sleep 0.5
    shot "$1"
    local p o
    p=$(peek 0x8028BF50 1); o=$(peek 0x8028BF68 4)
    echo "RECORD stop" >> "$CMDS"
    if [ "$live" = 1 ] && [ "$p" = 00000000 ] && [ "$o" = "00000000 00000000 00000000 00000000" ]; then
        echo "kickoff live, shutters open (plates_on $p, plates $o; shots/$1.png)"; return 0
    fi
    echo "kickoff live $live, shutters plates_on $p (0 open, 2 closed), plates $o (shots/$1.png)"; return 1
}
# strip NAME: stills from the newest recording, two a second, in a contact sheet shots/NAME_strip.png
strip() {
    local clip
    sleep 3
    clip=$(ls -t "$OUT/data/recordings/"*.mov "$OUT/data/recordings/"*.mp4 2>/dev/null | head -1)
    [ -n "$clip" ] && command -v ffmpeg > /dev/null && ffmpeg -loglevel error -y -i "$clip" \
        -vf "fps=2,scale=320:-1,tile=6x5" -frames:v 1 "$SHOTS/$1_strip.png" && mv "$clip" "$SHOTS/$1${clip##*/}"
}
finish() {
    "$LIVE" stop > /dev/null 2>&1
    echo
    echo "Co-op Season test ($OUT)"
    for r in "${results[@]}"; do echo "  $r"; done
    echo "  log: $LOG   screenshots: $SHOTS"
    [ "$fails" = 0 ] && echo "ALL PASS" || echo "$fails FAILED"
    [ "$fails" = 0 ]
}
trap '"$LIVE" stop > /dev/null 2>&1' INT TERM

"$LIVE" start BLITZ_VIRTUAL_PADS=2 BLITZ_VIRTUAL_ONLY=1 BLITZ_WINDOW_SIZE=640x480 \
    BLITZ_WINDOW_DISPLAY="${BLITZ_WINDOW_DISPLAY:-Built-in}" BLITZ_SHOTS_DIR="$SHOTS/raw" BLITZ_LIVE_MAX=900 || exit 1
echo "started; to the season menu ..."
wait_log '^\[fps\]' 90 || { check setup 0 "the game didn't start (log: $LOG)"; finish; exit 1; }
sleep 12
press START; sleep 3
press DOWN DOWN A; sleep 3          # Main menu → Season
press A; sleep 5                    # New
press A; sleep 6                    # the first team (Arizona)
n=$(lines); press A; sleep 2        # Play Week
press A                             # Play: the pre-game screen
wait_log 'the pre-game screen' 15 "$n" || { shot setup_failed; check setup 0 "no Season pre-game screen (shots/setup_failed.png)"; finish; exit 1; }
cmd "MARK save pregame"; sleep 2
shot 00_season_week1

# p0. Player 1's controller unplugged at the pre-game screen (no game yet): a toast, no notice
echo "p0. player 1 unplugged at the pre-game screen ..."
n=$(lines); cmd "PAD -1"; sleep 2.2; winshot p0_pregame_toast
t=$(tail -n +"$((n + 1))" "$LOG" | grep -c "\[status\] Player 1's controller disconnected")
nn=$(tail -n +"$((n + 1))" "$LOG" | grep -c "player 1's controller is gone in a game")
cmd "PAD +1"; sleep 1.5
check "p  P1 unplugged at a menu: toast only" "$([ "$t" = 1 ] && [ "$nn" = 0 ] && echo 1)" "toast lines $t, notices $nn (shots/p0_pregame_toast_win.png)"

# a. Setting off
echo "a. setting off ..."
n=$(lines)
cmd "RECORD start 640x480" "PREGAME play"
wait_log '^\[pregame\] play:' 10 "$n"
sleep 5
shot a1_straight_to_vs
cs=$(tail -n +"$((n + 1))" "$LOG" | grep -c '\[coop\]')
h=$(peek 0x802EA418 1)
check "a  off: no Controller Select" "$([ "$cs" = 0 ] && [ "$h" = 00000001 ] && echo 1)" "[coop] lines $cs, humans $h (shots/a1_straight_to_vs.png)"
detail=$(kickoff_seen a1k_kickoff); r=$?; strip a1k
check "a  off: kickoff in view" "$([ $r = 0 ] && echo 1)" "$detail"
if play_until 2 90; then
    press P2:START:0.3; sleep 1.5; shot a2_p2_start_ignored
    press P2:LEFT:0.5 P2:A:0.3; sleep 1
    h=$(peek 0x802EA418 1)
    cs=$(tail -n +"$((n + 1))" "$LOG" | grep -c '\[coop\]')
    check "a  off: START join ignored" "$([ "$cs" = 0 ] && [ "$h" = 00000001 ] && echo 1)" "after player 2's START, LEFT, A in a live play: humans $h (shots/a2_p2_start_ignored.png)"
else
    check "a  off: START join ignored" 0 "no live scrimmage play within 90 s"
fi

# b. Setting on, both left
echo "b. setting on, Controller Select ..."
cmd "CONFIG season season_coop true" "MARK load pregame"; sleep 4
n=$(lines); press A
wait_log 'the pre-game screen' 10 "$n"
n=$(lines); cmd "PREGAME play"
if wait_log '\[coop\] Controller Select for this Season game' 10 "$n"; then
    sleep 1.5; shot b1_controller_select
    press P2:RIGHT:0.5 P2:RIGHT:0.5; sleep 0.5
    pos=$(peek 0x802942B0 4); shot b2_p2_right_blocked
    check "b  on: CPU side closed" "$([ "$(echo "$pos" | cut -d' ' -f2)" = 00000001 ] && echo 1)" "player 2 pushed right twice: positions $pos (1 = middle; shots/b2_p2_right_blocked.png)"
    press LEFT:0.5 P2:LEFT:0.5; sleep 0.5
    pos=$(peek 0x802942B0 4); shot b3_both_left
    cmd "RECORD start 640x480"; sleep 0.5
    press A:0.3
    wait_log '\[coop\] week' 10 "$n"
    sleep 1
    h=$(peek 0x802EA418 1); f=$(peek 0x80283BE8 1)
    check "b  on: both on your team" "$([ "$h" = 00000003 ] && [ "$f" = 00000001 ] && echo 1)" "positions after both left $pos; humans $h, four players $f (shots/b3_both_left.png)"
    sleep 4; shot b3v_vs_screen
    detail=$(kickoff_seen b3k_kickoff); r=$?; strip b3k
    check "b  on: kickoff in view" "$([ $r = 0 ] && echo 1)" "$detail (VS: shots/b3v_vs_screen.png)"
    ok=0; detail="no line-up within 90 s"
    # The first play's rules and hint cards also count as "at the line" (and wait for a press): A, and try again.
    for try in $(seq 1 10); do
        play_until 1 90 || break
        if detail=$(moved 1,0); then ok=1; shot "b4_p2_moved"; break; fi
        echo "A 0.15" >> "$CMDS"; sleep 1.5
    done
    check "b  on: player 2 plays" "$ok" "$detail"

    # e. Player 2's controller unplugged mid-game: he drops out (humans 1, his man back to the CPU, his slot's START
    #    handler the join's again, PRESS START on his bar); plugged back in, START joins him again.
    echo "e. player 2 unplugged ..."
    n=$(lines); cmd "PAD -2"
    if wait_log '\[coop\] player 2.s controller is gone' 60 "$n"; then
        sleep 1.5
        h=$(peek 0x802EA418 1); handler=$(peek 0x802BD0C4 1); men=$(players | awk '$1 == 1' | wc -l | tr -d ' ')
        shot e1_dropped; winshot e1_dropped
        p1n=$(tail -n +"$((n + 1))" "$LOG" | grep -c "player 1's controller is gone\|hold: player 1's notice")
        check "e  unplugged: drops out" "$([ "$h" = 00000001 ] && [ "$handler" = 802496dc ] && [ "$men" = 0 ] && echo 1)" \
            "humans $h, slot 2's START handler $handler (802496dc: join), men player 2 runs: $men (shots/e1_dropped.png)"
        check "e  unplugged: no player 1 notice" "$([ "$p1n" = 0 ] && echo 1)" "player 1 notice lines: $p1n (shots/e1_dropped_win.png)"
        cmd "PAD +2"; sleep 2
        if play_until 2 90; then
            shot e2_live_press_start   # player 2's bar: PRESS START again
            press P2:START:0.3; sleep 1.5; shot e2_start_again
            press P2:LEFT:0.5; sleep 0.3; press P2:A:0.3; sleep 2
            h=$(peek 0x802EA418 1)
            check "e  plugged back: joins again" "$([ "$h" = 00000003 ] && echo 1)" "player 2's START, LEFT, A: humans $h (shots/e2_start_again.png)"
        else
            check "e  plugged back: joins again" 0 "no live scrimmage play within 90 s"
        fi
    else
        shot e1_not_dropped
        check "e  unplugged: drops out" 0 "no [coop] drop line within 60 s; humans $(peek 0x802EA418 1) (shots/e1_not_dropped.png)"
    fi
else
    shot b1_no_controller_select
    check "b  on: Controller Select" 0 "no [coop] Controller Select line (shots/b1_no_controller_select.png)"
fi

# d. Back = one player
echo "d. Back on Controller Select ..."
cmd "MARK load pregame"; sleep 4
n=$(lines); press A
wait_log 'the pre-game screen' 10 "$n"
n=$(lines); cmd "PREGAME play"
if wait_log '\[coop\] Controller Select for this Season game' 10 "$n"; then
    sleep 1.5
    press B:0.3
    wait_log '\[coop\] Controller Select: one player' 10 "$n"; r=$?
    sleep 5; shot d1_back_one_player
    h=$(peek 0x802EA418 1)
    check "d  Back: one player" "$([ $r = 0 ] && [ "$h" = 00000001 ] && echo 1)" "humans $h (shots/d1_back_one_player.png)"
    detail=$(kickoff_seen d1k_kickoff); r=$?
    check "d  Back: kickoff in view" "$([ $r = 0 ] && echo 1)" "$detail"
else
    check "d  Back: one player" 0 "no Controller Select"
fi

# c. START join during that game
echo "c. START join ..."
if play_until 2 120; then
    press P2:START:0.3; sleep 1.5; shot c1_start_opens_controller_select
    press P2:RIGHT:0.5 P2:RIGHT:0.5; sleep 0.3
    pos=$(peek 0x802942B0 4); shot c2_p2_right_blocked
    press P2:LEFT:0.5; sleep 0.3
    pos2=$(peek 0x802942B0 4); shot c3_p2_left
    n=$(lines); press P2:A:0.3; sleep 0.6; winshot c3t_join_toast
    ph=$(phase); men=$(players | awk '$1 == 1' | wc -l | tr -d ' '); ph2=$(phase)
    jl=$(tail -n +"$((n + 1))" "$LOG" | grep -c '\[coop\] player 2 joins')
    jt=$(tail -n +"$((n + 1))" "$LOG" | grep -c "\[status\] Player 2 is in: you'll get your player from the next play")
    check "c  START join: log + toast" "$([ "$jl" = 1 ] && [ "$jt" = 1 ] && echo 1)" "join lines $jl, toasts $jt (shots/c3t_join_toast_win.png)"
    check "c  START join: man from the next play" "$([ "$men" = 0 ] && [ "$ph" != 00000001 ] && [ "$ph2" != 00000001 ] && echo 1)" \
        "right after the join (play phase $ph → $ph2: 2 live, 3 after the whistle), men player 2 runs: $men"
    sleep 1
    h=$(peek 0x802EA418 1); f=$(peek 0x80283BE8 1)
    blocked=$([ "$(echo "$pos" | cut -d' ' -f2)" = 00000001 ] && echo 1)
    check "c  START join: right closed" "$blocked" "player 2 pushed right twice: positions $pos (shots/c2_p2_right_blocked.png)"
    check "c  START join: your team" "$([ "$h" = 00000003 ] && [ "$f" = 00000001 ] && echo 1)" "then left ($pos2) and A: humans $h, four players $f (shots/c3_p2_left.png)"
    ok=0; detail="no line-up within 90 s"
    for try in $(seq 1 10); do
        play_until 1 90 || break
        if detail=$(moved -1,0); then ok=1; shot "c4_p2_moved"; break; fi
        echo "A 0.15" >> "$CMDS"; sleep 1.5
    done
    check "c  START join: player 2 plays" "$ok" "$detail"
else
    check "c  START join" 0 "no live scrimmage play within 120 s"
fi
# p. Player 1's controller unplugged in a game (that one: player 1 and the joined player 2 against the CPU)
echo "p. player 1 unplugged in a play ..."
if play_until 2 90; then
    n=$(lines); cmd "PAD -1"
    if wait_log "player 1's controller is gone in a game" 10 "$n"; then
        sleep 1; winshot p1_notice
        a1=$(allpos); sleep 1.5; a2=$(allpos)
        held=$(tail -n +"$((n + 1))" "$LOG" | grep -c "hold: player 1's notice up")
        still=$([ "$(echo "$a1" | wc -l | tr -d ' ')" = 14 ] && [ "$a1" = "$a2" ] && echo 1)
        check "p  P1 unplugged in a play: notice, game held" "$([ "$held" -ge 1 ] && [ "$still" = 1 ] && echo 1)" \
            "hold lines $held, nothing moved over 1.5 s: ${still:-no} (shots/p1_notice_win.png)"
        n=$(lines); cmd "PAD +1"
        wait_log "player 1's notice closed: player 1 has a controller again" 5 "$n"; r=$?
        sleep 1.5; winshot p2_back_pause_menu
        rel=$(tail -n +"$((n + 1))" "$LOG" | grep -c "hold: Settings (or the notice) closed, the game carries on")
        check "p  P1 plugged back: notice gone" "$([ $r = 0 ] && [ "$rel" -ge 1 ] && echo 1)" "closed $([ $r = 0 ] && echo yes || echo no), hold let go $rel (shots/p2_back_pause_menu_win.png: the game's pause menu)"
        press START:0.2; sleep 2
        # Again: Open Settings, then Settings closed with port 1 still empty brings the notice back; Back lets the game go on.
        play_until 2 60
        n=$(lines); cmd "PAD -1"
        wait_log "player 1's controller is gone in a game" 10 "$n"
        sleep 1; press P2:A:0.2
        wait_log "player 1's notice: Settings → Players" 5 "$n"; r1=$?
        sleep 1.5
        # A copied app folder's queued league prompt ("Play CFP 2026 Challenge now?") comes up with Settings: Not Now.
        if tail -n +"$((n + 1))" "$LOG" | grep -q '^\[league\] prompt: '; then press P2:B:0.2; sleep 1; fi
        winshot p3_settings_players
        press P2:SELECT:0.2; sleep 2   # a Select tap closes Settings
        again=$(tail -n +"$((n + 1))" "$LOG" | grep -c "player 1's controller is gone in a game")
        winshot p4_notice_again
        press P2:B:0.2; sleep 1.5
        back=$(tail -n +"$((n + 1))" "$LOG" | grep -c "player 1's notice: Back")
        rel=$(tail -n +"$((n + 1))" "$LOG" | grep -c "hold: Settings (or the notice) closed, the game carries on")
        winshot p5_after_back
        check "p  notice: Settings, back, Continue" "$([ $r1 = 0 ] && [ "$again" = 2 ] && [ "$back" = 1 ] && [ "$rel" -ge 1 ] && echo 1)" \
            "Settings → Players $([ $r1 = 0 ] && echo yes || echo no), notices $again (2: back after Settings), Back $back, hold let go $rel (shots/p3_settings_players_win.png, p4_notice_again_win.png)"
        cmd "PAD +1"; sleep 1.5
    else
        winshot p1_no_notice
        check "p  P1 unplugged in a play: notice, game held" 0 "no notice line within 10 s (shots/p1_no_notice_win.png)"
        cmd "PAD +1"
    fi
else
    check "p  P1 unplugged in a play" 0 "no live scrimmage play within 90 s"
fi

# f. The Guide button (PS / Xbox / Home) opens nothing since 2026-12-12 (held, it turns a DualSense off); a Select tap
#    still opens Settings. Last, and left open: in a copied app folder, Settings coming up also shows any queued league
#    prompt ("Play CFP 2026 Challenge now?"), which would take a later A.
echo "f. Guide and Select ..."
n=$(lines); press GUIDE:0.3; sleep 2
g=$(tail -n +"$((n + 1))" "$LOG" | grep -c 'Settings up')
press SELECT:0.2; sleep 2
sel=$(tail -n +"$((n + 1))" "$LOG" | grep -c 'Settings up')
check "f  Guide: no menu; Select: menu" "$([ "$g" = 0 ] && [ "$sel" -ge 1 ] && echo 1)" "Settings up after Guide: $g, after a Select tap: $sel"

finish
