#!/bin/bash
# kwin_wayland virtual desktops test (stage F2): KWin's ScreenDesktops on two
# headless outputs (4 desktops, per monitor, the defaults): Ctrl+F<n> on the
# output under the pointer, Win+Alt+F<n> sends the active window, Win+Tab
# walks, the window menu's To Desktop (All Desktops too), a window dragged
# to the other output takes its desktop.  The requirements of decorations.sh.
#
#   desktops.sh KWIN_WAYLAND WLTEST OUTDIR
set -u
KWL=$1 WLTEST=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwd.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY
rm -f "$OUT"/*.png "$OUT"/wltest*.out "$OUT"/kwl.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
geom() {
  local l
  l=$(grep -E "KWL: (MAP|GEOM) $1 " "$OUT/kwl.log" | tail -1 | awk '{print $4, $5}')
  X=${l%%,*}; l=${l#*,}; Y=${l%% *}; l=${l#* }; WW=${l%x*}; WH=${l#*x}
}

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "two outputs" "[ \$(grep -c 'KWL: OUTPUT HEADLESS' '$OUT/kwl.log') -eq 2 ]"
check "4 desktops, per monitor (KWin's defaults)" "waitfor '$OUT/kwl.log' 'KWL: DESKTOPS 4 per monitor'"

c move 640 360
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "a window maps on the first output" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 1'"
sleep 0.5

c key ctrl+F2
check "Ctrl+F2 shows desktop 2 on the output under the pointer" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 2'"
check "the window (desktop 1) is hidden" "[ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 0' ]"
c key ctrl+F1
check "Ctrl+F1: back, the window is shown" "[ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"

c key super+alt+F3
check "Win+Alt+F3 sends the active window to desktop 3" "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 3' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 0' ]"
c key ctrl+F3
check "Ctrl+F3 shows it and gives it the focus" "[ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ] && [ \"\$(last 'KWL: FOCUS')\" = 'KWL: FOCUS 1' ]"

# ---- per monitor: the second output switches alone
c move 1920 360; c key ctrl+F2
check "on the second output Ctrl+F2 switches only that one" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 1 2' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"
c key super+Tab
check "Win+Tab walks to the next desktop (3)" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 1 3'"
c key super+shift+Tab
check "Win+Shift+Tab back (2)" "[ \"\$(last 'KWL: DESKTOP 1 ')\" = 'KWL: DESKTOP 1 2' ]"

# ---- To Desktop in the window menu
c move 640 360; c key alt+F3; c key d; c key a
check "To Desktop > All Desktops" "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 -1'"
c key ctrl+F4
check "a window on all desktops stays shown" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 4' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"
c key alt+F3; c key d; c key 4
check "To Desktop > 4 (the one shown)" "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 4'"

# ---- dragged to the other output: it takes that output's desktop (2)
geom 1
c keydown alt; c move $((X + 100)) $((Y + 100)); c press left
c move $((X + 700)) $((Y + 100)); c move $((X + 1300)) $((Y + 100)); c release left; c keyup alt
check "dragged to the second output, it takes its desktop (2)" "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 2' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
