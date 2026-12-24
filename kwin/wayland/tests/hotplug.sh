#!/bin/bash
# kwin_wayland: monitors plugged in, unplugged and plugged in again at run
# time (headless outputs added and removed by the control fifo: "output add
# WxH ID", "output remove NAME"; ID stands for the EDID identity a monitor
# has again when it comes back).  KWin's ScreenHome as on X11: the windows
# of an output gone go to the first output left, at the same place relative
# to it, maximized there if they were, and go back home when it returns,
# unless the user moved them meanwhile; zero outputs move nothing.  Qt sees
# the outputs as QDesktopWidget's screens (resized()), kdelibs as
# KWinModule::screenDesktops(), through kwl_wmclient (tests/wmclient.cpp).
#
#   hotplug.sh KWIN_WAYLAND WLTEST KWL_WMCLIENT OUTDIR
set -u
KWL=$1 WLTEST=$2 WMC=$3 OUT=$4
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/khp.XXXXXX")
mkfifo "$RUN/ctl" "$RUN/wm"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER
rm -f "$OUT"/*.png "$OUT"/*.out "$OUT"/*.log "$OUT"/wm.err
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'exec 3>&- 2>/dev/null; kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
SAPI=0
scheck() { if [ $SAPI = 1 ]; then check "$@"; else echo "SKIP $1 (kdelibs without KWinModule::screenDesktops())"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
w() { echo "$*" >&3; sleep "${W:-0.4}"; }
# a new listing (also from a subshell: counted in wm.out)
list() {
  local n=$(( $(grep -c '^WM: END' "$OUT/wm.out") + 1 )); echo list >&3
  for _ in $(seq 50); do [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $n ] && break; sleep 0.1; done
  awk -v n=$n '/^WM: END/ {k++} k == n - 1 && !/^WM: END/' "$OUT/wm.out" > "$OUT/list.out"
  [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $n ]
}
win() { grep -E "^WM: WIN $1 " "$OUT/list.out"; }
root() { grep -qE "^WM: $1" "$OUT/list.out"; }
seen() { waitfor "$OUT/wm.out" "$1"; }
# the client's QDesktopWidget now (WM: QSCREENS WxH n x,y wxh...)
qscreens() { M=$(grep -c '^WM: QSCREENS' "$OUT/wm.out"); echo qscreens >&3
  for _ in $(seq 30); do [ "$(grep -c '^WM: QSCREENS' "$OUT/wm.out")" -gt $M ] && break; sleep 0.1; done
  grep '^WM: QSCREENS' "$OUT/wm.out" | tail -1 | grep -qx "WM: QSCREENS $1"; }
# geom of window $1 in a new listing: x,y wxh
geom() { list && win "$1" | sed 's/.* geom=\([-0-9]*,[-0-9]*\) \([0-9]*x[0-9]*\) .*/\1 \2/'; }
xof() { geom "$1" | cut -d, -f1; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "one output" "[ \$(grep -c 'KWL: OUTPUT HEADLESS' '$OUT/kwl.log') -eq 1 ]"
c move 640 360
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "a window (1) maps on it" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 1\$'"
exec 3<> "$RUN/wm"
c exec "QT3_PLATFORM=wayland $WMC < $RUN/wm > $OUT/wm.out 2> $OUT/wm.err"
check "the client starts" "seen 'WM: READY 1 windows'"
seen 'WM: SCREENAPI 1' && SAPI=1
check "Qt: one screen, the output" "qscreens '1280x720 1 0,0 1280x720'"
X1=$(xof 1)

# ---- plugged in
c output add 1280x720 MON2
check "a second output, right of the first" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT HEADLESS-2 1280x720' && waitfor '$OUT/kwl.log' 'KWL: LAYOUT HEADLESS-2 1280,0 1280x720'"
check "Qt: QDesktopWidget::resized(), two screens, the desktop widget over both" \
  "seen 'WM: QRESIZED' && qscreens '2560x720 2 0,0 1280x720 1280,0 1280x720'"
scheck "kdelibs: screenDesktops() lists both" "seen 'WM: SCREENSCHANGED' && list && root 'SCREENS 0,0 1280x720=1 1280,0 1280x720=1$'"
c move 1920 360
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest2.out 2>&1"
check "a window (2) maps on the new output" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 2\$' && [ \$(xof 2) -ge 1280 ]"
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest3.out 2>&1"
check "another one (3), maximized there" \
  "waitfor '$OUT/kwl.log' 'KWL: FOCUS 3\$' && W=1 w states 3 set max && waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 3 1' && [ \$(xof 3) -ge 1280 ]"
sleep 1
G2=$(geom 2); G3=$(geom 3)
shot two

# ---- unplugged
c output remove HEADLESS-2
check "the output goes" "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-2'"
check "its windows go to the first output, at the same place relative to it" \
  "waitfor '$OUT/kwl.log' 'KWL: LEFTOUTPUT 2 MON2' && [ \"\$(geom 2)\" = \"\$(( \${G2%%,*} - 1280 )),\${G2#*,}\" ]"
check "the maximized one stays maximized there" \
  "waitfor '$OUT/kwl.log' 'KWL: LEFTOUTPUT 3 MON2' && sleep 0.5 && [ \"\$(geom 3)\" = \"\$(( \${G3%%,*} - 1280 )),\${G3#*,}\" ]"
check "the first output's window stays" "[ \$(xof 1) -eq $X1 ]"
check "Qt: one screen again" "qscreens '1280x720 1 0,0 1280x720'"
scheck "kdelibs: screenDesktops() follows" "list && root 'SCREENS 0,0 1280x720=1$'"
shot one

# ---- plugged in again: the windows go home
c output add 1280x720 MON2
check "back: the windows go home" \
  "waitfor '$OUT/kwl.log' 'KWL: HOME 2 MON2' && waitfor '$OUT/kwl.log' 'KWL: HOME 3 MON2' && sleep 0.5 && [ \"\$(geom 2)\" = '$G2' ] && [ \"\$(geom 3)\" = '$G3' ]"
check "Qt: two screens again" "qscreens '2560x720 2 0,0 1280x720 1280,0 1280x720'"

# ---- unplugged, a window moved by the user meanwhile: it stays
c output remove HEADLESS-3
check "unplugged again" "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-3' && [ \$(grep -c 'KWL: LEFTOUTPUT 2 MON2' '$OUT/kwl.log') -eq 2 ]"
w activate 2
c key alt+F7; c key Left; c key Left; c key Return
check "the user moves window 2" "waitfor '$OUT/kwl.log' 'KWL: GEOM 2 '"
M2=$(geom 2)
c output add 1280x720 MON2
check "back: the moved window stays, the other goes home" \
  "waitfor '$OUT/kwl.log' 'KWL: HOMEFORGOTTEN 2' && [ \$(grep -c 'KWL: HOME 3 MON2' '$OUT/kwl.log') -eq 2 ] && sleep 0.5 && [ \"\$(geom 2)\" = '$M2' ] && [ \"\$(geom 3)\" = '$G3' ]"

# ---- zero outputs (a lid closed), then another monitor
c output remove HEADLESS-4
sleep 1
Q=$(grep -c '^WM: QRESIZED' "$OUT/wm.out")
c output remove HEADLESS-1
check "no output: nothing moves" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-1' && sleep 0.5 && ! sed -n '/OUTPUT GONE HEADLESS-1/,\$p' '$OUT/kwl.log' | grep -qE 'LEFTOUTPUT|OUTPUTMOVE|HOME'"
check "Qt keeps the last screens" "[ \$(grep -c '^WM: QRESIZED' '$OUT/wm.out') -eq $Q ] && qscreens '1280x720 1 0,0 1280x720'"
c output add 1920x1080 OTHER
check "another monitor: the windows go there" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT HEADLESS-5 1920x1080' && waitfor '$OUT/kwl.log' 'KWL: LEFTOUTPUT 1 HEADLESS-1' && sleep 0.5 && list && win 1 | grep -q 'vis=1' && win 2 | grep -q 'vis=1' && win 3 | grep -q 'vis=1'"
check "Qt: its screen" "qscreens '1920x1080 1 0,0 1920x1080'"
c move 960 540
shot other

w quit
c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
[ -s "$OUT/wm.err" ] && { echo "--- wm.err"; cat "$OUT/wm.err"; }
echo "FAILS: $FAILS"
exit $((FAILS != 0))
