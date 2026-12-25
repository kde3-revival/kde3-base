#!/bin/bash
# kwin_wayland window list test (stage F2): kdelibs' KWinModule, KWin::
# WindowInfo and KWin's requests over kde3_wm_v1 (kde3-shell-v1.xml), with
# kwl_wmclient (tests/wmclient.cpp) on two headless outputs: the windows,
# the active one, the stacking order, the desktops and their names, and
# activate, raise/lower, minimize, desktops, states, current desktop, the
# desktops per output (KWinModule::screenDesktops(), KWin::setScreenDesktop(),
# also in classic mode: a second kwin_wayland with PerMonitor=false) and a
# window of the client's own (its WId, KWin::setOnDesktop()).  Needs the
# kdelibs with the Wayland backend (LD_LIBRARY_PATH) and the requirements
# of decorations.sh.
#
#   wm.sh KWIN_WAYLAND WLTEST KWL_WMCLIENT OUTDIR
set -u
KWL=$1 WLTEST=$2 WMC=$3 OUT=$4
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwm.XXXXXX")
mkfifo "$RUN/ctl" "$RUN/wm"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER
rm -f "$OUT"/*.png "$OUT"/wltest*.out "$OUT"/wm.out "$OUT"/wm.err "$OUT"/kwl.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'exec 3>&- 2>/dev/null; kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
# the desktops per output: with a kdelibs that has them (3.5.11)
SAPI=0
scheck() { if [ $SAPI = 1 ]; then check "$@"; else echo "SKIP $1 (kdelibs without KWinModule::screenDesktops())"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
# a command to the client; its answer ends with the line after it (WM: END for list)
N=0
w() { echo "$*" >&3; sleep "${W:-0.4}"; }
# list, then the client's line for window $1 (WM: WIN <id> ...) of that listing
list() {
  N=$((N + 1)); echo list >&3
  for _ in $(seq 50); do [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $N ] && break; sleep 0.1; done
  awk -v n=$N '/^WM: END/ {k++} k == n - 1 && !/^WM: END/' "$OUT/wm.out" > "$OUT/list.out"
  [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $N ]
}
win() { grep -E "^WM: WIN $1 " "$OUT/list.out"; }
root() { grep -qE "^WM: $1" "$OUT/list.out"; }
seen() { waitfor "$OUT/wm.out" "$1"; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
check "two outputs, 4 desktops per monitor" "[ \$(grep -c 'KWL: OUTPUT HEADLESS' '$OUT/kwl.log') -eq 2 ] && waitfor '$OUT/kwl.log' 'KWL: DESKTOPS 4 per monitor'"

c move 640 360
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest1.out 2>&1"
check "a window (1) maps" "waitfor '$OUT/kwl.log' 'KWL: FOCUS 1'"

exec 3<> "$RUN/wm"
c exec "QT3_PLATFORM=wayland $WMC < $RUN/wm > $OUT/wm.out 2> $OUT/wm.err"
check "the client starts with the window already there" "seen 'WM: READY 1 windows'"
seen 'WM: SCREENAPI 1' && SAPI=1

list
check "KWinModule::windows(): window 1, desktop 1, shown, its title and pid" \
  "win 1 | grep -q ' d=1 .* min=0 vis=1 pid=[1-9][0-9]* .*\"Qt 3 pe Wayland — ăâîșț\"'"
check "its geometry (the client area, as KWL: MAP)" \
  "win 1 | grep -q \"geom=\$(last 'KWL: MAP 1 ' | awk '{print \$4}') \$(last 'KWL: MAP 1 ' | awk '{print \$5}') \""
check "activeWindow() 1, stackingOrder() 1" "root 'ACTIVE 1$' && root 'STACK 1$'"
check "4 desktops, current 1, the default names (KWin:: too)" \
  "root 'DESKTOPS 4 1 \\[Desktop 1\\] \\[Desktop 2\\] \\[Desktop 3\\] \\[Desktop 4\\]$' && root 'KWIN 4 1$'"
scheck "screenDesktops(): both outputs, desktop 1 each" "root 'SCREENS 0,0 1280x720=1 1280,0 1280x720=1$'"

# ---- a window of its own: windowAdded, its own WId
w own
check "its own window: windowAdded(2), activeWindowChanged(2)" "seen 'WM: ADDED 2' && seen 'WM: ACTIVECHANGED 2'"
check "stackingOrderChanged()" "seen 'WM: STACKINGCHANGED'"
list
check "stackingOrder() 1 2, active 2" "root 'STACK 1 2$' && root 'ACTIVE 2$'"
w owninfo
check "KWin::windowInfo( own winId() ) is window 2" "seen 'WM: OWN [0-9]+ d=1 .*\"wmclient own\"'"

# ---- requests
w activate 1
check "KWin::forceActiveWindow(1)" "waitfor '$OUT/kwl.log' 'KWL: WM ACTIVATE 1' && seen 'WM: ACTIVECHANGED 1'"
check "it is raised: stacking 2 1" "list && root 'STACK 2 1$'"
w lower 1
check "KWin::lowerWindow(1)" "waitfor '$OUT/kwl.log' 'KWL: WM LOWER 1' && list && root 'STACK 1 2$'"
w raise 1
check "KWin::raiseWindow(1)" "waitfor '$OUT/kwl.log' 'KWL: WM RAISE 1' && list && root 'STACK 2 1$'"

w minimize 1
check "KWin::iconifyWindow(1): minimized, windowChanged" \
  "waitfor '$OUT/kwl.log' 'KWL: MINIMIZE 1' && seen 'WM: CHANGED 1 ' && list && win 1 | grep -q ' min=1 vis=0 '"
w unminimize 1
check "KWin::deIconifyWindow(1)" "waitfor '$OUT/kwl.log' 'KWL: UNMINIMIZE 1' && list && win 1 | grep -q ' min=0 vis=1 '"

w states 1 set above
check "KWin::setState( KeepAbove )" "waitfor '$OUT/kwl.log' 'KWL: KEEPABOVE 1 1' && list && [ \$(( \$(win 1 | sed 's/.* s=\\([0-9]*\\) .*/\\1/') & 64 )) -ne 0 ]"
w states 1 clear above
check "KWin::clearState( KeepAbove )" "waitfor '$OUT/kwl.log' 'KWL: KEEPABOVE 1 0'"
w states 1 set max
check "KWin::setState( Max )" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 1' && list && [ \$(( \$(win 1 | sed 's/.* s=\\([0-9]*\\) .*/\\1/') & 12 )) -eq 12 ]"
w states 1 clear max
check "KWin::clearState( Max )" "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 0'"

