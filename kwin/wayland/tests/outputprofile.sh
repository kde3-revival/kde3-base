#!/bin/bash
# kwin_wayland places the monitors as KDE's display settings say
# (displayrc, the profile of the set of connected monitors, as kcontrol's
# display module and the X11 session's krandrstartup use it), not in the
# order they came.  Headless outputs have no EDID: their identities are
# "connector-HEADLESS-n".
#
#   outputprofile.sh KWIN_WAYLAND OUTDIR
set -u
KWL=$1 OUT=$2
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
RUN=$(mktemp -d "${TMPDIR:-/tmp}/kprof.XXXXXX")
mkfifo "$RUN/ctl"
mkdir -p "$RUN/home/.kde3/share/config"
export XDG_RUNTIME_DIR=$RUN HOME=$RUN/home KDEHOME=$RUN/home/.kde3 LANG=C LC_ALL=C
unset DISPLAY WAYLAND_DISPLAY
cat > "$KDEHOME/share/config/displayrc" <<'EOF'
[Profile connector-HEADLESS-1+connector-HEADLESS-2]
Outputs=connector-HEADLESS-2,connector-HEADLESS-1
connector-HEADLESS-1:Connector=HEADLESS-1
connector-HEADLESS-1:Enabled=true
connector-HEADLESS-1:Position=1280,0
connector-HEADLESS-2:Connector=HEADLESS-2
connector-HEADLESS-2:Enabled=true
connector-HEADLESS-2:Position=0,0
EOF
rm -f "${OUT:?}"/*.log
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=0 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
cleanup() { exec 9>&- 2>/dev/null; kill $KPID 2>/dev/null; wait $KPID 2>/dev/null; rm -rf "${RUN:?}"; }
trap cleanup EXIT

FAILS=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
check() { if eval "$2"; then pass "$1"; else fail "$1"; fi; }
waitfor() { for _ in $(seq 50); do grep -qE "$2" "$1" && return 0; sleep 0.1; done; return 1; }
# the last LAYOUT line of an output
layout() { grep "KWL: LAYOUT $1 " "$OUT/kwl.log" | tail -1 | awk '{ print $4, $5 }'; }

for _ in $(seq 50); do grep -q STARTED "$OUT/kwl.log" && break; sleep 0.1; done
grep -q STARTED "$OUT/kwl.log" || { echo "FAIL kwin_wayland does not start"; exit 1; }
exec 9> "$RUN/ctl"
echo "output add 1280x720" >&9
check "one output (no profile for it): at 0,0" "waitfor '$OUT/kwl.log' 'KWL: LAYOUT HEADLESS-1 0,0 1280x720'"
echo "output add 1280x720" >&9
check "the second output: the profile puts it left" \
  "waitfor '$OUT/kwl.log' 'KWL: LAYOUT HEADLESS-2 ' && sleep 0.3 && [ \"\$(layout HEADLESS-2)\" = '0,0 1280x720' ]"
check "... and the first one right of it" "[ \"\$(layout HEADLESS-1)\" = '1280,0 1280x720' ]"
echo "output remove HEADLESS-2" >&9
check "the left one gone: the other one alone, at 0,0" \
  "waitfor '$OUT/kwl.log' 'KWL: OUTPUT GONE HEADLESS-2' && sleep 0.3 && [ \"\$(layout HEADLESS-1)\" = '0,0 1280x720' ]"
grep -E "KWL: (LAYOUT|PROFILE)" "$OUT/kwl.log"

# both monitors there at the start (a login): placed before KGlobal's
# instance exists, the profile applies once it does
exec 9>&-
kill $KPID; wait $KPID 2>/dev/null
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 \
  KWIN_WAYLAND_CONTROL=$RUN/ctl "$KWL" > "$OUT/kwl.log" 2>&1 &
KPID=$!
check "kwin_wayland starts with two outputs" "waitfor '$OUT/kwl.log' 'STARTED'"
check "at the start too: the second one left, the first right of it" \
  "sleep 0.3 && [ \"\$(layout HEADLESS-2)\" = '0,0 1280x720' ] && [ \"\$(layout HEADLESS-1)\" = '1280,0 1280x720' ]"

echo "FAILS: $FAILS"
[ $FAILS = 0 ]
