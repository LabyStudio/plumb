cmake_minimum_required(VERSION 3.24)
project(plumb VERSION 1.0.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(ECMQmlModule)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core Gui Quick Qml DBus WaylandScannerTools)
find_package(KF6 REQUIRED COMPONENTS Service CoreAddons IconThemes)
find_package(Plasma REQUIRED)
find_package(PlasmaQuick REQUIRED)
# Where libplasma was packaged without a configuration name (Arch), link that build,
# never a stray Debug build an old manual install may have left next to it: its old
# sonames would keep the plugin from loading. Elsewhere CMake's normal choice stands.
# Whatever the build type is called: distribution packages use "None", for example.
string(TOUPPER "${CMAKE_BUILD_TYPE}" _build_type)
set(_build_types RELEASE RELWITHDEBINFO MINSIZEREL DEBUG NONE ${_build_type})
list(REMOVE_DUPLICATES _build_types)
foreach(t Plasma::Plasma Plasma::PlasmaQuick)
    get_target_property(_configs ${t} IMPORTED_CONFIGURATIONS)
    if("NOCONFIG" IN_LIST _configs)
        foreach(cfg ${_build_types})
            set_property(TARGET ${t} PROPERTY MAP_IMPORTED_CONFIG_${cfg} NOCONFIG)
        endforeach()
    endif()
endforeach()
# plasma-shell.xml: PlasmaQuick's header for the popup role needs its generated header.
find_path(PLASMA_SHELL_PROTOCOL_DIR plasma-shell.xml
          HINTS ${PLASMA_WAYLAND_PROTOCOLS_DIR} PATH_SUFFIXES share/plasma-wayland-protocols REQUIRED)
find_package(LibTaskManager REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)

# The engine (PipeWire graph, routing rules, app identification) as a QML plugin
# that the applet below imports. It runs inside plasmashell, like Plasma's own
# volume applet does with its audio backend.
ecm_add_qml_module(plumbplugin URI "de.labystudio.plumb.private" VERSION 1.0 GENERATE_PLUGIN_SOURCE)
target_sources(plumbplugin PRIVATE
    src/qmltypes.h
    src/pwgraph.cpp src/pwgraph.h
    src/router.cpp src/router.h
    src/appinfo.cpp src/appinfo.h
    src/windowindex.cpp src/windowindex.h
    src/popuprole.cpp src/popuprole.h
    src/mediainfo.cpp src/mediainfo.h
)
# Only the headers: Plumb passes the popup role to libplasma, which speaks the
# protocol itself, so none of the protocol code is compiled in here.
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
set(_proto ${PLASMA_SHELL_PROTOCOL_DIR}/plasma-shell.xml)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/wayland-plasma-shell-client-protocol.h ${CMAKE_CURRENT_BINARY_DIR}/qwayland-plasma-shell.h
    COMMAND ${WAYLAND_SCANNER} client-header ${_proto} ${CMAKE_CURRENT_BINARY_DIR}/wayland-plasma-shell-client-protocol.h
    COMMAND $<TARGET_FILE:Qt6::qtwaylandscanner> client-header ${_proto} > ${CMAKE_CURRENT_BINARY_DIR}/qwayland-plasma-shell.h
    DEPENDS ${_proto}
    VERBATIM)
target_sources(plumbplugin PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/qwayland-plasma-shell.h ${CMAKE_CURRENT_BINARY_DIR}/wayland-plasma-shell-client-protocol.h)
target_include_directories(plumbplugin PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(plumbplugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(plumbplugin PRIVATE
    Qt6::Core Qt6::Gui Qt6::Quick Qt6::Qml Qt6::DBus
    Plasma::PlasmaQuick
    KF6::Service KF6::CoreAddons KF6::IconThemes
    PW::LibTaskManager
    PkgConfig::PIPEWIRE
)
ecm_finalize_qml_module(plumbplugin DESTINATION ${KDE_INSTALL_QMLDIR})

# The system tray applet itself (QML package).
plasma_install_package(package de.labystudio.plumb)

install(FILES data/icons/de.labystudio.plumb.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
install(FILES data/icons/plumb-tray-symbolic.svg data/icons/plumb-tray-active-symbolic.svg
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/status)