w desktop 1 3
check "KWin::setOnDesktop(1, 3): hidden, windowChanged" \
  "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 3' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 0' ] && list && win 1 | grep -q ' d=3 .* vis=0 '"
w current 3
check "KWin::setCurrentDesktop(3): the output's desktop, currentDesktopChanged(3)" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 3' && seen 'WM: CURRENTCHANGED 3' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"
check "KWin::currentDesktop() 3" "list && root 'KWIN 4 3$' && root 'DESKTOPS 4 3 '"
w desktop 1 0
check "KWin::setOnAllDesktops(1)" "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 1 -1' && list && win 1 | grep -q ' d=-1 '"
w current 1
check "back on desktop 1, window 1 stays shown (all desktops)" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 1' && [ \"\$(last 'VISIBLE 1 ')\" = 'KWL: VISIBLE 1 1' ]"

# ---- desktop names
w name 2 Lucru
check "KWinModule::setDesktopName(2): desktopNamesChanged" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOPNAME 2 Lucru' && seen 'WM: NAMESCHANGED' && list && root 'DESKTOPS 4 1 \\[Desktop 1\\] \\[Lucru\\] '"

# ---- its own window, by its own WId
w owndesktop 2
check "KWin::setOnDesktop( own winId(), 2 ) moves window 2" \
  "waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 2 2' && [ \"\$(last 'VISIBLE 2 ')\" = 'KWL: VISIBLE 2 0' ]"
w ownhide
check "hidden: windowRemoved(2)" "seen 'WM: REMOVED 2' && list && ! win 2 >/dev/null && root 'STACK 1$'"

