#!/bin/bash
# A window maximized at its start on two 2560x1440 outputs: KWrite with
# the size KMainWindow saved for a maximized window (Width 2560=2561), as
# a user's configuration has it.  It once spun kwin_wayland forever (Qt's
# raster clipping, x past 4000, painting the decoration of a window that
# Qt had sized to the whole desktop, 5120x1440); the window now starts on
# its monitor and kwin_wayland maximizes it there.  The KDE environment is
# a throw-away one (HOME, KDEHOME, KDETMP, KDEVARTMP), the session bus a
# private one.
#
#   maximize.sh KWIN_WAYLAND KDE_PREFIX OUTDIR
# KDE_PREFIX: kdelibs, kdebase (KWrite); it comes first in PATH and KDEDIRS
# (LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 PREFIX=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kmax.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3/share/config" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN LANG=C LC_ALL=C
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$PREFIX/bin:$PATH
export KDE_DEBUG=1 # no crash dialog
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$RUN/no-system-bus
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER KDE_FULL_SESSION DCOPSESSION
. "$(dirname "$0")/bus.sh"; kwl_bus "$RUN" # DCOP
# KWin's Plastik with the buttons of a user's configuration; KWrite's
# size saved maximized on a 2560x1440 monitor
printf '[Style]\nPluginLib=kwin3_plastik\nButtonsOnLeft=MS\nButtonsOnRight=IAX\nCustomButtonPositions=true\n' \
  > "$KDEHOME/share/config/kwinrc"
printf '[MainWindow]\nWidth 2560=2561\nHeight 1440=1441\n' > "$KDEHOME/share/config/kwriterc"
rm -f "${OUT:?}"/*.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=0 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
# ours: the processes this test started (their KDETMP)
ours() {
  for p in $(pgrep -u "$(id -u)" 'kdeinit|dcopserver|klauncher|kded|kwrite|kio|knotify'); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
cleanup() {
  exec 9>&- 2>/dev/null
  for p in $(ours); do kill $p 2>/dev/null; done
  kill $KPID 2>/dev/null; wait $KPID 2>/dev/null
  kill $KWL_BUS_PID 2>/dev/null
  rm -rf "${RUN:?}"
}
trap cleanup EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
waitfor() { for _ in $(seq 100); do grep -qE "$2" "$1" && return 0; sleep 0.1; done; return 1; }
# CPU time of kwin_wayland in clock ticks
ticks() { awk '{ print $14 + $15 }' /proc/$KPID/stat; }

for _ in $(seq 50); do grep -q STARTED "$OUT/kwl.log" && break; sleep 0.1; done
grep -q STARTED "$OUT/kwl.log" || { echo "FAIL kwin_wayland does not start"; exit 1; }
exec 9> "$RUN/ctl"
echo "output add 2560x1440 MON1" >&9
waitfor "$OUT/kwl.log" "KWL: LAYOUT HEADLESS-1 " || true
echo "output add 2560x1440 MON2" >&9
check "two 2560x1440 outputs side by side" "waitfor '$OUT/kwl.log' 'KWL: LAYOUT HEADLESS-2 2560,0 2560x1440'"

export WAYLAND_DISPLAY=wayland-0 QT3_PLATFORM=wayland
kwrite > "$OUT/kwrite.log" 2>&1 &
check "KWrite maps on one monitor (not 5120 wide)" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ [0-9-]+,[0-9-]+ 2560x1440 app_id=kwrite'"
check "kwin_wayland maximizes it" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE [0-9]+ 1'"
sleep 1
T0=$(ticks); sleep 2; T1=$(ticks)
check "kwin_wayland is idle afterwards (no endless loop)" "[ \$((T1 - T0)) -lt 100 ]"
grep -E "KWL: MAP .*kwrite|KWL: MAXIMIZE" "$OUT/kwl.log"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
