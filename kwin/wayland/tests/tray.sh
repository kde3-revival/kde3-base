#!/bin/bash
# The system tray on Wayland: a KSystemTray icon (kdelibs: a
# StatusNotifierItem on the session bus, its menu as dbusmenu) in kicker's
# system tray applet (the StatusNotifierWatcher and host), on kwin_wayland.
# The icon is not a window; kicker shows its pixmap and tooltip; a left
# click hides and shows the program's window (KSystemTray's own click), the
# wheel and the middle button reach the icon; a right click shows the menu
# as kicker's popup, whose item runs the program's action (its icon then
# changes in the tray); a submenu and a check mark; KSystemTray's own items
# (Minimize, Quit) after the program's; the icon hidden and
# shown again leaves and comes back, also when kicker starts again.
# The KDE environment is a throw-away one (HOME, KDEHOME, KDETMP,
# KDEVARTMP), the session bus a private one.
#
#   tray.sh KWIN_WAYLAND TRAYCLIENT KDE_PREFIX OUTDIR
# TRAYCLIENT: kwl_trayclient; KDE_PREFIX: kicker built for Wayland; it
# comes first in PATH and KDEDIRS (LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 TRAYCLIENT=$2 PREFIX=$3 OUT=$4
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/ktray.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
export KDEDIRS=$PREFIX${KDEDIRS:+:$KDEDIRS} PATH=$PREFIX/bin:$PATH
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
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=1 \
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
  for p in $(ours 'kdeinit|dcopserver|klauncher|kded|kicker|kio|kwl_trayclient'); do kill $p 2>/dev/null; done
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
# box SHOT R G B: the box of the pixels of that colour in the panel, "x0 y0 x1 y1"
box() { python3 -I -c "
from PIL import Image
im = Image.open('$OUT/$1.png').convert('RGB')
px = im.load(); w, h = im.size
pts = [(x, y) for y in range($KY, min(h, $KY + $KH)) for x in range(w) if px[x, y] == ($2, $3, $4)]
if pts: print(min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts))"; }
# the watcher's items, the item's properties, its menu
items() { gdbus call --session -d org.kde.StatusNotifierWatcher -o /StatusNotifierWatcher \
  -m org.freedesktop.DBus.Properties.Get org.kde.StatusNotifierWatcher RegisteredStatusNotifierItems 2>&1; }
item() { items | grep -oE ':[0-9]+\.[0-9]+' | head -1; }
prop() { gdbus call --session -d "$(item)" -o /StatusNotifierItem \
  -m org.freedesktop.DBus.Properties.Get org.kde.StatusNotifierItem "$1" 2>&1; }
