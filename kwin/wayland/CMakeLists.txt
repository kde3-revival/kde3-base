# kwin_wayland: KWin as a Wayland compositor on wlroots (stage F0,
# docs/kwin3-wayland-design.md in kde3-packaging)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)

# the server headers wlroots' own headers include
set(_kwl_protocols
  "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
set(_kwl_protocol_headers "")
foreach(_xml ${_kwl_protocols})
  get_filename_component(_name "${_xml}" NAME_WE)
  set(_header "${CMAKE_CURRENT_BINARY_DIR}/${_name}-protocol.h")
  add_custom_command(OUTPUT "${_header}"
    COMMAND ${WAYLAND_SCANNER} server-header "${_xml}" "${_header}"
    DEPENDS "${_xml}" VERBATIM)
  list(APPEND _kwl_protocol_headers "${_header}")
endforeach()

kde3_add_executable(kwin_wayland
  SOURCES
    main.cpp
    server.cpp
    internal.cpp
    internaltest.cpp
    ${_kwl_protocol_headers}
  MOC
    server.h
    internaltest.h
  LINK
    KDE3::kdecore
    PkgConfig::KWIN_WLROOTS
)
target_include_directories(kwin_wayland PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
