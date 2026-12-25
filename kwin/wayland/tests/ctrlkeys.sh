#!/bin/bash
# Ctrl+letter on Wayland: the text of the key event is the control code
# (Ctrl+D: 0x04, as X11's XLookupString gives it), the key the letter.
# Qt's Wayland back end gave the letter as the text: Ctrl+D in Konsole
# typed "d".  Konsole runs a shell in raw mode that writes the bytes it
# gets.  (Shortcuts go by the key: quitdialog.sh's Ctrl+Shift+N.)
# The KDE environment is a throw-away one (HOME, KDEHOME, KDETMP,
# KDEVARTMP), the session bus a private one.
#
#   ctrlkeys.sh KWIN_WAYLAND KDE_PREFIX OUTDIR
# KDE_PREFIX: kdelibs, kdebase (Konsole); it comes first in PATH and
# KDEDIRS (LD_LIBRARY_PATH as the caller sets it).
set -u
KWL=$1 PREFIX=$2 OUT=$3
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kctrl.XXXXXX")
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
# a shell in raw mode: the bytes it gets from Konsole
printf 'stty raw -echo\nhead -c 4 | od -An -tx1 | tr -s " " | sed "s/^ //" > "%s/bytes"\nexec sleep 60\n' "$OUT" > "$RUN/raw.sh"
rm -f "${OUT:?}/bytes"
konsole -e sh "$RUN/raw.sh" > "$OUT/konsole.log" 2>&1 &
KO=$!
check "Konsole maps" "waitfor '$OUT/kwl.log' 'KWL: MAP [0-9]+ .*app_id=konsole'"
WIN=$(grep -m1 -oE 'KWL: MAP [0-9]+ .*app_id=konsole' "$OUT/kwl.log" | awk '{ print $3 }')
check "Konsole has the focus" "waitfor '$OUT/kwl.log' 'KWL: FOCUS $WIN\$'"
sleep 1.5
c type a; sleep 0.3
c key ctrl+d; sleep 0.3
c key ctrl+a; sleep 0.3
c type b
for _ in $(seq 50); do [ -s "$OUT/bytes" ] && break; sleep 0.1; done
BYTES=$(cat "$OUT/bytes" 2>/dev/null)
check "the bytes: a, Ctrl+D 04, Ctrl+A 01, b (got: $BYTES)" "[ '$BYTES' = '61 04 01 62' ]"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