layout() { gdbus call --session -d "$(item)" -o /MenuBar -m com.canonical.dbusmenu.GetLayout -- 0 -1 '[]' 2>&1; }
apps() { count 'KWL: MAP [0-9]+ .*app_id=kwl_trayclient '; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
c move 640 360
c exec "LD_BIND_NOW=true start_kdeinit_wrapper > $OUT/kdeinit.log 2>&1; kicker > $OUT/kicker.log 2>&1"
check "kicker maps its panel" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ 0,[0-9]+ 1280x[0-9]+ app_id=kicker ' 300"
K=$(last 'KWL: MAP [0-9]+ 0,[0-9]+ 1280x[0-9]+ app_id=kicker ' | awk '{print $3}')
KY=$(last "KWL: MAP $K " | awk '{print $4}' | cut -d, -f2)
KH=$(last "KWL: MAP $K " | awk '{print $5}' | cut -dx -f2)
check "kicker's system tray is the StatusNotifierWatcher" "until_ 100 'items | grep -q \"^(<\"'"
sleep 1

# ---- the program, its window and its icon
c exec "QT3_PLATFORM=wayland $TRAYCLIENT > $OUT/trayclient.out 2>&1"
check "the program's window maps" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*title=Tray main' 100"
M=$(last 'KWL: MAP [0-9]+ .*title=Tray main' | awk '{print $3}')
check "its icon is a StatusNotifierItem the watcher has" "until_ 50 '[ -n \"\$(item)\" ]'"
sleep 1
check "the icon is not a window, nor a popup" "[ \$(apps) -eq 1 ] && [ \$(count 'POPUP MAP') -eq 0 ]"
check "its pixmap: 22x22, the icon's" "prop IconPixmap | grep -q '(22, 22, \[byte 0x00'"
check "its title and tooltip" "prop ToolTip | grep -q \"'kwl_trayclient', 'Tray tooltip'\""
check "its menu: dbusmenu at /MenuBar" "prop Menu | grep -q \"objectpath '/MenuBar'\""
L=$(layout)
echo "$L" > "$OUT/layout.out"
check "the menu: its items, a check mark, a submenu (titles left out)" \
  "grep -q \"'label': <'_First'>\" '$OUT/layout.out' && grep -q \"'toggle-state': <1>\" '$OUT/layout.out' && grep -q \"'label': <'Deep'>\" '$OUT/layout.out' && grep -q \"'children-display': <'submenu'>\" '$OUT/layout.out' && ! grep -q 'kwl_trayclient' '$OUT/layout.out'"
shot icon
B=$(box icon 255 0 0)
check "kicker's tray shows the icon: a red square in the panel ($B)" "[ -n \"$B\" ]"
read -r X0 Y0 X1 Y1 <<< "${B:-0 0 0 0}"
IX=$(( (X0 + X1) / 2 )) IY=$(( (Y0 + Y1) / 2 ))

# ---- clicks
c move "$IX" "$IY"
sleep 1.5
shot tooltip
c click "$IX" "$IY"
check "a left click reaches the icon (Activate)" "waitfor '$OUT/trayclient.out' '^PRESS 1\$'"
check "and hides the program's window (KSystemTray's click)" "waitfor '$OUT/kwl.log' 'KWL: UNMAP $M\$'"
c click "$IX" "$IY"
check "another shows it again" "until_ 50 '[ \$(count \"title=Tray main\") -ge 2 ]'"
c wheel "$IX" "$IY" -2
check "the wheel reaches the icon (Scroll)" "waitfor '$OUT/trayclient.out' '^WHEEL -?[0-9]+\$'"
P0=$(count 'POPUP MAP')
A0=$(apps)
c click "$IX" "$IY" middle
check "the middle button too (SecondaryActivate)" "waitfor '$OUT/trayclient.out' '^PRESS 4\$'"
sleep 0.5
check "the menu KSystemTray shows for it is not shown (no window to pop up from)" \
  "[ \$(count 'POPUP MAP') -eq $P0 ] && [ \$(apps) -eq $A0 ]"

# ---- the menu: kicker's popup
c click "$IX" "$IY" right
check "a right click shows the menu: kicker's popup, with a grab" "until_ 50 '[ \$(count \"POPUP MAP [0-9]+x[0-9]+ grab\") -gt 0 ]'"
check "the program's own menu is not shown" "[ \$(apps) -eq $A0 ]"
sleep 0.5
shot menu
c key Down
c key Return
check "KSystemTray's own items come after the program's" \
  "grep -q \"'label': <'_Minimize'>\" '$OUT/layout.out' && grep -q \"'label': <'_Quit'>\" '$OUT/layout.out'"
check "its first item runs the program's action" "waitfor '$OUT/trayclient.out' '^ACTION first\$'"
sleep 3
shot changed
check "the icon changes in the tray (NewIcon): blue where it was red" \
  "[ -n \"\$(box changed 0 0 255)\" ] && [ -z \"\$(box changed 255 0 0)\" ]"
check "the tooltip too (NewToolTip)" "prop ToolTip | grep -q 'Changed tooltip'"
c click "$IX" "$IY" right
sleep 1
c key Down
c key Down
c key Return
check "the check mark's item toggles it" "waitfor '$OUT/trayclient.out' '^ACTION toggle 0\$'"
check "and the menu says so" "layout | grep -q \"'toggle-state': <0>\""
c click "$IX" "$IY" right
sleep 1
c key Down
c key Down
c key Down
c key Right
sleep 0.5
shot submenu
c key Return
check "the submenu's item runs its action" "waitfor '$OUT/trayclient.out' '^ACTION deep\$'"

# ---- the icon hidden: it leaves the tray, and comes back
c click "$IX" "$IY" right
sleep 1
for k in Down Down Down Down; do c key $k; done
c key Return
check "the icon hidden (KSystemTray::hide()) leaves the watcher" \
  "waitfor '$OUT/trayclient.out' '^ACTION hide\$' && until_ 30 '[ -z \"\$(item)\" ]'"
sleep 0.5
shot hidden
check "and the tray" "[ -z \"\$(box hidden 0 0 255)\" ]"
check "shown again, it comes back" "waitfor '$OUT/trayclient.out' '^SHOW\$' 60 && until_ 30 '[ -n \"\$(item)\" ]'"
sleep 1
shot back
check "in the tray too" "[ -n \"\$(box back 0 0 255)\" ]"

# ---- kicker starts again: the icon registers with the new watcher
for p in $(ours '^kicker$'); do kill "$p"; done
check "kicker gone, no watcher" "until_ 50 'items | grep -q \"ServiceUnknown\"'"
c exec "kicker > $OUT/kicker2.log 2>&1"
check "kicker again: the icon registers again" "until_ 150 '[ -n \"\$(item)\" ]'"
sleep 3
shot restarted
check "and shows in its tray" "[ -n \"\$(box restarted 0 0 255)\" ]"
check "the program lived through it all" "[ -n \"\$(ours '^kwl_trayclient$')\" ]"

echo "FAILS $FAILS"
[ $FAILS -eq 0 ]
