#!/bin/bash
# kwin_wayland decorations test (stage F1): KWin's decoration plugin
# (kwin3_plastik, from a fresh KDEHOME) around the Qt 3 wltest client,
# headless.  Needs a Qt with the internal platform and the Wayland back end
# (kde3-qt runtime-platform) first in LD_LIBRARY_PATH, and KDEDIRS with
# the plugin (lib/kde3/kwin3_plastik.so).
#
#   decorations.sh KWIN_WAYLAND WLTEST OUTDIR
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
# the client's geometry of window ID (last MAP/GEOM): X Y WW WH
geom() {
  local l
  l=$(grep -E "KWL: (MAP|GEOM) $1 " "$OUT/kwl.log" | tail -1 | awk '{print $4, $5}')
  X=${l%%,*}; l=${l#*,}; Y=${l%% *}; l=${l#* }; WW=${l%x*}; WH=${l#*x}
}
# a pixel of a screenshot: R G B
pixel() { python3 -I -c "from PIL import Image; print(*Image.open('$1').convert('RGB').getpixel(($2, $3)))"; }
lastresize() { grep '^RESIZE:' "$1" | tail -1 | awk '{print $2}'; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "the decoration plugin loads (kwin3_plastik)" "waitfor '$OUT/kwl.log' 'KWL: DECORATIONS kwin3_plastik'"

c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "wltest maps" "waitfor '$OUT/kwl.log' 'KWL: MAP 1 '"
sleep 1
check "the client draws no frame of its own (server side)" "grep -q '^GEOM: frame 0 0 ' '$OUT/wltest1.out'"
geom 1
# plastik's borders: 4 at the sides and the bottom, the title bar 29
check "the decoration is mapped around it" \
  "grep -q 'KWL: INTERNAL MAP [0-9]* -\{0,1\}[0-9]*,-\{0,1\}[0-9]* $((WW + 8))x$((WH + 33))' '$OUT/kwl.log'"
FX=$((X - 4)); FY=$((Y - 29)); FR=$((FX + WW + 8))
shot 01-decorated
# a point of the title bar right of the caption, left of the buttons
read -r R G B <<< "$(pixel "$OUT/01-decorated.png" $((FX + WW - 90)) $((FY + 12)))"
ACTIVE="$R $G $B"
read -r R G B <<< "$(pixel "$OUT/01-decorated.png" 5 700)"
check "the title bar is drawn (not the background)" "[ '$ACTIVE' != '$R $G $B' ]"

# ---- the title bar: a drag moves the window (after the drag distance)
c move $((FX + 200)) $((FY + 12)); c press left
c move $((FX + 203)) $((FY + 13)); c move $((FX + 260)) $((FY + 40)); c move $((FX + 300)) $((FY + 62)); c release left
geom 1
check "dragging the title bar moves the window by (100,50)" "[ $X -eq $((FX + 4 + 100)) ] && [ $Y -eq $((FY + 29 + 50)) ]"
FX=$((X - 4)); FY=$((Y - 29)); FR=$((FX + WW + 8))

# ---- buttons (right side: minimize, maximize, close; 23 px apart)
c click $((FR - 41)) $((FY + 15))
check "the maximize button maximizes" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 1'"
sleep 0.5
check "maximized: the output minus the title bar (borderless)" "[ \"\$(lastresize $OUT/wltest1.out)\" = '1280x695' ]"
shot 02-maximized
c click 1239 10
check "the restore button restores" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 0'"
sleep 0.5
check "the size before maximizing comes back" "[ \"\$(lastresize $OUT/wltest1.out)\" = '${WW}x${WH}' ]"

# ---- a double click on the title bar (KDE's default: maximize)
geom 1; FX=$((X - 4)); FY=$((Y - 29)); FR=$((FX + WW + 8))
W=0.05 c click $((FX + 200)) $((FY + 12)); W=0.8 c click $((FX + 200)) $((FY + 12))
check "a double click on the title maximizes" "[ \$(grep -c 'KWL: MAXIMIZE 1 1' '$OUT/kwl.log') -eq 2 ]"
W=0.05 c click 640 10; W=0.8 c click 640 10
check "and again restores" "[ \$(grep -c 'KWL: MAXIMIZE 1 0' '$OUT/kwl.log') -eq 2 ]"

# ---- the bottom right corner of the frame resizes
geom 1; FX=$((X - 4)); FY=$((Y - 29)); FR=$((FX + WW + 8)); FB=$((FY + WH + 33))
c move $((FR - 2)) $((FB - 2)); c press left; c move $((FR + 20)) $((FB + 10)); c move $((FR + 48)) $((FB + 38)); W=0.8 c release left
check "dragging the frame's corner resizes the client" "[ \"\$(lastresize $OUT/wltest1.out)\" = '$((WW + 50))x$((WH + 40))' ]"
shot 03-resized

# ---- active and inactive
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest2.out 2>&1"
check "a second client maps and takes the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 2'"
sleep 1
geom 1; FX=$((X - 4)); FY=$((Y - 29))
shot 04-two
read -r R G B <<< "$(pixel "$OUT/04-two.png" $((FX + WW - 90)) $((FY + 12)))"
check "the first window's title bar turns inactive" "[ '$ACTIVE' != '$R $G $B' ]"
geom 2; F2X=$((X - 4)); F2Y=$((Y - 29)); F2R=$((F2X + WW + 8))

# ---- minimize and close buttons of the second window
c click $((F2R - 64)) $((F2Y + 15))
check "the minimize button minimizes" "waitfor '$OUT/kwl.log' 'KWL: MINIMIZE 2'"
c key alt+Tab
check "Alt+Tab brings it back" "[ \"\$(grep 'KWL: FOCUS' $OUT/kwl.log | tail -1)\" = 'KWL: FOCUS 2' ]"
c click $((F2R - 18)) $((F2Y + 15))
check "the close button closes the window" "waitfor '$OUT/kwl.log' 'KWL: UNMAP 2'"
check "its decoration goes with it" "waitfor '$OUT/kwl.log' 'KWL: INTERNAL UNMAP'"
shot 05-closed

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
