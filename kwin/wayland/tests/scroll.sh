#!/bin/bash
# Scrolling on Wayland: QWidget::scroll() copies the pixels in the top
# level's backing store and paints only what scrolled in.  A long text
# (kwl_wmclient's "text") scrolled with the wheel, down and up, on both
# outputs (its window at x 300 and right of 1280): what the compositor
# shows of the viewport must be what the viewport paints afresh
# (QPixmap::grabWidget()).  Before, the copy was clipped with the screen's
# coordinates in the backing store's: only the strips scrolled in moved.
#
#   scroll.sh KWIN_WAYLAND KWL_WMCLIENT OUTDIR
set -u
KWL=$1 WMC=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kscr.XXXXXX")
mkfifo "$RUN/ctl" "$RUN/wm"
mkdir -p "$RUN/home/.kde3" "$RUN/tmp" "$RUN/var"; chmod 700 "$RUN/tmp" "$RUN/var"
export XDG_RUNTIME_DIR=$RUN XKB_DEFAULT_LAYOUT=ro LANG=ro_RO.UTF-8 LC_ALL=ro_RO.UTF-8
export HOME=$RUN/home KDEHOME=$RUN/home/.kde3 KDETMP=$RUN/tmp KDEVARTMP=$RUN/var
. "$(dirname "$0")/qtrc.sh"; kwl_qtrc "$HOME"
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER
rm -f "$OUT"/*.png "$OUT"/*.out "$OUT"/*.log "$OUT"/wm.err
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
trap 'exec 3>&- 2>/dev/null; kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "$RUN"' EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
SAPI=0
scheck() { if [ $SAPI = 1 ]; then check "$@"; else echo "SKIP $1 (kdelibs without KWinModule::screenDesktops())"; fi; }
c() { timeout 3 sh -c "echo '$*' > '$RUN/ctl'"; sleep "${W:-0.4}"; }
waitfor() {
  for _ in $(seq 50); do grep -qE "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done
  return 1
}
last() { grep -E "$1" "$OUT/kwl.log" | tail -1; }
shot() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"; }
w() { echo "$*" >&3; sleep "${W:-0.4}"; }
# a new listing (also from a subshell: counted in wm.out)
list() {
  local n=$(( $(grep -c '^WM: END' "$OUT/wm.out") + 1 )); echo list >&3
  for _ in $(seq 50); do [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $n ] && break; sleep 0.1; done
  awk -v n=$n '/^WM: END/ {k++} k == n - 1 && !/^WM: END/' "$OUT/wm.out" > "$OUT/list.out"
  [ "$(grep -c '^WM: END' "$OUT/wm.out")" -ge $n ]
}
win() { grep -E "^WM: WIN $1 " "$OUT/list.out"; }
root() { grep -qE "^WM: $1" "$OUT/list.out"; }
seen() { waitfor "$OUT/wm.out" "$1"; }
# the client's QDesktopWidget now (WM: QSCREENS WxH n x,y wxh...)
qscreens() { M=$(grep -c '^WM: QSCREENS' "$OUT/wm.out"); echo qscreens >&3
  for _ in $(seq 30); do [ "$(grep -c '^WM: QSCREENS' "$OUT/wm.out")" -gt $M ] && break; sleep 0.1; done
  grep '^WM: QSCREENS' "$OUT/wm.out" | tail -1 | grep -qx "WM: QSCREENS $1"; }
# geom of window $1 in a new listing: x,y wxh
geom() { list && win "$1" | sed 's/.* geom=\([-0-9]*,[-0-9]*\) \([0-9]*x[0-9]*\) .*/\1 \2/'; }
xof() { geom "$1" | cut -d, -f1; }

# same SHOT GRAB: the viewport in the compositor's shot (both outputs side
# by side: shot is the first output, shot2 the second) is the client's grab
same() { python3 -I - "$OUT/$1.png" "$OUT/$1-2.png" "$OUT/$2.png" "$3" <<'PY'
import sys
from PIL import Image, ImageChops
a, b, grab, where = sys.argv[1:5]
x, y = map(int, where.split(','))
s1, s2 = Image.open(a).convert('RGB'), Image.open(b).convert('RGB')
screen = Image.new('RGB', (s1.width + s2.width, max(s1.height, s2.height)))
screen.paste(s1, (0, 0)); screen.paste(s2, (s1.width, 0))
g = Image.open(grab).convert('RGB')
part = screen.crop((x, y, x + g.width, y + g.height))
d = ImageChops.difference(part, g).convert('L').point(lambda v: 255 if v > 40 else 0)
n = sum(1 for v in d.getdata() if v)
print('differing pixels: %d of %d' % (n, g.width * g.height))
sys.exit(0 if n < g.width * g.height // 200 else 1)
PY
}
shots() { c shot "$OUT/$1.png"; waitfor "$OUT/kwl.log" "SHOT $OUT/$1.png"
  c shot "$OUT/$1-2.png" HEADLESS-2; waitfor "$OUT/kwl.log" "SHOT $OUT/$1-2.png"; }
grab() { local n=$(( $(grep -c '^WM: TEXTGRAB' "$OUT/wm.out") + 1 )); w textgrab "$OUT/$1.png"
  for _ in $(seq 50); do [ "$(grep -c '^WM: TEXTGRAB' "$OUT/wm.out")" -ge $n ] && break; sleep 0.1; done
  G=$(grep '^WM: TEXTGRAB' "$OUT/wm.out" | tail -1); AT=$(echo "$G" | awk '{print $3}'); CY=$(echo "$G" | awk '{print $5}'); }

waitfor "$OUT/kwl.log" "STARTED" || { echo "FAIL kwin_wayland does not start"; cat "$OUT/kwl.log"; exit 1; }
exec 3<> "$RUN/wm"
c exec "QT3_PLATFORM=wayland $WMC < $RUN/wm > $OUT/wm.out 2> $OUT/wm.err"
check "the client starts" "waitfor '$OUT/wm.out' 'WM: READY'"
for at in "300 150" "1700 150"; do
  set -- $at; X=$1; Y=$2
  w text $X $Y
  check "the text window maps (at $X,$Y)" "waitfor '$OUT/kwl.log' 'KWL: (MAP|MOVED) [0-9]+ .*$X,$Y'"
  sleep 1
  c move $((X + 200)) $((Y + 200))
  c wheel $((X + 200)) $((Y + 200)) 3; sleep 0.6
  grab down-$X; shots screen-down-$X
  check "wheel down: scrolled (contentsY $CY), all of the viewport moved (at $AT)" \
    "[ \"\$CY\" -gt 0 ] && same screen-down-$X down-$X $AT"
  c wheel $((X + 200)) $((Y + 200)) -1; sleep 0.6
  grab up-$X; shots screen-up-$X
  check "wheel up: all of the viewport moved (contentsY $CY)" "same screen-up-$X up-$X $AT"
done

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
