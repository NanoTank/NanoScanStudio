# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Svg LinguistTools)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET GLOBAL gio-unix-2.0>=2.60)
add_library(nanoscan_main_window STATIC
    areacapture.cpp
    applicationsettings.cpp applicationsettings.h
    areaoverlay.cpp
    documentpages.cpp documentpages.h
    externalapps.cpp externalapps.h
    scangeometry.cpp scangeometry.h
    imagecanvas.cpp imagecanvas.h
    imagediagnostics.cpp imagediagnostics.h
    imagehistogram.cpp imagehistogram.h
    imagetile.cpp imagetile.h
    mainwindow.cpp mainwindow.h
    mainwindowprofiles.cpp multiscanworkflow.cpp
    savedialog.cpp savedialog.h
    scannerdialog.cpp scannerdialog.h
    scanneroptions.cpp scanneroptions.h
    scanprofile.cpp scanprofile.h
    scannersession.cpp scannersession.h
    scanview.cpp scanview.h
    toolbaricons.cpp toolbaricons.h
    "${PROJECT_SOURCE_DIR}/assets/icons/toolbar/toolbar-icons.qrc"
)
set_target_properties(nanoscan_main_window PROPERTIES AUTOMOC ON AUTORCC ON)
target_include_directories(nanoscan_main_window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_main_window PUBLIC Qt6::Widgets nanoscan_scanner_controller nanoscan_image_export nanoscan_multiscan
    PRIVATE Qt6::Svg PkgConfig::GIO)

add_executable(nanoscanstudio main.cpp)
target_compile_definitions(nanoscanstudio PRIVATE NANOSCANSTUDIO_VERSION="${PROJECT_VERSION}")
set_target_properties(nanoscanstudio PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_link_libraries(nanoscanstudio PRIVATE nanoscan_main_window)
add_dependencies(nanoscanstudio nanoscanstudio-worker)

qt_add_translation(gui_catalog translations/nanoscanstudio_de.ts)
qt_add_resources(nanoscanstudio "gui_translations"
    PREFIX "/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${gui_catalog}
)

set(icon_root "${PROJECT_SOURCE_DIR}/assets/icons/hicolor")
file(GLOB icon_assets CONFIGURE_DEPENDS "${icon_root}/*/apps/nanoscanstudio.png")
qt_add_resources(nanoscanstudio "application_icons"
    PREFIX "/app-icons"
    BASE "${icon_root}"
    FILES ${icon_assets}
)

install(TARGETS nanoscanstudio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES io.github.nanotank.NanoScanStudio.desktop
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
foreach(icon IN LISTS icon_assets)
    file(RELATIVE_PATH icon_path "${icon_root}" "${icon}")
    get_filename_component(icon_directory "${icon_path}" DIRECTORY)
    install(FILES "${icon}" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${icon_directory}"
        RENAME "io.github.nanotank.NanoScanStudio.png")
endforeach()