# ---- set before it is mapped (as X11 properties): type, states, desktop
w prepared 4
check "KWin::setType()/setState() before show(), setOnDesktop(4) right after" \
  "seen 'WM: ADDED 3' && waitfor '$OUT/kwl.log' 'KWL: WINDOWDESKTOP 3 4' && [ \"\$(last 'VISIBLE 3 ')\" = 'KWL: VISIBLE 3 0' ]"
check "its type (Utility) and states (SkipTaskbar, KeepAbove) listed" \
  "list && win 3 | grep -q ' d=4 .* t=8 .*\"wmclient prepared\"' && [ \$(( \$(win 3 | sed 's/.* s=\\([0-9]*\\) .*/\\1/') & 96 )) -eq 96 ]"
check "kwin_wayland keeps it above" "waitfor '$OUT/kwl.log' 'KWL: KEEPABOVE 3 1'"

# ---- a panel (dock) and its strut: the work area
w dock 0 680 1280 40
check "a dock maps where it asked, without a decoration, without the focus" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP 4 0,680 1280x40 ' && ! grep -q 'KWL: FOCUS 4' '$OUT/kwl.log' && seen 'WM: ADDED 4'"
check "its strut: KWL: WORKAREA of the first output" "waitfor '$OUT/kwl.log' 'KWL: WORKAREA 0 0,0 1280x680'"
check "the second output keeps its work area" "! sed -n '/KWL: MAP 4 /,\$p' '$OUT/kwl.log' | grep -q 'KWL: WORKAREA 1 '"
check "listed: on all desktops, type Dock, its strut" \
  "list && win 4 | grep -q ' d=-1 .* t=2 .*\"wmclient dock\" strut=0,0,0,40$'"
w workarea 1
check "KWinModule::workArea(1): the layout less the strut (_NET_WORKAREA)" \
  "seen 'WM: WORKAREA 1 0,0 2560x680' && seen 'WM: WORKAREAX 1 0,0 2560x680'"
check "workAreaChanged(), strutChanged()" "seen 'WM: WORKAREACHANGED' && seen 'WM: STRUTCHANGED'"
w states 1 set max
check "a window maximized on the first output stays above the dock" \
  "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE 1 1' && list && win 1 | awk '{ for( i = 1; i <= NF; ++i ) if( \$i ~ /^geom=/ ) { split( substr( \$i, 6 ), p, \",\" ); y = p[ 2 ]; split( \$( i + 1 ), q, \"x\" ); h = q[ 2 ] } } END { exit !( y > 0 && y + h <= 680 && h > 600 ) }'"
shot dock
w dockstrut 60
check "the strut changes: the maximized window follows" \
  "waitfor '$OUT/kwl.log' 'KWL: WORKAREA 0 0,0 1280x660' && sleep 0.3 && list && win 1 | awk '{ for( i = 1; i <= NF; ++i ) if( \$i ~ /^geom=/ ) { split( substr( \$i, 6 ), p, \",\" ); y = p[ 2 ]; split( \$( i + 1 ), q, \"x\" ); h = q[ 2 ] } } END { exit !( y + h <= 660 && h > 580 ) }'"
w states 1 clear max
w dockhide
check "the dock hidden: the whole output again, windowRemoved(4)" \
  "waitfor '$OUT/kwl.log' 'KWL: WORKAREA 0 0,0 1280x720' && seen 'WM: REMOVED 4'"

# ---- the desktop window (kdesktop)
w desk
check "a desktop window maps on the output, at the bottom, without the focus" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP 5 0,0 1280x720 ' && ! grep -q 'KWL: FOCUS 5' '$OUT/kwl.log' && list && root 'STACK 5 ' && win 5 | grep -q ' d=-1 .* t=1 '"
shot desk
c key alt+Tab
check "not in the tab box" "! grep -q 'KWL: TABBOX 5' '$OUT/kwl.log'"

