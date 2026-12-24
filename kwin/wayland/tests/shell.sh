#!/bin/bash
# kwin_wayland with KDE's shell (stage F2): kdesktop (the desktop window)
# and kicker (a dock with a strut: its panel, K menu, pager and taskbar)
# of a KDE built for Wayland, natively on two headless outputs (desktops
# per monitor, the panel on the first one), with
# wltest as the window in the taskbar.  The panel's work area, the
# taskbar's click (minimize, restore), its window menu (maximize, close),
# the pager's desktops (its monitor's: KWin::setScreenDesktop(), not
# changed by the other monitor's), the K menu with the keyboard while the window
# stays active (KWin: a click on a dock does not take the focus, its menu
# grabs the keyboard), the desktop window taking the focus on a click,
# then monitors unplugged and plugged in again (the desktop window follows
# the layout, the panel stays on the first output, kicker and kdesktop
# live through zero outputs).
# The KDE environment is a throw-away one (HOME, KDEHOME, KDETMP,
# KDEVARTMP; kdesktop starts dcopserver, kdeinit, klauncher and kded).
#
#   shell.sh KWIN_WAYLAND WLTEST KDE_PREFIX OUTDIR
# KDE_PREFIX: kicker and kdesktop built for Wayland (kde3-kdebase's
# wayland-runtime); it comes first in PATH and KDEDIRS (the caller's
# KDEDIRS after it, LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 WLTEST=$2 PREFIX=$3 OUT=$4
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/ksh.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$PREFIX/bin:$PATH
export KDE_DEBUG=1 # no crash dialog: a crash shows as a window gone
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER KDE_FULL_SESSION
. "$(dirname "$0")/bus.sh"; kwl_bus "$RUN" # DCOP
rm -f "$OUT"/*.png "$OUT"/*.log "$OUT"/*.out
# a home that has a sycoca, as a user's has: kdesktop then starts no
# kdeinit itself (it does to build a missing one), the session must
kbuildsycoca --noincremental > "$OUT/kbuildsycoca.log" 2>&1
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
cleanup() {
  kill $KPID 2>/dev/null; wait $KPID 2>/dev/null
  # what the session started in this environment
  for p in $(pgrep -u "$(id -u)" 'kdeinit|dcopserver|klauncher|kded|kicker|kdesktop|kio'); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && kill $p 2>/dev/null
  done
  kill $KWL_BUS_PID 2>/dev/null
  sleep 0.5; rm -rf "$RUN"
}
trap cleanup EXIT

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
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
count() { grep -cE "$1" "$OUT/kwl.log"; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
# same X0 Y0 X1 Y1 A B: the box is the same in the shots A and B (the first output)
same() { python3 -I -c "
import sys; from PIL import Image, ImageChops
a, b = (Image.open('$OUT/%s.png' % n).convert('RGB').crop(($1, $2, $3, $4)) for n in ('$5', '$6'))
sys.exit(ImageChops.difference(a, b).getbbox() is not None)"; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
# this test's dcop: the session's applications (a DCOP session is the
# display its applications run on)
export DCOPSESSION=$(cd "$RUN" && ls wayland-[0-9]* | grep -v lock | head -1)
c move 640 360

# ---- kdeinit as startkde-wayland starts it (it returns once dcopserver,
# klauncher and kded run), then kdesktop
c exec "LD_BIND_NOW=true start_kdeinit_wrapper > $OUT/kdeinit.log 2>&1; kdesktop > $OUT/kdesktop.log 2>&1"
check "kdesktop maps its desktop window over both outputs" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ 0,0 2560x720 app_id=kdesktop ' 300"
D=$(last 'app_id=kdesktop ' | awk '{print $3}')
check "on all desktops, without the focus" \
  "waitfor '$OUT/kwl.log' 'KWL: WM DESKTOP $D -1' && ! grep -q 'KWL: FOCUS $D\$' '$OUT/kwl.log'"
sleep 2
shot desktop
check "kdeinit runs klauncher and kded" "dcop klauncher >/dev/null 2>&1 && dcop kded >/dev/null 2>&1"

# ---- kicker
c exec "kicker > $OUT/kicker.log 2>&1"
check "kicker maps its panel at the bottom" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ 0,[0-9]+ 1280x[0-9]+ app_id=kicker ' 300"
# the main panel: the one on the first output (kicker's "main panel on
# every screen" puts a copy on the second one: a mirror)
kmain() { grep -E 'KWL: MAP [0-9]+ 0,[0-9]+ 1280x[0-9]+ app_id=kicker ' "$OUT/kwl.log" | head -1; }
K=$(kmain | awk '{print $3}')
KY=$(kmain | awk '{print $4}' | cut -d, -f2)
KH=$(kmain | awk '{print $5}' | cut -dx -f2)
check "the panel ends at the bottom edge ($KY + $KH = 720)" "[ \$(( KY + KH )) -eq 720 ]"
check "its strut reserves the bottom $KH pixels: the work area above it" \
  "last 'KWL: STRUT $K ' | grep -q ' 0 0 0 $KH\$' && last 'KWL: WORKAREA 0 ' | grep -q ' 0,0 1280x$KY\$'"
sleep 3
check "a copy of the main panel on the second output, the same size" \
  "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ 1280,$KY 1280x$KH app_id=kicker '"
check "the panel keeps its place and size (its own strut does not shrink its room)" \
  "[ \$(count 'KWL: MOVED $K ') -eq 0 ] && last 'KWL: STRUT $K ' | grep -q ' 0 0 0 $KH\$'"
check "a dock does not take the focus when it maps" "! grep -q 'KWL: FOCUS $K\$' '$OUT/kwl.log'"
shot panel

# ---- a button's tip (kicker's KickerTip; X11: override-redirect): a popup
# without a frame, not a window
L0=$(wc -l < "$OUT/kwl.log")
c move 22 $(( KY + KH / 2 ))
check "hovering the K menu button shows its tip: a popup without a grab" \
  "for i in \$(seq 50); do tail -n +$((L0 + 1)) '$OUT/kwl.log' | grep -qE '^KWL: POPUP MAP [0-9]+x[0-9]+\$' && break; sleep 0.1; done; tail -n +$((L0 + 1)) '$OUT/kwl.log' | grep -qE '^KWL: POPUP MAP [0-9]+x[0-9]+\$'"
check "not a window with a frame" "! tail -n +$((L0 + 1)) '$OUT/kwl.log' | grep -qE '^KWL: MAP '"
sleep 1
shot tip
c move 640 360
sleep 1

# ---- a window in the taskbar (the default panel: K menu, 2 buttons, the
# pager 2x2, the taskbar from x 300, the clock)
TY=$(( KY + 12 ))       # the upper row of the panel
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest.out 2>&1"
check "a window maps and takes the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS [0-9]+\$'"
A=$(last 'KWL: FOCUS ' | awk '{print $3}')
sleep 2
shot window
c click 390 $TY
check "a click on its taskbar button minimizes the active window" \
  "waitfor '$OUT/kwl.log' 'KWL: MINIMIZE $A\$'"
check "the click did not give the panel the focus" "! grep -q 'KWL: FOCUS $K\$' '$OUT/kwl.log'"
c click 390 $TY
check "another click shows it again and activates it" \
  "waitfor '$OUT/kwl.log' 'KWL: WM ACTIVATE $A\$' && waitfor '$OUT/kwl.log' 'KWL: VISIBLE $A 1\$'"

# ---- the K menu: the keyboard while the window stays active
P0=$(count 'KWL: POPUP KEYBOARD')
c click 22 $(( KY + KH / 2 ))
check "the K menu opens and grabs the keyboard" "sleep 1; [ \$(count 'KWL: POPUP KEYBOARD') -gt $P0 ]"
c key Down; c key Down
shot kmenu
check "the window stays the active one" "last 'KWL: FOCUS ' | grep -q 'FOCUS $A\$'"
c key Escape
sleep 1
shot kmenu-closed

# ---- the pager: its monitor's desktop (the pager 2x2 at x 208-290)
c click 269 $TY
check "the pager shows desktop 2 on its monitor (the window hides)" \
  "waitfor '$OUT/kwl.log' 'KWL: WM OUTPUTDESKTOP 0 2\$' && waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 2\$' && waitfor '$OUT/kwl.log' 'KWL: VISIBLE $A 0\$'"
check "the other monitor keeps its desktop" "! grep -q 'KWL: DESKTOP 1 ' '$OUT/kwl.log'"
c click 228 $TY
check "and desktop 1 again (the window shows)" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 1\$' && waitfor '$OUT/kwl.log' 'KWL: VISIBLE $A 1\$'"
c move 640 360 # (not hovering the pager)
sleep 1
shot pager-1
# its monitor on 3 by the keyboard: the pager follows (screenDesktopsChanged())
c key ctrl+F3
check "Ctrl+F3 on the pager's monitor: the pager shows desktop 3" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 3\$' && sleep 1 && shot pager-3 && ! same 205 $KY 295 720 pager-1 pager-3"
# the other monitor on 2, switched last (no window active): currentDesktop() 2
c move 1920 360; c key ctrl+F2
check "Ctrl+F2 on the second monitor: desktop 2 there" "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 1 2\$'"
c move 640 360
sleep 1
shot pager-2
check "the pager still shows its monitor's desktop (3, not the current 2)" \
  "same 205 $KY 295 720 pager-3 pager-2"
c move 1920 360; c key ctrl+F1; c move 640 360; c key ctrl+F1
check "both monitors on 1 again: the window shows" \
  "waitfor '$OUT/kwl.log' 'KWL: DESKTOP 1 1\$' && waitfor '$OUT/kwl.log' 'KWL: DESKTOP 0 1\$' && [ \"\$(last 'VISIBLE $A ')\" = 'KWL: VISIBLE $A 1' ]"

# ---- the taskbar's window menu: maximize (above the panel), close
c click 390 $TY right
sleep 1
shot taskmenu
# Advanced, To Desktop, Move, Resize, Minimize, Maximize, Shade, -, Close
c click 355 615
check "Maximize from the taskbar's menu: the window fills the work area" \
  "waitfor '$OUT/kwl.log' 'KWL: MAXIMIZE $A 1\$'"
sleep 1
shot maximized
c click 390 $TY right
sleep 1
c click 341 661
check "Close from the taskbar's menu closes the window" \
  "waitfor '$OUT/kwl.log' 'KWL: WM CLOSE $A\$' && waitfor '$OUT/kwl.log' 'KWL: UNMAP $A\$'"

# ---- the desktop window takes the focus on a click (KWin), the panel never
c click 640 360
check "a click on the desktop gives it the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS $D\$'"
sleep 1
check "kdesktop and kicker are still there" \
  "! grep -qE 'KWL: UNMAP ($D|$K)\$' '$OUT/kwl.log'"
shot end

# the main panel's place now: x,y of its last MAP/MOVED/SIZE line
kplace() { last "KWL: (MAP|MOVED|SIZE) $K " | awk '{print $3 == "'$K'" ? $4 : $3}'; }
# struts of the main panel since the line $1 of the log (other than its height: it moved over)
kstruts() { tail -n +$1 "$OUT/kwl.log" | grep "KWL: STRUT $K " | grep -v " 0 0 0 $KH\$"; }

# ---- hotplug: the second monitor unplugged, plugged in again, then the
# first one (the panel's) unplugged: the panel goes to the one left
L0=$(wc -l < "$OUT/kwl.log")
c output remove HEADLESS-2
check "the second output unplugged: the desktop window shrinks to the first one" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-2' && waitfor '$OUT/kwl.log' 'KWL: SIZE $D 0,0 1280x720\$'"
sleep 2
check "the main panel keeps its place (no room made for the mirror gone), the work area too" \
  "[ \"\$(kplace)\" = '0,$KY' ] && [ -z \"\$(kstruts $L0)\" ] && last 'KWL: WORKAREA 0 ' | grep -q ' 0,0 1280x$KY\$'"
shot unplugged
c output add 1280x720
check "plugged in again: the desktop window over both outputs again" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT HEADLESS-3 1280x720' && waitfor '$OUT/kwl.log' 'KWL: SIZE $D 0,0 2560x720\$'"
sleep 2
check "the main panel still at the bottom of the first output, a mirror on the second one again" \
  "[ \"\$(kplace)\" = '0,$KY' ] && [ -z \"\$(kstruts $L0)\" ] && waitfor '$OUT/kwl.log' 'KWL: WORKAREA 1 1280,0 1280x$KY\$'"
shot replugged
c shot "$OUT/replugged-2.png" HEADLESS-3; waitfor "$OUT/kwl.log" "SHOT $OUT/replugged-2.png"
check "the second output shows the desktop (not the compositor's background) and the mirror" \
  "python3 -I -c \"
import sys; from PIL import Image
im = Image.open('$OUT/replugged-2.png').convert('RGB'); d = Image.open('$OUT/replugged.png').convert('RGB')
sys.exit(not (im.getpixel((640, 300)) == d.getpixel((640, 300)) and im.getpixel((640, $KY + $KH / 2)) == d.getpixel((640, $KY + $KH / 2))))\""
L0=$(wc -l < "$OUT/kwl.log")
c output remove HEADLESS-1
check "the first output unplugged: the second one alone, at 0,0" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-1' && waitfor '$OUT/kwl.log' 'KWL: LAYOUT HEADLESS-3 0,0 1280x720'"
check "the desktop window covers it" "waitfor '$OUT/kwl.log' 'KWL: SIZE $D 0,0 1280x720\$' && sleep 2 && [ \"\$(last 'KWL: (SIZE|MAP) $D ')\" = 'KWL: SIZE $D 0,0 1280x720' ]"
check "the main panel at its bottom, its work area above it" \
  "sleep 1; [ \"\$(kplace)\" = '0,$KY' ] && [ -z \"\$(kstruts $L0)\" ] && last 'KWL: WORKAREA 0 ' | grep -q ' 0,0 1280x$KY\$'"
shot first-gone
c output remove HEADLESS-3
check "no output: kdesktop and kicker live on" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-3' && sleep 2 && ! grep -qE 'KWL: UNMAP ($D|$K)\$' '$OUT/kwl.log'"
c output add 1600x900
check "a new monitor: the desktop window and the panel follow it" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT HEADLESS-4 1600x900' && waitfor '$OUT/kwl.log' 'KWL: SIZE $D 0,0 1600x900\$' && sleep 2 && [ \"\$(kplace)\" = '0,$(( 900 - KH ))' ] && last 'KWL: WORKAREA 0 ' | grep -q ' 0,0 1600x$(( 900 - KH ))\$'"
c move 800 450
sleep 1
shot new-monitor
check "kdesktop and kicker are still there" \
  "! grep -qE 'KWL: UNMAP ($D|$K)\$' '$OUT/kwl.log' && pgrep -f 'kicker' >/dev/null"

# ---- programs started through klauncher (kicker's K menu, Run Command)
L1=$(wc -l < "$OUT/kwl.log")
printf '[Desktop Entry]\nType=Application\nName=wltest\nExec=%s\n' "$WLTEST" > "$HOME/wltest.desktop"
c exec "kfmclient exec $HOME/wltest.desktop > $OUT/kfmclient.out 2>&1"
check "a .desktop file starts its program (KRun, klauncher)" \
  "for i in \$(seq 100); do tail -n +$((L1 + 1)) '$OUT/kwl.log' | grep -qE 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland' && break; sleep 0.1; done; tail -n +$((L1 + 1)) '$OUT/kwl.log' | grep -qE 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland'"

c key ctrl+alt+BackSpace
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
