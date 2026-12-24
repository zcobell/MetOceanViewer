# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewerTests": the probes of the QML harness's self-test
# (tests/ui/test_quick_harness.cpp), of the QML registration of app's
# types, with PointSink, a C++ type that takes app's value type from QML,
# of Qt Graphs (GraphsProbe, GraphsStackProbe; tests/ui/test_graphs_*.cpp)
# and of the chart's lines (LineLayerProbe; tests/ui/line_layer_rig.hpp).
# Linted with the application's QML (all_qmllint, .qmllint.ini here), so a
# registration qmllint cannot see fails the build's lint, not only a test.

# Before qt_add_qml_module, which writes the qmldir.
set_source_files_properties(ProbeCounter.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(mov_ui_test_qml STATIC)
qt_add_qml_module(
    mov_ui_test_qml
    URI MetOceanViewerTests
    VERSION 1.0
    # The directory must end in the module's URI for qmllint to resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/MetOceanViewerTests"
    QML_FILES
        ChartTypesProbe.qml
        ForeignTypesProbe.qml
        GraphsProbe.qml
        GraphsStackProbe.qml
        HarnessProbe.qml
        LineLayerProbe.qml
        ProbeCounter.qml
    SOURCES point_sink.hpp
    DEPENDENCIES MetOceanViewer MetOceanViewer.Design
)
# The generated type registrations include point_sink.hpp by its file name.
target_include_directories(mov_ui_test_qml PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# The module's types must exist before this module compiles against them.
add_dependencies(mov_ui_test_qml mov_ui_qml)
# mov::app: GeoPoint, and the metatypes the registrar reads it from. Qt6::Graphs:
# GraphsProbe's import, for qmlcachegen and qmllint.
target_link_libraries(
    mov_ui_test_qml
    PUBLIC mov::app
    PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::QuickTemplates2 Qt6::Graphs
)
