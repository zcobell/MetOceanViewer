# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewerTests": the probes of the QML harness's self-test
# (tests/ui/test_quick_harness.cpp) and of the QML registration of app's
# types. Linted with the application's QML (all_qmllint, .qmllint.ini here),
# so a registration qmllint cannot see fails the build's lint, not only a
# test.

# Before qt_add_qml_module, which writes the qmldir.
set_source_files_properties(ProbeCounter.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(mov_ui_test_qml STATIC)
qt_add_qml_module(
    mov_ui_test_qml
    URI MetOceanViewerTests
    VERSION 1.0
    # The directory must end in the module's URI for qmllint to resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/MetOceanViewerTests"
    QML_FILES ForeignTypesProbe.qml HarnessProbe.qml ProbeCounter.qml
    DEPENDENCIES MetOceanViewer
)
# The module's types must exist before this module compiles against them.
add_dependencies(mov_ui_test_qml mov_ui_qml)
target_link_libraries(mov_ui_test_qml PRIVATE Qt6::Quick Qt6::QuickControls2)
