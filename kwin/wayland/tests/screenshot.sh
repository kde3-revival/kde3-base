#!/bin/bash
# Screenshots on Wayland: kwin_wayland's keys start KSnapshot (Print an
# area, Shift+Print all screens, Alt+Print the active window, as KWin on
# X11), which takes the pixels through the compositor (Qt's grabWindow():
# ext-image-copy-capture-v1) and saves them in ~/Pictures/Screenshots.
# Two outputs; the saved files' sizes and pixels against the compositor's
# own shot.  The KDE environment is a throw-away one, the session bus a
# private one.
#
#   screenshot.sh KWIN_WAYLAND WLTEST KSNAPSHOT KDE_PREFIX OUTDIR
# KDE_PREFIX: kdelibs, first in PATH and KDEDIRS (LD_LIBRARY_PATH as the
# caller sets it); KSNAPSHOT: the ksnapshot to test.
set -u
KWL=$1 WLTEST=$2 KSNAPSHOT=$3 PREFIX=$4 OUT=$5
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kshot.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
mkdir -p "$RUN/bin"; ln -s "$KSNAPSHOT" "$RUN/bin/ksnapshot"
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$RUN/bin:$PREFIX/bin:$PATH
export KDE_DEBUG=1 # no crash dialog: a crash shows as a window gone
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER KDE_FULL_SESSION
rm -f "${OUT:?}"/*.png "${OUT:?}"/*.log "${OUT:?}"/*.out
# a session bus of its own: nothing it may start (no service directories)
cat > "$RUN/bus.conf" <<CONF
<busconfig>
  <type>session</type>
  <listen>unix:path=$RUN/bus</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
CONF
dbus-daemon --config-file="$RUN/bus.conf" --nofork --nopidfile > "$OUT/dbus.log" 2>&1 &
BPID=$!
export DBUS_SESSION_BUS_ADDRESS=unix:path=$RUN/bus
for _ in $(seq 50); do [ -S "$RUN/bus" ] && break; sleep 0.1; done
kbuildsycoca --noincremental > "$OUT/kbuildsycoca.log" 2>&1
WLR_BACKENDS=headless WLR_RENDERER=${KWL_RENDERER:-pixman} WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
# ours NAME...: the processes of those names this test started
ours() {
  for p in $(pgrep -u "$(id -u)" "$1"); do
    { tr '\0' '\n' < /proc/$p/environ; } 2>/dev/null | grep -qx "KDETMP=$RUN/tmp" && echo $p
  done
}
cleanup() {
  kill $KPID 2>/dev/null; wait $KPID 2>/dev/null
  for p in $(ours 'kdeinit|dcopserver|klauncher|kded|kicker|kio|ksnapshot|wltest'); do kill $p 2>/dev/null; done
  kill $BPID 2>/dev/null
  sleep 0.5; rm -rf "${RUN:?}"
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
# until TENTHS COMMAND: the command succeeds within that time
until_() { for _ in $(seq "$1"); do eval "$2" && return 0; sleep 0.1; done; return 1; }
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
count() { grep -cE "$1" "$OUT/kwl.log"; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
DIR=$HOME/Pictures/Screenshots
files() { ls "$DIR" 2>/dev/null | wc -l; }
newest() { ls -t "$DIR"/*.png 2>/dev/null | head -1; }
# size FILE: "WxH"; px FILE X Y: "R G B"
size() { python3 -I -c "from PIL import Image; im = Image.open('$1'); print('%dx%d' % im.size)"; }
px() { python3 -I -c "from PIL import Image; im = Image.open('$1').convert('RGB'); print(*im.getpixel(($2, $3)))"; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
c exec "LD_BIND_NOW=true start_kdeinit_wrapper > $OUT/kdeinit.log 2>&1"
sleep 2
c move 640 360
c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest.log 2>&1"
check "a window maps" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland' 100"
W=$(last 'KWL: MAP [0-9]+ .*title=Qt 3 pe Wayland' | awk '{print $3}')
sleep 1

# ---- Shift+Print: all screens
c key shift+Print
check "Shift+Print: kwin_wayland starts ksnapshot --fullscreen" "waitfor '$OUT/kwl.log' 'KWL: SCREENSHOT --fullscreen'"
check "a file in Pictures/Screenshots" "until_ 100 '[ \$(files) -ge 1 ]'"
F=$(newest); cp "$F" "$OUT/fullscreen.png" 2>/dev/null
check "both outputs: 2560x720" "[ \"\$(size '$OUT/fullscreen.png')\" = 2560x720 ]"
shot first
check "its pixels are the screen's (the window's middle as the compositor's shot)" \
  "[ \"\$(px '$OUT/fullscreen.png' 640 360)\" = \"\$(px '$OUT/first.png' 640 360)\" ] && [ \"\$(px '$OUT/fullscreen.png' 20 20)\" = \"\$(px '$OUT/first.png' 20 20)\" ]"
check "the notification shows (a passive popup)" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*app_id=ksnapshot' 50"
c click 640 360; sleep 0.5

# ---- Alt+Print: the active window (its frame)
N=$(files)
c key alt+Print
check "Alt+Print: ksnapshot --window" "waitfor '$OUT/kwl.log' 'KWL: SCREENSHOT --window'"
check "a second file" "until_ 100 '[ \$(files) -gt $N ]'"
F=$(newest); cp "$F" "$OUT/window.png" 2>/dev/null
G=$(last "KWL: (MAP|SIZE) $W " | awk '{print $5}')
check "the window's size, decoration included (window $G, file $(size "$OUT/window.png" 2>/dev/null))" \
  "S=\$(size '$OUT/window.png'); [ \${S%x*} -ge \${G%x*} ] && [ \${S#*x} -gt \${G#*x} ]"

# ---- Print: an area, dragged
N=$(files)
c key Print
check "Print: ksnapshot --region" "waitfor '$OUT/kwl.log' 'KWL: SCREENSHOT --region'"
check "its window covers both outputs, without a frame" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ 0,0 2560x720 app_id=ksnapshot' 100"
sleep 1
c move 1200 100; c press left; c move 1300 200; c move 1400 250; c release left
check "a third file" "until_ 100 '[ \$(files) -gt $N ]'"
F=$(newest); cp "$F" "$OUT/region.png" 2>/dev/null
check "the area dragged: 200x150 across the outputs' edge" "[ \"\$(size '$OUT/region.png')\" = 200x150 ]"
check "no crash: ksnapshot logged none" "! grep -qiE 'crash|signal 11|SIGSEGV' '$OUT/kwl.log'"
ls -l "$DIR"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
