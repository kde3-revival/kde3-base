#!/bin/bash
# A window with client side shadows (kwl_csdclient, tests/csdclient.cpp):
# its surface is larger than the window, xdg_surface.set_window_geometry
# says which part is the window, and the shadows go when it is maximized
# or full screen (Chrome, GTK).  kwin_wayland once kept the surface where
# it was when the window geometry moved inside it: a maximized Chrome sat
# at -16,-10 with a strip of the desktop right and bottom, and each
# restore moved it by +16,+10.  Headless, two 2560x1440 outputs.
#
#   csd.sh KWIN_WAYLAND CSDCLIENT OUTDIR
set -u
KWL=$1 CSD=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kcsd.XXXXXX")
mkfifo "$RUN/ctl" "$RUN/csd-in"
mkdir -p "$RUN/home/.kde3/share/config"
export XDG_RUNTIME_DIR=$RUN LANG=C LC_ALL=C HOME=$RUN/home KDEHOME=$RUN/home/.kde3
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$RUN/no-system-bus
unset DISPLAY WAYLAND_DISPLAY
printf '[Style]\nPluginLib=kwin3_plastik\n' > "$KDEHOME/share/config/kwinrc"
rm -f "${OUT:?}"/*.png "$OUT"/*.log "$OUT"/*.out
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=0 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
CPID=
cleanup() {
  exec 8>&- 9>&- 2>/dev/null
  [ -n "$CPID" ] && kill $CPID 2>/dev/null
  kill $KPID 2>/dev/null; wait $KPID 2>/dev/null
  rm -rf "${RUN:?}"
}
trap cleanup EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
waitfor() { for _ in $(seq 100); do grep -qE "$2" "$1" && return 0; sleep 0.1; done; return 1; }
c() { echo "$*" >&9; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
# a pixel of a screenshot: R G B
pixel() { python3 -I -c "from PIL import Image; print(*Image.open('$1').convert('RGB').getpixel(($2, $3)))"; }
# the window's colour (the client's 0x2080c0) at X Y of shot NAME
window_at() { [ "$(pixel "$OUT/$1.png" $2 $3)" = "32 128 192" ]; }
# the Nth "KWL: SIZE <win>" line's geometry: X,Y WxH
size_n() { grep -E "KWL: SIZE $WIN " "$OUT/kwl.log" | sed -n "$1p" | awk '{ print $4, $5 }'; }
sizes() { grep -cE "KWL: SIZE $WIN " "$OUT/kwl.log"; }
waitsizes() { for _ in $(seq 50); do [ "$(sizes)" -ge "$1" ] && return 0; sleep 0.1; done; return 1; }

for _ in $(seq 50); do grep -q STARTED "$OUT/kwl.log" && break; sleep 0.1; done
grep -q STARTED "$OUT/kwl.log" || { echo "FAIL kwin_wayland does not start"; exit 1; }
exec 9> "$RUN/ctl"
c output add 2560x1440 MON1
waitfor "$OUT/kwl.log" "KWL: LAYOUT HEADLESS-1 " || true
c output add 2560x1440 MON2
waitfor "$OUT/kwl.log" "KWL: LAYOUT HEADLESS-2 2560,0 2560x1440" || true

WAYLAND_DISPLAY=wayland-0 "$CSD" < "$RUN/csd-in" > "$OUT/csd.out" 2>&1 &
CPID=$!
exec 8> "$RUN/csd-in"
cc() { echo "$*" >&8; }
check "the client maps, undecorated, its window 600x400 (not the 632x432 surface)" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ [0-9-]+,[0-9-]+ 600x400 app_id=kwl_csdclient'"
WIN=$(grep -m1 -oE 'KWL: MAP [0-9]+ .*app_id=kwl_csdclient' "$OUT/kwl.log" | awk '{ print $3 }')
HOME_POS=$(grep -m1 -oE 'KWL: MAP [0-9]+ [0-9-]+,[0-9-]+' "$OUT/kwl.log" | awk '{ print $4 }')
check "it has shadows: window geometry 16,10 in the surface" \
  "waitfor '$OUT/csd.out' 'CSD COMMIT geometry 16,10 600x400 surface 632x432'"
N=$(sizes)

cc max
check "maximized: no shadows (window geometry 0,0)" \
  "waitfor '$OUT/csd.out' 'CSD COMMIT geometry 0,0 2560x1440'"
waitsizes $((N + 1)); N=$(sizes)
check "maximized: the window covers the output, 0,0 2560x1440 (was -16,-10)" \
  "[ \"\$(size_n $N)\" = '0,0 2560x1440' ]"
sleep 0.5; shot max
check "maximized: no strip at the right" "window_at max 2555 700"
check "maximized: no strip at the bottom" "window_at max 1280 1435"
check "maximized: the top left corner is the window's" "window_at max 2 2"

cc unmax
check "restored: the shadows come back" \
  "waitfor '$OUT/csd.out' 'CSD COMMIT geometry 16,10 600x400 surface 632x432'"
waitsizes $((N + 1)); N=$(sizes)
check "restored: where it was ($HOME_POS, not 16,10 further)" \
  "[ \"\$(size_n $N)\" = '$HOME_POS 600x400' ]"

cc max; waitsizes $((N + 1)); N=$(sizes)
cc unmax; waitsizes $((N + 1)); N=$(sizes)
check "maximized and restored again: still where it was ($HOME_POS)" \
  "[ \"\$(size_n $N)\" = '$HOME_POS 600x400' ]"

cc full
check "full screen: no shadows" "waitfor '$OUT/csd.out' 'CSD CONFIGURE 2560x1440 max=0 full=1'"
waitsizes $((N + 1)); N=$(sizes)
check "full screen: the window is the output, 0,0 2560x1440" \
  "[ \"\$(size_n $N)\" = '0,0 2560x1440' ]"
sleep 0.5; shot full
check "full screen: no strip at the right or bottom" \
  "window_at full 2555 700 && window_at full 1280 1435"
cc unfull; waitsizes $((N + 1)); N=$(sizes)
check "full screen left: where it was ($HOME_POS)" \
  "[ \"\$(size_n $N)\" = '$HOME_POS 600x400' ]"

cc quit
grep -E "KWL: (MAP|SIZE|MAXIMIZE|FULLSCREEN)" "$OUT/kwl.log"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
