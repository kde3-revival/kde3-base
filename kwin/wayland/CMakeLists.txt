# kwin_wayland: KWin as a Wayland compositor on wlroots (stage F0,
# docs/kwin3-wayland-design.md in kde3-packaging)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)

# the server headers wlroots' own headers include, and ours (with code)
set(_kwl_protocols
  "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml"
  "${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml"
  "${CMAKE_CURRENT_SOURCE_DIR}/protocols/kde3-shell-v1.xml")
set(_kwl_protocol_headers "")
foreach(_xml ${_kwl_protocols})
  get_filename_component(_name "${_xml}" NAME_WE)
  set(_header "${CMAKE_CURRENT_BINARY_DIR}/${_name}-protocol.h")
  add_custom_command(OUTPUT "${_header}"
    COMMAND ${WAYLAND_SCANNER} server-header "${_xml}" "${_header}"
    DEPENDS "${_xml}" VERBATIM)
  list(APPEND _kwl_protocol_headers "${_header}")
endforeach()
# the interfaces of our own protocol, and of xdg-shell that it refers to
# (wlroots keeps its copy of xdg_toplevel_interface to itself; libwayland
# compares interfaces by name)
set(_kwl_kde3_shell_c "")
foreach(_xml "${CMAKE_CURRENT_SOURCE_DIR}/protocols/kde3-shell-v1.xml"
             "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
  get_filename_component(_name "${_xml}" NAME_WE)
  set(_code "${CMAKE_CURRENT_BINARY_DIR}/${_name}-protocol.c")
  add_custom_command(OUTPUT "${_code}"
    COMMAND ${WAYLAND_SCANNER} private-code "${_xml}" "${_code}"
    DEPENDS "${_xml}" VERBATIM)
  list(APPEND _kwl_kde3_shell_c "${_code}")
endforeach()

kde3_add_executable(kwin_wayland
  SOURCES
    main.cpp
    server.cpp
    kde3wm.cpp
    internal.cpp
    internaltest.cpp
    decoration.cpp
    windowmenu.cpp
    wltabbox.cpp
    ../screendesktops.cpp
    ${_kwl_protocol_headers}
    ${_kwl_kde3_shell_c}
  MOC
    server.h
    internaltest.h
    windowmenu.h
    wltabbox.h
  LINK
    KDE3::kdeui
    kdecorations
    PkgConfig::KWIN_WLROOTS
)
target_include_directories(kwin_wayland PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/..")

# the Wayland session (experimental): the display managers read
# kde3-wayland.desktop from /usr/share/wayland-sessions (the packages put
# it there; the X11 session's kde3.desktop is theirs too)
install(PROGRAMS startkde-wayland DESTINATION ${KDE3_BIN_INSTALL_DIR})
install(FILES kde3-wayland.desktop DESTINATION ${KDE3_DATA_ROOT_INSTALL_DIR}/wayland-sessions)

# test client of tests/tray.sh: a KSystemTray icon (on Wayland kdelibs'
# StatusNotifierItem, in kicker's system tray); not installed
kde3_add_executable(kwl_trayclient
  NO_INSTALL
  SOURCES
    tests/trayclient.cpp
  MOC
    tests/trayclient.h
  LINK
    KDE3::kdeui
)

# test client of tests/wm.sh: KWinModule and KWin::WindowInfo on
# kwin_wayland (kde3_wm_v1); not installed
kde3_add_executable(kwl_wmclient
  SOURCES
    tests/wmclient.cpp
  MOC
    tests/wmclient.h
  LINK
    KDE3::kdeui
    KDE3::kdecore
)
target_include_directories(kwl_wmclient PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
# kdelibs' desktops per monitor (KWinModule::screenDesktops(), 3.5.11): the
# client tests them where kdelibs has them
include(CheckCXXSourceCompiles)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_LIBRARIES KDE3::kdecore)
set(CMAKE_REQUIRED_QUIET TRUE)
check_cxx_source_compiles("
#include <kwin.h>
#include <kwinmodule.h>
int main() { KWinModule* m = 0; KWin::setScreenDesktop( 1, QPoint()); return m->screenDesktops().count(); }
" KWL_HAVE_SCREEN_DESKTOPS)
cmake_pop_check_state()
if(KWL_HAVE_SCREEN_DESKTOPS)
  target_compile_definitions(kwl_wmclient PRIVATE KWL_HAVE_SCREEN_DESKTOPS)
endif()

# test client of tests/csd.sh: a plain Wayland window with client side
# shadows (xdg_surface window geometry), as Chrome and GTK; not installed
pkg_check_modules(KWL_WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
if(KWL_WAYLAND_CLIENT_FOUND)
  set(_kwl_xdg_client_h "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-client-protocol.h")
  add_custom_command(OUTPUT "${_kwl_xdg_client_h}"
    COMMAND ${WAYLAND_SCANNER} client-header
      "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml" "${_kwl_xdg_client_h}"
    DEPENDS "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml" VERBATIM)
  add_executable(kwl_csdclient
    tests/csdclient.cpp
    "${_kwl_xdg_client_h}"
    "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-protocol.c")
  target_include_directories(kwl_csdclient PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries(kwl_csdclient PRIVATE PkgConfig::KWL_WAYLAND_CLIENT)
endif()
