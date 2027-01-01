if(RIOX_PORTAL)
    pkg_check_modules(PORTAL REQUIRED IMPORTED_TARGET libportal libpipewire-0.3)
    riox_backend(riox-portal media/portal.cpp media/gnome_capture.cpp)
    target_link_libraries(riox-portal PRIVATE PkgConfig::GIO PkgConfig::XMEDIA PkgConfig::PORTAL)
endif()
find_path(PLASMA_PROTOCOLS plasma-window-management.xml
          PATH_SUFFIXES share/plasma-wayland-protocols)
set(kde_capture_default OFF)
if(RIOX_PORTAL AND PLASMA_PROTOCOLS)
    set(kde_capture_default ON)
endif()
option(RIOX_KDE_CAPTURE "KWin automatic sharing via native Wayland protocols" ${kde_capture_default})
if(RIOX_PORTAL AND RIOX_KDE_CAPTURE)
    if(NOT PLASMA_PROTOCOLS)
        message(FATAL_ERROR "Install plasma-wayland-protocols for KWin capture")
    endif()
    find_program(WL_SCANNER wayland-scanner REQUIRED)
    pkg_check_modules(WLCLIENT REQUIRED IMPORTED_TARGET wayland-client>=1.20)
    foreach(protocol plasma-window-management zkde-screencast-unstable-v1)
        set(xml "${PLASMA_PROTOCOLS}/${protocol}.xml")
        set(header "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-client-protocol.h")
        set(code "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-protocol.c")
        add_custom_command(OUTPUT "${header}" "${code}"
            COMMAND "${WL_SCANNER}" client-header "${xml}" "${header}"
            COMMAND "${WL_SCANNER}" private-code "${xml}" "${code}"
            DEPENDS "${xml}" VERBATIM)
        target_sources(riox-portal PRIVATE "${header}" "${code}")
    endforeach()
    target_compile_definitions(riox-portal PRIVATE RIOX_KDE_CAPTURE)
    target_sources(riox-portal PRIVATE media/kde_capture.cpp)
    target_include_directories(riox-portal PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(riox-portal PRIVATE PkgConfig::WLCLIENT)
    install(FILES kde/org.cirnobox.Riox.KWin.desktop.in DESTINATION share/riox/kwin)
endif()
# Ship user-installable bundles, never auto-enable them in the desktop session.
set(gnome_src "${CMAKE_CURRENT_SOURCE_DIR}/gnome/riox@cirnobox.org")
set(gnome_archive "${CMAKE_CURRENT_BINARY_DIR}/riox@cirnobox.org.shell-extension.zip")
add_custom_command(OUTPUT "${gnome_archive}"
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${gnome_archive}" --format=zip
            metadata.json extension.js windows.js
    DEPENDS "${gnome_src}/metadata.json" "${gnome_src}/extension.js" "${gnome_src}/windows.js"
    WORKING_DIRECTORY "${gnome_src}" VERBATIM)
add_custom_target(riox_gnome DEPENDS "${gnome_archive}")
add_dependencies(rioxd riox_gnome)
install(FILES "${gnome_archive}" DESTINATION share/riox/gnome)
if(BUILD_TESTING AND RIOX_NODE)
    add_test(NAME gnome_extension COMMAND "${RIOX_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/gnome/test-extension.mjs")
endif()
