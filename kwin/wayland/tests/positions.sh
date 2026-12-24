#!/bin/bash
# kwin_wayland positions test (stage F2, kde3-shell v2): the position an
# application asks for (X11: USPosition) and pos()/geometry() as on X11,
# with KWin's frame (kwin3_plastik: 4/29/4/4), headless.  Same requirements
# as decorations.sh (a Qt with the Wayland back end and the internal
# platform first in LD_LIBRARY_PATH, KDEDIRS with the plugin).
#
#   positions.sh KWIN_WAYLAND WLTEST OUTDIR
set -u
KWL=$1 WLTEST=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwq.XXXXXX")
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
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "the decoration plugin loads" "waitfor '$OUT/kwl.log' 'KWL: DECORATIONS'"

# ---- a position chosen by the application before it shows the window
c exec "WLTEST_POS=100,80 WLTEST_MOVE=2500:400,300 QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "the window maps" "waitfor '$OUT/kwl.log' 'KWL: MAP 1 '"
check "placed where the application asked (frame at 100,80)" "grep -q 'KWL: PLACE 1 100,80 (application)' '$OUT/kwl.log'"
check "the client area inside KWin's frame (104,109)" "grep -q 'KWL: MAP 1 104,109 ' '$OUT/kwl.log'"
check "Qt: pos() is the frame's, geometry() the client's (as X11)" "waitfor '$OUT/wltest1.out' '^POS: 100,80 GEO: 104,109$'"
shot 01-placed

# ---- move() of the shown window
check "move() of a shown window moves its frame" "waitfor '$OUT/kwl.log' 'KWL: MOVED 1 400,300 \(application\)'"
check "Qt follows: pos() 400,300, geometry() 404,329" "waitfor '$OUT/wltest1.out' '^POS: 400,300 GEO: 404,329$'"

# ---- the user moves it: Qt learns the new position (ConfigureNotify)
c move 600 312; c press left; c move 604 314; c move 650 340; c move 700 362; c release left
check "a title bar drag moves it by (100,50)" "waitfor '$OUT/kwl.log' 'KWL: GEOM 1 504,379 '"
check "Qt learns the position the user gave it" "waitfor '$OUT/wltest1.out' '^POS: 500,350 GEO: 504,379$'"

# ---- a dialog (QMessageBox: Qt centres it on its parent and moves it)
c click 519 393; W=1.5 c click 540 418
check "File > Open shows a modal dialog" "waitfor '$OUT/kwl.log' 'KWL: MAP 2 .*title=Open'"
D=$(grep 'KWL: PLACE 2 ' "$OUT/kwl.log" | awk '{print $4}')
DX=${D%,*}; DY=${D#*,}
L=$(grep 'KWL: MAP 2 ' "$OUT/kwl.log" | awk '{print $5}'); DW=$((${L%x*} + 8)); DH=$((${L#*x} + 33))
# the main window's frame: 500,350 568x453
check "the dialog is centred on its main window" \
  "[ \$(( DX + DW / 2 - (500 + 284) )) -ge -2 ] && [ \$(( DX + DW / 2 - (500 + 284) )) -le 2 ] && [ \$(( DY + DH / 2 - (350 + 226) )) -ge -2 ] && [ \$(( DY + DH / 2 - (350 + 226) )) -le 2 ]"
shot 02-dialog
c key Return
check "the dialog closes" "waitfor '$OUT/wltest1.out' '^DIALOG: closed'"

# ---- a window without a position: centred, inside the output
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest2.out 2>&1"
check "a window without a position is placed by KWin" "waitfor '$OUT/kwl.log' 'KWL: MAP 3 ' && ! grep -q 'KWL: PLACE 3 .*(application)' '$OUT/kwl.log'"
check "its frame is centred on the output (1280x720)" "grep -q 'KWL: MAP 3 360,162 ' '$OUT/kwl.log'"
check "Qt knows its frame there too" "waitfor '$OUT/wltest2.out' '^POS: 356,133 GEO: 360,162$'"

# ---- a modal dialog without a parent (KDE's message boxes of KDialogQueue):
# its main window becomes its parent (X11: QDialog::show()'s transient-for
# hint; on Wayland that X call crashed kicker)
c exec "WLTEST_ORPHAN_DIALOG=1500 QT3_PLATFORM=wayland $WLTEST > $OUT/wltest3.out 2>&1"
check "a modal dialog without a parent maps" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*title=Orphan'"
O=$(grep -E 'KWL: MAP [0-9]+ .*title=Orphan' "$OUT/kwl.log" | awk '{print $3}')
M=$(grep -E 'KWL: MAP [0-9]+ ' "$OUT/kwl.log" | awk -v o="$O" '$3 < o {m = $3} END {print m}')
check "its parent is the application's main window ($M)" "grep -q 'KWL: PARENT $O $M\$' '$OUT/kwl.log'"
c key Return
check "it closes" "waitfor '$OUT/wltest3.out' '^DIALOG: closed'"

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
