# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewer". qmlcachegen compiles the files at build time;
# `cmake --build <dir> --target all_qmllint` type-checks them (CI runs it).
# Qt's CMake offers no way to pass qmllint arguments, so .qmllint.ini here
# makes any warning fail the lint. Its C++ is generated apart from the
# foreign registrations of app's types (../qml_types/), which are only
# macros, so mov::warnings is not applied.

# MetOceanViewer.Design: the design system's module (icons, fonts). Nothing
# here imports it yet; when Main.qml or a control first does, link
# mov_ui_design to mov_ui_qml below, so qmlcachegen and qmllint see its types.
add_subdirectory(design)

# Before qt_add_qml_module, which writes the qmldir.
set_source_files_properties(Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(mov_ui_qml STATIC)
qt_add_qml_module(
    mov_ui_qml
    URI ${MOV_QML_MODULE_URI}
    VERSION 1.0
    # The directory must end in the module's URI for qmllint to resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/${MOV_QML_MODULE_URI}"
    QML_FILES
        AboutDialog.qml
        Main.qml
        Theme.qml
        TopBar.qml
    RESOURCES images/app-icon.svg
    # The QML names of app's types (QML_FOREIGN; docs/gui-design.md §3.2).
    SOURCES ../qml_types/app_types.hpp
)
# The generated type registrations include app_types.hpp by its file name.
target_include_directories(mov_ui_qml PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../qml_types")
# One Qt link per QML import (QtQuick, QtQuick.Controls, QtLocation,
# QtPositioning), so qmlcachegen and qmllint see their type information.
# mov::app: the types app_types.hpp registers, and the metatypes the
# registrar reads them from.
target_link_libraries(
    mov_ui_qml
    PRIVATE mov::app Qt6::Quick Qt6::QuickControls2 Qt6::Location Qt6::Positioning
)
mov_enforce_layer(mov_ui_qml ui)
mov_enforce_layer(mov_ui_qmlplugin ui)
