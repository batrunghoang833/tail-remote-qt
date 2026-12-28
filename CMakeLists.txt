cmake_minimum_required(VERSION 3.22)
project(tailremote-qt VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(QT_NO_PRIVATE_MODULE_WARNING ON)

if(MSVC)
    add_compile_options(/utf-8 /permissive-)
endif()

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Network
    WebSockets
    WebEngineCore
    WebEngineWidgets
    Svg
)

set(PLATFORM_EXTRA_SOURCES)
set(PLATFORM_EXTRA_LIBS)
set(PLATFORM_EXTRA_INCS)
set(PLATFORM_EXTRA_DEFS)

if(UNIX AND NOT APPLE)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    find_program(WAYLAND_SCANNER_EXECUTABLE NAMES wayland-scanner)
    find_package(Qt6 COMPONENTS GuiPrivate QUIET)

    if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER_EXECUTABLE AND Qt6GuiPrivate_FOUND)
        set(PROTO_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/wayland-gen")
        file(MAKE_DIRECTORY "${PROTO_GEN_DIR}")

        function(add_wayland_protocol PROTO_XML OUT_BASE)
            set(HEADER "${PROTO_GEN_DIR}/${OUT_BASE}-client-protocol.h")
            set(CODE   "${PROTO_GEN_DIR}/${OUT_BASE}-protocol.c")
            add_custom_command(
                OUTPUT "${HEADER}"
                COMMAND "${WAYLAND_SCANNER_EXECUTABLE}" client-header "${PROTO_XML}" "${HEADER}"
                DEPENDS "${PROTO_XML}"
                VERBATIM
            )
            add_custom_command(
                OUTPUT "${CODE}"
                COMMAND "${WAYLAND_SCANNER_EXECUTABLE}" private-code "${PROTO_XML}" "${CODE}"
                DEPENDS "${PROTO_XML}"
                VERBATIM
            )
            set(${OUT_BASE}_SOURCES "${HEADER}" "${CODE}" PARENT_SCOPE)
        endfunction()

        add_wayland_protocol(
            "${CMAKE_CURRENT_SOURCE_DIR}/protocols/keyboard-shortcuts-inhibit-unstable-v1.xml"
            "keyboard-shortcuts-inhibit-unstable-v1"
        )
        add_wayland_protocol(
            "${CMAKE_CURRENT_SOURCE_DIR}/protocols/pointer-constraints-unstable-v1.xml"
            "pointer-constraints-unstable-v1"
        )

        list(APPEND PLATFORM_EXTRA_SOURCES
            ${keyboard-shortcuts-inhibit-unstable-v1_SOURCES}
            ${pointer-constraints-unstable-v1_SOURCES}
        )
        list(APPEND PLATFORM_EXTRA_LIBS PkgConfig::WAYLAND_CLIENT Qt6::GuiPrivate)
        list(APPEND PLATFORM_EXTRA_INCS "${PROTO_GEN_DIR}")
        list(APPEND PLATFORM_EXTRA_DEFS TAILREMOTE_HAVE_WAYLAND=1)
    else()
        message(STATUS "Wayland development headers not found; building Linux client with X11 input grab fallback only.")
    endif()
elseif(WIN32)
    list(APPEND PLATFORM_EXTRA_LIBS user32)
    list(APPEND PLATFORM_EXTRA_DEFS WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

set(CORE_SOURCES
    ${PLATFORM_EXTRA_SOURCES}
    src/diag/DiagnosticLogger.h
    src/diag/DiagnosticLogger.cpp
    src/platform/NativeInputGrabber.h
    src/platform/NativeInputGrabber.cpp
    src/input/EvdevKeyMap.h
    src/input/EvdevKeyMap.cpp
    src/input/TailRemoteProtocol.h
    src/input/TailRemoteProtocol.cpp
    src/input/StreamInputFilter.h
    src/input/StreamInputFilter.cpp
    src/net/PersistentCookieJar.h
    src/net/PersistentCookieJar.cpp
    src/net/HostStore.h
    src/net/HostStore.cpp
    src/net/TailRemoteApi.h
    src/net/TailRemoteApi.cpp
    src/net/TailscaleDiscovery.h
    src/net/TailscaleDiscovery.cpp
    src/net/ClipboardFileSync.h
    src/net/ClipboardFileSync.cpp
    src/rtc/LocalRtcBridge.h
    src/rtc/LocalRtcBridge.cpp
    src/ui/StatsOverlayWidget.h
    src/ui/StatsOverlayWidget.cpp
    src/ui/LogViewerDialog.h
    src/ui/LogViewerDialog.cpp
    src/ui/FloatingToolbar.h
    src/ui/FloatingToolbar.cpp
    src/ui/HostHubWidget.h
    src/ui/HostHubWidget.cpp
    src/ui/StreamSessionWidget.h
    src/ui/StreamSessionWidget.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
)

add_library(tailremote_core STATIC ${CORE_SOURCES})
target_include_directories(tailremote_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    ${PLATFORM_EXTRA_INCS}
)
target_compile_definitions(tailremote_core PUBLIC ${PLATFORM_EXTRA_DEFS})
target_link_libraries(tailremote_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::WebSockets
    Qt6::WebEngineCore
    Qt6::WebEngineWidgets
    Qt6::Svg
    ${PLATFORM_EXTRA_LIBS}
)

set(APP_SOURCES src/main.cpp)
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/app.rc")
    list(APPEND APP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/app.rc")
endif()

add_executable(tailremote-qt ${APP_SOURCES})
target_link_libraries(tailremote-qt PRIVATE tailremote_core)
if(WIN32)
    set_target_properties(tailremote-qt PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

include(GNUInstallDirs)
install(TARGETS tailremote-qt RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(UNIX AND NOT APPLE)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/tailremote-qt.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/tailremote-qt.svg"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
endif()

enable_testing()
add_executable(tailremote_protocol_tests tests/protocol_tests.cpp)
target_link_libraries(tailremote_protocol_tests PRIVATE tailremote_core)
add_test(NAME protocol_tests COMMAND tailremote_protocol_tests)