# ---- the second output
c move 1920 360; c key ctrl+F2
# (as _NET_CURRENT_DESKTOP with KWin's desktops per monitor on X11: the
# desktop of the active output)
check "Ctrl+F2 on the second output: currentDesktop() follows it (2)" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 1 2' && seen 'WM: CURRENTCHANGED 2' && list && root 'KWIN 4 2$'"
scheck "screenDesktops(): the first output on 1, the second on 2 (screenDesktopsChanged())" \
  "seen 'WM: SCREENSCHANGED' && root 'SCREENS 0,0 1280x720=1 1280,0 1280x720=2$'"
w screenat 1920 360; w screenat 100 100
scheck "screenDesktop( point ): 2 on the second output, 1 on the first" "seen 'WM: SCREENAT 2' && seen 'WM: SCREENAT 1'"
w screen 3 100 100
scheck "KWin::setScreenDesktop(3, a point of the first output): only that output switches" \
  "waitfor '$OUT/kwl.log' 'KWL: WM OUTPUTDESKTOP 0 3' && waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 3' && list && root 'SCREENS 0,0 1280x720=3 1280,0 1280x720=2$'"
w screen 1 100 100
scheck "and back to 1" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 1' && list && root 'SCREENS 0,0 1280x720=1 1280,0 1280x720=2$'"

# ---- closed
c click 640 360; c key alt+F4
check "window 1 closed: windowRemoved(1)" "seen 'WM: REMOVED 1' && list && root 'STACK 5 3$'"
check "no window active: 3 is on a desktop not shown" "root 'ACTIVE 0$' && ! sed -n '/KWL: UNMAP 1\$/,\$p' '$OUT/kwl.log' | grep -q 'KWL: FOCUS 3'"
check "window 3 is not minimized (isMinimized(): Iconic without Hidden)" "win 3 | grep -q ' min=0 vis=0 '"

# ---- a KBalloon (KMail's new-mail balloon): it used XRender on Wayland
w balloon 1000 600
check "a KBalloon shows, without the focus, the client lives" \
  "seen 'WM: BALLOON 1 ' && waitfor '$OUT/kwl.log' 'KWL: MAP 6 ' && ! grep -q 'KWL: FOCUS 6' '$OUT/kwl.log' && pgrep -f -- '$WMC' >/dev/null"

w quit
check "the client quits" "for i in \$(seq 50); do pgrep -f -- '$WMC' >/dev/null || break; sleep 0.1; done; ! pgrep -f -- '$WMC' >/dev/null"
c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"

if [ $SAPI = 1 ]; then
# ---- classic mode (PerMonitor=false): one desktop on all outputs, as KWin
# on X11 without _KDE_NET_SCREEN_DESKTOPS
exec 3>&-
mkdir -p "$KDEHOME/share/config"
printf '[Desktops]\nPerMonitor=false\n' > "$KDEHOME/share/config/kwinrc"
mv "$OUT/kwl.log" "$OUT/kwl-permonitor.log"; mv "$OUT/wm.out" "$OUT/wm-permonitor.out"
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
check "classic mode: kwin_wayland starts, 4 desktops (not per monitor)" \
  "waitfor '$OUT/kwl.log' 'STARTED' && waitfor '$OUT/kwl.log' 'KWL: DESKTOPS 4\$'"
N=0
exec 3<> "$RUN/wm"
c exec "QT3_PLATFORM=wayland $WMC < $RUN/wm > $OUT/wm.out 2>> $OUT/wm.err"
check "the client starts" "seen 'WM: READY 0 windows'"
list
check "screenDesktops() is empty" "root 'SCREENS$'"
w screen 3 1920 360
check "KWin::setScreenDesktop(3, a point of the second output): all outputs on 3" \
  "waitfor '$OUT/kwl.log' 'KWL: WM OUTPUTDESKTOP 1 3' && seen 'WM: CURRENTCHANGED 3' && list && root 'DESKTOPS 4 3 ' && root 'SCREENS$'"
w screenat 100 100
check "screenDesktop( point ): the current desktop" "seen 'WM: SCREENAT 3'"
w quit
c key ctrl+alt+BackSpace
check "classic mode: Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
fi
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
[ -s "$OUT/wm.err" ] && { echo "--- wm.err"; cat "$OUT/wm.err"; }
echo "FAILS: $FAILS"
exit $((FAILS != 0))
