#!/bin/bash
# kwin_wayland window menu test (stage F2): KWin's window operations menu
# (right button on the title bar, Alt+F3), the keyboard of KWin's own
# windows, the menu's Move/Resize (Alt+F7/Alt+F8: no button, a click or
# Return ends, Escape cancels), keep above.  Headless; the requirements of
# decorations.sh.
#
#   windowmenu.sh KWIN_WAYLAND WLTEST OUTDIR
set -u
KWL=$1 WLTEST=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwm.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY
rm -f "$OUT"/*.png "$OUT"/wltest*.out "$OUT"/kwl.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.5}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
count() { grep -cE "$1" "$OUT/kwl.log"; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
geom() {
  local l
  l=$(grep -E "KWL: (MAP|GEOM) $1 " "$OUT/kwl.log" | tail -1 | awk '{print $4, $5}')
  X=${l%%,*}; l=${l#*,}; Y=${l%% *}; l=${l#* }; WW=${l%x*}; WH=${l#*x}
}

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "a decorated window maps" "waitfor '$OUT/kwl.log' 'KWL: MAP 1 ' && waitfor '$OUT/kwl.log' 'KWL: INTERNAL MAP'"
sleep 0.5
geom 1

# ---- the right button on the title bar
c click $((X + 140)) $((Y - 14)) right
check "the right button on the title opens the window menu" "waitfor '$OUT/kwl.log' 'KWL: WINDOWMENU 1 ' && waitfor '$OUT/kwl.log' 'KWL: INTERNAL MAP [0-9]* popup'"
shot 01-menu
c key Escape
check "Escape closes it, nothing done" "waitfor '$OUT/kwl.log' 'KWL: INTERNAL UNMAP' && [ \$(count 'operation') -eq 0 ]"
check "the client got none of the menu's keys" "! grep -q 'Escape' '$OUT/wltest1.out'"

# ---- an item by the mouse, an item by its accelerator
c click $((X + 140)) $((Y - 14)) right
M=$(grep 'KWL: INTERNAL MAP [0-9]* popup ' "$OUT/kwl.log" | tail -1 | awk '{print $6, $7}' | tr ',x' '  ')
set -- $M
# items (KWin's order): Advanced, To Desktop (more than one desktop), Move,
# Resize, Minimize, Maximize, -, Close: seven rows, a separator and the
# frame (Plastik with Sans Serif 10: 22 px a row)
IH=$(( $4 / 7 ))
c click $(( $1 + 40 )) $(( $2 + 2 + 5 * IH + IH / 2 ))
check "Maximize from the menu (mouse)" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 1'"
c key alt+F3
check "Alt+F3 opens the menu" "waitfor '$OUT/kwl.log' 'KWL: WINDOWMENU 1 0,25'"
c key x
check "x (Ma&ximize) restores the window" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 0'"
sleep 0.5

# ---- Move from the menu: the pointer moves the window, a click ends
geom 1; OX=$X; OY=$Y
c move 640 360; c key alt+F3; c key m
check "Move from the menu starts a move without a button" "waitfor '$OUT/kwl.log' 'KWL: MOVING 1 \(keyboard\)'"
c move 700 390; c move 740 420; c click 740 420
check "a click ends it, the window moved by (100,60)" "waitfor '$OUT/kwl.log' 'KWL: GEOM 1 $((OX + 100)),$((OY + 60)) '"
check "the click does not reach the client" "! grep -q '^CLICK' '$OUT/wltest1.out'"

# ---- Resize (Alt+F8) cancelled by Escape
geom 1; OX=$X; OY=$Y; OW=$WW; OH=$WH
c key alt+F8
check "Alt+F8 starts a resize" "waitfor '$OUT/kwl.log' 'KWL: RESIZING 1 \(keyboard\)'"
c move 780 450; W=0.8 c move 800 470
c key Escape
check "Escape puts the window back as it was" "waitfor '$OUT/kwl.log' 'KWL: GEOM 1 $OX,$OY ${OW}x${OH}' "
sleep 0.8
check "and the client has its size again" "[ \"\$(grep '^RESIZE:' $OUT/wltest1.out | tail -1)\" = 'RESIZE: ${OW}x${OH}' ]"

# ---- Keep Above (Advanced submenu), then another window under it
c key alt+F3; c key v; c key a
check "Advanced > Keep Above Others" "waitfor '$OUT/kwl.log' 'KWL: KEEPABOVE 1 1'"
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest2.out 2>&1"
check "a second window maps and takes the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 2'"
sleep 0.8
geom 1; X1=$X; Y1=$Y
# a point inside window 1 that window 2 covers too: window 1 must be on top
geom 2
PX=$(( (X1 > X ? X1 : X) + 30 )); PY=$(( (Y1 > Y ? Y1 : Y) + 120 ))
c click $PX $PY
check "the window kept above stays above the new one" "[ \"\$(grep 'KWL: FOCUS' $OUT/kwl.log | tail -1)\" = 'KWL: FOCUS 1' ]"
shot 02-above
c key alt+F3; c key v; c key a
check "and Keep Above off again" "waitfor '$OUT/kwl.log' 'KWL: KEEPABOVE 1 0'"

# ---- Close from the menu
c key alt+F3; c key c
check "Close from the menu" "waitfor '$OUT/kwl.log' 'KWL: UNMAP 1'"

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
