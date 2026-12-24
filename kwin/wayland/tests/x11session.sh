#!/bin/bash
# An X11 session's DCOP (over the session bus): rootful Xwayland on a
# headless kwin_wayland, and in it kdeinit (klauncher, kded), kwin (X11),
# kdesktop and kicker, as startkde starts them.  Their applications are in
# the session of the display (:86); calls to kwin and kicker; a program
# started through klauncher (kfmclient exec); dcopserver_shutdown ends the
# session (kwin, kicker, kdesktop, klauncher, kded exit; nothing is left
# registered).  The KDE environment is a throw-away one (HOME, KDEHOME,
# KDETMP, KDEVARTMP), the session bus a private one.
#
#   x11session.sh KWIN_WAYLAND KDE_PREFIX OUTDIR
# KDE_PREFIX: kdelibs and kdebase; it comes first in PATH and KDEDIRS
# (LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 PREFIX=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kx11.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$PREFIX/bin:$PATH
export KDE_DEBUG=1 # no crash dialog
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$RUN/no-system-bus
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER KDE_FULL_SESSION DCOPSESSION
. "$(dirname "$0")/bus.sh"; kwl_bus "$RUN" # DCOP
rm -f "${OUT:?}"/*.log "${OUT:?}"/*.out
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
# ours: the processes this test started (their KDETMP)
ours() {
  for p in $(pgrep -u "$(id -u)" 'kdeinit|dcopserver|klauncher|kded|kicker|kdesktop|kwin$|kio|Xwayland|knotify|kaccess|sleep'); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
cleanup() {
  for p in $(ours); do kill $p 2>/dev/null; done
  kill $KPID 2>/dev/null; wait $KPID 2>/dev/null
  kill $KWL_BUS_PID 2>/dev/null
  sleep 0.5; rm -rf "${RUN:?}"
}
trap cleanup EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
until_() { for _ in $(seq "$1"); do eval "$2" && return 0; sleep 0.1; done; return 1; }

for _ in $(seq 50); do grep -q STARTED "$OUT/kwl.log" && break; sleep 0.1; done
grep -q STARTED "$OUT/kwl.log" || { echo "FAIL kwin_wayland does not start"; exit 1; }
WAYLAND_DISPLAY=wayland-0 Xwayland :86 -geometry 1280x720 -noreset > "$OUT/xwl.log" 2>&1 &
for _ in $(seq 50); do [ -S /tmp/.X11-unix/X86 ] && break; sleep 0.1; done
export DISPLAY=:86 QT3_PLATFORM=x11
kbuildsycoca --noincremental > "$OUT/kbuildsycoca.log" 2>&1

# as startkde: dcopserver_shutdown first (nothing to end), then kdeinit
dcopserver_shutdown
start_kdeinit_wrapper --new-startup > "$OUT/kdeinit.log" 2>&1
check "kdeinit runs klauncher and kded" 'until_ 100 "dcop klauncher > /dev/null 2>&1 && dcop kded > /dev/null 2>&1"'
kwin > "$OUT/kwin.log" 2>&1 &
check "kwin registers" 'until_ 100 "dcop kwin > /dev/null 2>&1"'
kdesktop > "$OUT/kdesktop.log" 2>&1 &
kicker > "$OUT/kicker.log" 2>&1 &
check "kdesktop and kicker register" 'until_ 200 "dcop kicker > /dev/null 2>&1 && dcop kdesktop > /dev/null 2>&1"'
check "the applications are in the session of the display (:86)" \
  'gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus --method org.freedesktop.DBus.ListNames | grep -q "org.kde.dcop._3a86.kicker"'
check "a call to kwin" '[ "$(dcop kwin KWinInterface currentDesktop)" = 1 ]'
check "kwin switches the desktop through DCOP" \
  '[ "$(dcop kwin KWinInterface setCurrentDesktop 2)" = true ] && [ "$(dcop kwin KWinInterface currentDesktop)" = 2 ]'
check "kicker answers" 'dcop kicker kicker configure > /dev/null 2>&1'
check "kded's modules" 'dcop kded kded loadedModules | grep -q .'

# a program through klauncher
printf '[Desktop Entry]\nType=Application\nName=sleeper\nExec=sleep 30\n' > "$HOME/sleeper.desktop"
sleepers() { for p in $(ours); do [ "$(cat /proc/$p/comm 2>/dev/null)" = sleep ] && echo $p; done; }
check "klauncher starts a program (kfmclient exec)" \
  'kfmclient exec "$HOME/sleeper.desktop" > "$OUT/kfmclient.out" 2>&1; until_ 100 "[ -n \"\$(sleepers)\" ]"'
for p in $(sleepers); do kill $p; done

# the end of the session
check "dcopserver_shutdown --wait" 'dcopserver_shutdown --wait'
check "nothing of the session is registered" '[ -z "$(dcop 2>/dev/null)" ]'
check "kwin, kicker, kdesktop, klauncher, kded exited" \
  'until_ 50 "[ -z \"\$(for p in \$(ours); do cat /proc/\$p/comm; done | grep -E \"^(kwin|kicker|kdesktop|klauncher|kded)\")\" ]"'

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
