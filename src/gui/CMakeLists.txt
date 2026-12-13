# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets LinguistTools)
include(GNUInstallDirs)

add_library(nanoscan_main_window STATIC mainwindow.cpp mainwindow.h previewpane.cpp previewpane.h)
set_target_properties(nanoscan_main_window PROPERTIES AUTOMOC ON)
target_include_directories(nanoscan_main_window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nanoscan_main_window PUBLIC Qt6::Widgets)

add_executable(nanoscanstudio main.cpp)
target_link_libraries(nanoscanstudio PRIVATE nanoscan_main_window)

qt_add_translation(gui_catalog translations/nanoscanstudio_de.ts)
qt_add_resources(nanoscanstudio "gui_translations"
    PREFIX "/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${gui_catalog}
)

install(TARGETS nanoscanstudio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES io.github.nanotank.NanoScanStudio.desktop
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
