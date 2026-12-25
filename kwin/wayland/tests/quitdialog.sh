#!/bin/bash
# Closing a window that asks first: Konsole with two sessions, Alt+F4,
# "Really Quit?", Return.  Qt's Wayland back end ran close() from a 0 ms
# timer that fired again inside the dialog's event loop; the inner run
# deleted the timer object and Konsole crashed (SIGSEGV) after the
# answer.  The KDE environment is a throw-away one (HOME, KDEHOME,
# KDETMP, KDEVARTMP), the session bus a private one.
#
#   quitdialog.sh KWIN_WAYLAND KDE_PREFIX OUTDIR
# KDE_PREFIX: kdelibs, kdebase (Konsole); it comes first in PATH and
# KDEDIRS (LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 PREFIX=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kquit.XXXXXX")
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
printf '[Style]\nPluginLib=kwin3_plastik\n' > "$KDEHOME/share/config/kwinrc"
rm -f "${OUT:?}"/*.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=0 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
# ours: the processes this test started (their KDETMP)
ours() {
  for p in $(pgrep -u "$(id -u)" 'kdeinit|dcopserver|klauncher|kded|konsole|kio|knotify'); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
KO=
cleanup() {
  exec 9>&- 2>/dev/null
  [ -n "$KO" ] && kill $KO 2>/dev/null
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
c() { echo "$*" >&9; }

for _ in $(seq 50); do grep -q STARTED "$OUT/kwl.log" && break; sleep 0.1; done
grep -q STARTED "$OUT/kwl.log" || { echo "FAIL kwin_wayland does not start"; exit 1; }
exec 9> "$RUN/ctl"
c output add 2560x1440 MON1
waitfor "$OUT/kwl.log" "KWL: LAYOUT HEADLESS-1 " || true

export WAYLAND_DISPLAY=wayland-0 QT3_PLATFORM=wayland
ulimit -c 0 # the crash this test is about leaves no core behind
konsole > "$OUT/konsole.log" 2>&1 &
KO=$!
check "Konsole maps" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*app_id=konsole'"
WIN=$(grep -m1 -oE 'KWL: MAP [0-9]+ .*app_id=konsole' "$OUT/kwl.log" | awk '{ print $3 }')
check "Konsole has the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS $WIN\$'"
sleep 1
c key ctrl+shift+n
check "a second session (Ctrl+Shift+N)" "waitfor '$OUT/kwl.log' 'KWL: TITLE $WIN .*Shell No. 2'"
sleep 0.5
c key alt+F4
check "Alt+F4 asks \"Really Quit?\"" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*title=Really Quit'"
DLG=$(grep -m1 -oE 'KWL: MAP [0-9]+ .*title=Really Quit' "$OUT/kwl.log" | awk '{ print $3 }')
check "the dialog has the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS ${DLG:-none}\$'"
sleep 0.5
c key Return
check "Konsole's window goes" "waitfor '$OUT/kwl.log' 'KWL: UNMAP $WIN\$'"
for _ in $(seq 100); do kill -0 $KO 2>/dev/null || break; sleep 0.1; done
if kill -0 $KO 2>/dev/null; then
  fail "Konsole quits"
else
  wait $KO; ST=$?; KO=
  check "Konsole quits normally (exit status $ST, 139 = SIGSEGV)" "[ $ST = 0 ]"
fi
grep -E "KWL: (MAP|UNMAP)" "$OUT/kwl.log"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
