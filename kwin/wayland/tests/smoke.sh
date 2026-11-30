#!/bin/bash
# kwin_wayland smoke test (stage F0): a headless compositor (pixman), the
# Qt 3 wltest client (kde3-qt, branch runtime-platform-2) natively on
# Wayland, input through the compositor's test driver (KWIN_WAYLAND_CONTROL).
#
#   smoke.sh KWIN_WAYLAND WLTEST OUTDIR
#
# OUTDIR gets the screenshots, kwl.log (the compositor's KWL: lines) and
# wltest*.out (what the clients saw).  Exit 0 when every check passes.
set -u
KWL=$1 WLTEST=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwl.XXXXXX")
mkfifo "$RUN/ctl"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
unset DISPLAY WAYLAND_DISPLAY
rm -f "$OUT"/*.png "$OUT"/wltest*.out "$OUT"/kwl.log
# the clients draw their own frames here (KWin's decorations: decorations.sh)
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 KWIN_WAYLAND_TEST_INTERNAL=1 \
  KWIN_WAYLAND_NO_DECORATIONS=1 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
c() { echo "$*" > "$RUN/ctl"; sleep "${W:-0.4}"; }
# waits until FILE has a line matching REGEX (5 s)
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
# the geometry of window ID from the last MAP/GEOM line: sets X Y WW WH
geom() {
  local l
  l=$(grep -E "KWL: (MAP|GEOM) $1 " "$OUT/kwl.log" | tail -1 | awk '{print $4, $5}')
  X=${l%%,*}; l=${l#*,}; Y=${l%% *}; l=${l#* }; WW=${l%x*}; WH=${l#*x}
}

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "a headless output" "grep -q 'KWL: OUTPUT HEADLESS-1' '$OUT/kwl.log'"

# ---- one client: maps, gets the focus, types, clicks, menus
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "wltest maps" "waitfor '$OUT/kwl.log' 'KWL: MAP 1 .*title=Qt 3 pe Wayland'"
check "wltest gets the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 1' && waitfor '$OUT/wltest1.out' '^ACTIVE: 1'"
geom 1
# the client's widgets are relative to its top-level widget, inside its own
# frame (GEOM: frame LEFT TOP W H)
FL=$(awk '/^GEOM: frame/{print $3}' "$OUT/wltest1.out"); FT=$(awk '/^GEOM: frame/{print $4}' "$OUT/wltest1.out")
wpos() { # widget name -> its centre in layout coordinates: PX PY
  local g; g=$(grep -E "^GEOM: $1 " "$OUT/wltest1.out" | tail -1)
  set -- $g
  PX=$((X + FL + $3 + $5 / 2)); PY=$((Y + FT + $4 + $6 / 2))
}
shot 01-mapped
check "placed inside the output" "[ $X -ge 0 ] && [ $Y -ge 0 ] && [ $((X + WW)) -le 1920 ]"

wpos edit; c click $PX $PY
W=0.8 c type "Factură ăâîșț ĂÂÎȘȚ"
check "typing Romanian text (ro layout)" "waitfor '$OUT/wltest1.out' '^TEXT: Factură ăâîșț ĂÂÎȘȚ$'"
wpos add; c click $PX $PY
check "a click on a button" "waitfor '$OUT/wltest1.out' '^CLICK: add'"
shot 02-typed

# File menu (an xdg_popup)
c click $((X + FL + 15)) $((Y + FT + 14))
sleep 0.5; shot 03-menu
c key Escape
check "the menu opens and closes (client alive)" "kill -0 \$(pgrep -f -n '$WLTEST') 2>/dev/null"

# ---- Alt + left button drag moves the window
geom 1; OX=$X; OY=$Y
c keydown alt; c move $((X + 200)) $((Y + 200)); c press left
c move $((X + 300)) $((Y + 260)); c release left; c keyup alt
geom 1
check "Alt+drag moves by (100,60)" "[ $X -eq $((OX + 100)) ] && [ $Y -eq $((OY + 60)) ]"

# ---- Alt + right button drag resizes (the bottom-right quarter: that corner)
OW=$WW; OH=$WH
c keydown alt; c move $((X + WW - 30)) $((Y + WH - 30)); c press right
c move $((X + WW + 50)) $((Y + WH + 40)); W=0.8 c release right; c keyup alt
sleep 0.5
check "Alt+right drag resizes the client" "grep -q '^RESIZE: $((OW - 8 + 80))x$((OH - FT - 4 + 70))' '$OUT/wltest1.out'"
shot 04-moved-resized

# ---- a second client, Alt+Tab, Alt+F4
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest2.out 2>&1"
check "a second client maps and takes the focus" "waitfor '$OUT/kwl.log' 'KWL: MAP 2 ' && waitfor '$OUT/kwl.log' 'KWL: FOCUS 2'"
check "the first one is deactivated" "waitfor '$OUT/wltest1.out' '^ACTIVE: 0'"
geom 1; P1="$X,$Y"; geom 2
check "not placed on top of the first" "[ '$X,$Y' != '$P1' ]"
shot 05-two
c key alt+Tab
check "Alt+Tab focuses the other window" "[ \"\$(grep 'KWL: FOCUS' $OUT/kwl.log | tail -1)\" = 'KWL: FOCUS 1' ]"
c key alt+F4
check "Alt+F4 closes the active window" "waitfor '$OUT/kwl.log' 'KWL: UNMAP 1'"
check "the other window gets the focus" "[ \"\$(grep 'KWL: FOCUS' $OUT/kwl.log | tail -1)\" = 'KWL: FOCUS 2' ]"

# ---- maximize through the client's own frame (double click on its title)
geom 2
c click $((X + WW / 2)) $((Y + 10)); W=0.05 c click $((X + WW / 2)) $((Y + 10))
check "maximize request (double click on the title)" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 2 1'"
sleep 0.5
check "the client takes the output's size" "grep -qE '^RESIZE: (1280|1272)x' '$OUT/wltest2.out'"
shot 06-maximized

# ---- KWin's own Qt windows (Qt's internal platform: a kde3-qt with the
# Wayland back end, e.g. LD_LIBRARY_PATH=.../build/qt3-runtime/lib)
if grep -q 'KWL: NOTE Qt has no internal platform' "$OUT/kwl.log"; then
  echo "SKIP internal windows (this Qt has no internal platform)"
else
  check "KWin's test window maps" "grep -q 'KWL: INTERNAL MAP [0-9]* 20,20 ' '$OUT/kwl.log'"
  c click 150 78
  check "a click on its button" "waitfor '$OUT/kwl.log' 'KWL: INTERNAL CLICK'"
  check "its popup menu maps" "waitfor '$OUT/kwl.log' 'KWL: INTERNAL MAP [0-9]* popup '"
  shot 07-internal-menu
  M=$(grep 'KWL: INTERNAL MAP [0-9]* popup ' "$OUT/kwl.log" | tail -1 | awk '{print $6, $7}' | tr ',x' '  ')
  set -- $M
  c click $(( $1 + 30 )) $(( $2 + $4 * 5 / 6 ))
  check "the third menu item is chosen" "waitfor '$OUT/kwl.log' 'KWL: INTERNAL MENU 3'"
  N=$(grep -c 'KWL: INTERNAL UNMAP' "$OUT/kwl.log")
  c click 150 78; c click 1100 650
  check "a click outside closes the menu, nothing chosen" \
    "[ \$(grep -c 'KWL: INTERNAL UNMAP' '$OUT/kwl.log') -gt $N ] && [ \$(grep -c 'KWL: INTERNAL MENU' '$OUT/kwl.log') -eq 1 ]"
fi

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
