# Sourced by the tests: Qt 3's settings in the test's empty HOME, as a KDE
# session has them (~/.qt/qtrc written by kcontrol): Plastik and Sans Serif
# 10 (Noto Sans), the style plugins from $KDEDIRS.  Without them Qt falls
# back to its Windows style and Helvetica (Nimbus Sans: the text sits high
# in buttons), which no KDE session shows.
#   kwl_qtrc HOME
kwl_qtrc() {
  local plugins="" d
  for d in $(echo "${KDEDIRS:-}" | tr ':' ' '); do
    [ -d "$d/lib/kde3/plugins" ] && plugins="$plugins$d/lib/kde3/plugins/:"
  done
  mkdir -p "$1/.qt"
  {
    echo "[3.3]"
    [ -n "$plugins" ] && echo "libraryPath=${plugins%:}"
    echo
    echo "[General]"
    echo "font=Sans Serif,10,-1,5,50,0,0,0,0,0"
    [ -n "$plugins" ] && echo "style=plastik"
    echo "useXft=true"
    echo "enableXft=true"
  } > "$1/.qt/qtrc"
}
