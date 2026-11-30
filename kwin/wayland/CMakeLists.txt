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
# the interface of our own protocol (wlroots has the others)
set(_kwl_kde3_shell_c "${CMAKE_CURRENT_BINARY_DIR}/kde3-shell-v1-protocol.c")
add_custom_command(OUTPUT "${_kwl_kde3_shell_c}"
  COMMAND ${WAYLAND_SCANNER} private-code "${CMAKE_CURRENT_SOURCE_DIR}/protocols/kde3-shell-v1.xml"
    "${_kwl_kde3_shell_c}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/protocols/kde3-shell-v1.xml" VERBATIM)

kde3_add_executable(kwin_wayland
  SOURCES
    main.cpp
    server.cpp
    internal.cpp
    internaltest.cpp
    decoration.cpp
    ${_kwl_protocol_headers}
    ${_kwl_kde3_shell_c}
  MOC
    server.h
    internaltest.h
  LINK
    KDE3::kdeui
    kdecorations
    PkgConfig::KWIN_WLROOTS
)
target_include_directories(kwin_wayland PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/..")
