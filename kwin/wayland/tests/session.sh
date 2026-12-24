#!/bin/bash
# The Wayland session as a display manager starts it: startkde-wayland
# (kwin_wayland --session: kdeinit, then ksmserver), headless.  ksmserver
# starts kdesktop and kicker (autostart), a program starts through
# klauncher; Log Out (ksmserver, without confirmation) closes the programs,
# saves the session apart from an X11 one, ends ksmserver and with it
# kwin_wayland.  A second start restores the saved program; Log Out with
# confirmation shows ksmserver's dialog, and its End Current Session ends
# the session again.
# The KDE environment is a throw-away one (HOME, KDEHOME, KDETMP,
# KDEVARTMP); no system D-Bus (logind: the dialog offers no turning off,
# nothing here can turn the computer off), no session D-Bus.
#
#   session.sh WLTEST KDE_PREFIX OUTDIR
# KDE_PREFIX: kde3-kdebase (kwin_wayland, startkde-wayland, ksmserver,
# kicker, kdesktop) built for Wayland; it comes first in PATH and KDEDIRS
# (the caller's KDEDIRS after it, LD_LIBRARY_PATH as the caller sets it).
set -u
WLTEST=$1 PREFIX=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kses.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$PREFIX/bin:$PATH
export KDE_DEBUG=1 # no crash dialog: a crash shows as a window gone
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$RUN/no-system-bus
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER KDE_FULL_SESSION DBUS_SESSION_BUS_ADDRESS
unset XDG_SEAT_PATH XDG_SESSION_PATH GDMSESSION XDG_CURRENT_DESKTOP XDG_SESSION_DESKTOP DESKTOP_SESSION
. "$(dirname "$0")/bus.sh"; kwl_bus "$RUN" # DCOP
rm -f "$OUT"/*.png "$OUT"/*.log "$OUT"/*.out
# a home that has a sycoca, as a user's has
kbuildsycoca --noincremental > "$OUT/kbuildsycoca.log" 2>&1

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
# waitfor FILE REGEXP [TENTHS]
waitfor() {
  for _ in $(seq "${3:-50}"); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
shot() { c shot "$OUT/$1.png"; waitfor "$LOG" "SHOT $OUT/$1.png"; }
# what the session started in this environment
ours() {
  for p in $(pgrep -u "$(id -u)" 'kdeinit|dcopserver|klauncher|kded|kicker|kdesktop|kio|ksmserver|kwin_wayland|wltest|kcminit'); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
# named NAME: our processes of that name
named() {
  for p in $(pgrep -u "$(id -u)" -x "$1"); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
# envof PID: its environment, a line each
envof() { tr '\0' '\n' < /proc/$1/environ 2>/dev/null; }
cleanup() {
  [ -n "${SPID:-}" ] && kill $SPID 2>/dev/null
  for p in $(ours); do kill $p 2>/dev/null; done
  kill $KWL_BUS_PID 2>/dev/null
  sleep 0.5; rm -rf "$RUN"
}
trap cleanup EXIT
# start N: startkde-wayland, as the display manager runs it, logs to session-N.log
start() {
  LOG=$OUT/session-$1.log
  WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 \
    KWIN_WAYLAND_CONTROL=$RUN/ctl setsid "$PREFIX/bin/startkde-wayland" > "$LOG" 2>&1 &
  SPID=$!
  waitfor "$LOG" "KWL: STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$LOG"; exit 1; }
  # this test's dcop: the session's applications (a DCOP session is the
  # display its applications run on)
  export DCOPSESSION=$(cd "$RUN" && ls wayland-[0-9]* | grep -v lock | head -1)
  c move 640 360
}
# ended: startkde-wayland (kwin_wayland) has quit within 30 s
ended() { for _ in $(seq 300); do kill -0 $SPID 2>/dev/null || return 0; sleep 0.1; done; return 1; }

# ---- the first start: ksmserver starts the desktop
start 1
check "kdesktop maps its desktop window (ksmserver's autostart)" \
  "waitfor '$LOG' 'KWL: MAP [0-9]+ 0,0 1280x720 app_id=kdesktop ' 400"
check "kicker maps its panel" "waitfor '$LOG' 'KWL: MAP [0-9]+ .*app_id=kicker ' 200"
check "ksmserver runs, kdeinit's klauncher and kded too" \
  "dcop ksmserver >/dev/null 2>&1 && dcop klauncher >/dev/null 2>&1 && dcop kded >/dev/null 2>&1"
check "no X11 window manager started (the compositor is it)" "[ -z \"\$(named kwin)\" ]"
sleep 2
printf '[Desktop Entry]\nType=Application\nName=wltest\nExec=%s\n' "$WLTEST" > "$HOME/wltest.desktop"
c exec "kfmclient exec $HOME/wltest.desktop > $OUT/kfmclient.out 2>&1"
check "a program starts through klauncher" "waitfor '$LOG' 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland' 100"
sleep 1; WP=$(named wltest | head -1)
check "it can reach the session manager (SESSION_MANAGER)" "envof $WP | grep -q '^SESSION_MANAGER=.'"
# the autostart's tray programs (korgac, kbluetooth: KSystemTray) when
# they run: their icons are not windows (StatusNotifierItems on the
# session bus, none here: tray.sh)
sleep 2
for t in korgac kbluetooth; do
  [ -n "$(named $t)" ] && check "$t's tray icon is not a window of its own" "! grep -qE 'KWL: MAP [0-9]+ .*app_id=$t ' '$LOG'"
done
shot 1-desktop

# ---- Log Out without confirmation (logout(confirm no, type none, interactive))
# (in the background: a DCOP call that returns once the logout started;
# kicker sends it without waiting)
dcop ksmserver ksmserver logout 0 0 3 > "$OUT/logout-1.out" 2>&1 &
check "Log Out closes the program, kicker and kdesktop" \
  "waitfor '$LOG' 'startkde-wayland: Shutting down' 300"
check "the session ends: kwin_wayland quits with it" "ended && grep -q 'KWL: QUIT the session ended' '$LOG'"
check "nothing of the session is left running" "sleep 1; [ -z \"\$(ours)\" ]"
RC=$HOME/.kde3/share/config/ksmserverrc
check "the session is saved apart from an X11 session's" \
  "grep -q '^\[WaylandSession: saved at previous logout\]' '$RC' && ! grep -q '^\[Session: ' '$RC'"
check "the program is in it, with its restart command" \
  "sed -n '/^\[WaylandSession: saved at previous logout\]/,/^\[/p' '$RC' | grep -q '^restartCommand[0-9]*=$WLTEST,-session'"
check "no X11 window manager in it" \
  "! sed -n '/^\[WaylandSession: saved at previous logout\]/,/^\[/p' '$RC' | grep -qE '^program[0-9]*=kwin\$'"

# ---- the second start restores it
start 2
check "the desktop again" "waitfor '$LOG' 'KWL: MAP [0-9]+ 0,0 1280x720 app_id=kdesktop ' 400 && waitfor '$LOG' 'KWL: MAP [0-9]+ .*app_id=kicker ' 200"
check "the saved program is restored" "waitfor '$LOG' 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland' 300"
sleep 2

# ---- Log Out with confirmation: ksmserver's dialog
dcop ksmserver ksmserver logout 1 0 3 > "$OUT/logout-2.out" 2>&1 & # returns when the dialog closes
check "Log Out asks: ksmserver's dialog maps" "waitfor '$LOG' 'KWL: MAP [0-9]+ .*app_id=ksmserver' 100"
D=$(grep -E 'KWL: MAP [0-9]+ .*app_id=ksmserver' "$LOG" | tail -1 | awk '{print $3}')
check "it has the keyboard" "waitfor '$LOG' 'KWL: FOCUS $D\$' 30"
check "without a frame (X11: a popup): placed where its client area is" \
  "[ \"\$(grep -E 'KWL: PLACE $D ' '$LOG' | tail -1 | awk '{print \$4}')\" = \"\$(grep -E 'KWL: MAP $D ' '$LOG' | tail -1 | awk '{print \$4}')\" ]"
sleep 1
shot 2-dialog
c key alt+e
check "End Current Session ends the session" "ended && grep -q 'KWL: QUIT the session ended' '$LOG'"
check "nothing of the session is left running" "sleep 1; [ -z \"\$(ours)\" ]"
for l in "$OUT"/session-*.log; do grep -E 'KWL: ERROR' "$l" && fail "errors in $(basename "$l")"; done
echo "FAILS: $FAILS"
exit $((FAILS != 0))
