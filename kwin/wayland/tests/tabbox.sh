#!/bin/bash
# kwin_wayland TabBox test (stage F2): KWin's Alt+Tab list in the order of
# the focus chain, Alt+Tab, Alt+Shift+Tab, several steps while Alt is held,
# Escape, a minimized window, a click on an entry.  Headless; the
# requirements of decorations.sh.
#
#   tabbox.sh KWIN_WAYLAND WLTEST OUTDIR
set -u
KWL=$1 WLTEST=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kwt.XXXXXX")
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
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
focused() { grep 'KWL: FOCUS' "$OUT/kwl.log" | tail -1 | awk '{print $3}'; }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
for i in 1 2 3; do
  c exec "QT3_PLATFORM=wayland $WLTEST > $OUT/wltest$i.out 2>&1"
  waitfor "$OUT/kwl.log" "KWL: FOCUS $i" || fail "window $i maps and takes the focus"
done
sleep 0.5
# the focus chain is now 3 2 1

c key alt+Tab
check "Alt+Tab: the previously active window (2)" "waitfor '$OUT/kwl.log' 'KWL: TABBOX CHOOSE 2' && [ \$(focused) = 2 ]"
# chain: 2 3 1
c keydown alt; c key Tab
check "Alt held, Tab: the TabBox shows, at 3" "waitfor '$OUT/kwl.log' 'KWL: TABBOX 3' && grep -qE 'KWL: INTERNAL MAP [0-9]+ [0-9]+,[0-9]+ ' '$OUT/kwl.log'"
c key Tab
check "Tab again: 1" "waitfor '$OUT/kwl.log' 'KWL: TABBOX 1'"
shot 01-tabbox
check "no key reached a client meanwhile" "! grep -q 'KEY' '$OUT/wltest1.out' '$OUT/wltest2.out' '$OUT/wltest3.out'"
c keyup alt
check "letting Alt go activates 1" "waitfor '$OUT/kwl.log' 'KWL: TABBOX CHOOSE 1' && [ \$(focused) = 1 ]"
# chain: 1 2 3

c keydown alt; c key shift+Tab; c keyup alt
check "Alt+Shift+Tab goes backwards: 3" "waitfor '$OUT/kwl.log' 'KWL: TABBOX CHOOSE 3' && [ \$(focused) = 3 ]"
# chain: 3 1 2

c keydown alt; c key Tab; c key Escape; c keyup alt
check "Escape cancels: the focus stays on 3" "waitfor '$OUT/kwl.log' 'KWL: TABBOX CANCEL' && [ \$(focused) = 3 ]"

# ---- a minimized window is in the list and comes back
c key alt+F3; c key n
check "window 3 minimized from its menu" "waitfor '$OUT/kwl.log' 'KWL: MINIMIZE 3'"
# chain: 1 2 3 (3 minimized; the focus went to 1)
c keydown alt; c key Tab; c key Tab; shot 02-minimized; c keyup alt
check "the minimized window is chosen and shown again" "waitfor '$OUT/kwl.log' 'KWL: TABBOX CHOOSE 3' && [ \$(focused) = 3 ]"

# ---- a click on an entry
c keydown alt; c key Tab
T=$(grep -E 'KWL: INTERNAL MAP [0-9]+ [0-9]+,[0-9]+ [0-9]+x[0-9]+$' "$OUT/kwl.log" | tail -1 | awk '{print $5, $6}' | tr ',x' '  ')
set -- $T
# the first entry (the active window, 3), 36 px lines inside a 2+2 px frame
c click $(( $1 + 60 )) $(( $2 + 4 + 18 ))
# (3 was chosen twice before: Alt+Shift+Tab, the minimized window)
check "a click on the first entry activates it" "sleep 0.3; [ \$(grep -c 'KWL: TABBOX CHOOSE 3' '$OUT/kwl.log') -eq 3 ] && [ \$(focused) = 3 ]"
c keyup alt

c key ctrl+alt+BackSpace
check "Ctrl+Alt+Backspace quits" "for i in \$(seq 30); do kill -0 $KPID 2>/dev/null || break; sleep 0.1; done; ! kill -0 $KPID 2>/dev/null"
grep -E 'KWL: ERROR' "$OUT/kwl.log" && fail "errors in kwl.log"
echo "FAILS: $FAILS"
exit $((FAILS != 0))
