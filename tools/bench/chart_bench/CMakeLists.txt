# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# chart_bench: the chart benchmark of GH1 (docs/gui-design.md §9, decision
# 69); how to run it: README.md here. A developer tool: never installed or
# packaged.
#   mov_chart_bench_core  the Qt-free part (M4 decimation, synthetic data,
#                         command line, statistics, D69's rule); built in
#                         every preset so its tests run everywhere
#   chart_bench           the benchmark (Qt presets only), also the QML
#                         module ChartBench

add_library(mov_chart_bench_core STATIC m4.cpp bench_core.cpp)
target_include_directories(mov_chart_bench_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(mov_chart_bench_core PUBLIC cxx_std_23)
target_link_libraries(mov_chart_bench_core PRIVATE mov::options mov::warnings)
mov_enable_static_analysis(mov_chart_bench_core)

if(NOT MOV_ENABLE_QT)
    return()
endif()

# QRhi (rhi/qrhi.h, for the GPU's name and timestamps) is Qt's semi-public
# API: Qt asks users to link GuiPrivate and accept that it may change between
# minor versions. Only this tool uses it.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 ${MOV_QT_MINIMUM_VERSION} REQUIRED COMPONENTS Graphs GuiPrivate)

# A console program on Windows (no WIN32), so the JSON reaches the terminal;
# a plain executable on macOS (no bundle).
qt_add_executable(chart_bench main.cpp bench_controller.cpp chart_data.cpp)
qt_add_qml_module(
    chart_bench
    URI ChartBench
    VERSION 1.0
    # The directory must end in the module's URI, under the directory qmllint
    # gets as an import path (this one, for an executable's module).
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/ChartBench"
    QML_FILES Main.qml GraphsChart.qml
    SOURCES bench_controller.hpp chart_data.hpp
)
target_link_libraries(
    chart_bench
    PRIVATE mov_chart_bench_core Qt6::Quick Qt6::Graphs Qt6::GuiPrivate mov::options
)
# The project's warnings on our sources only: the QML module adds generated
# C++ (type registration, the qmlcache loader) that does not meet them, as
# src/ui/qml/CMakeLists.txt notes for the app's module.
set_source_files_properties(
    main.cpp
    bench_controller.cpp
    chart_data.cpp
    TARGET_DIRECTORY chart_bench
    PROPERTIES COMPILE_OPTIONS "$<TARGET_PROPERTY:mov_warnings,INTERFACE_COMPILE_OPTIONS>"
)
# QT_NO_KEYWORDS as in every Qt layer (cmake/Layering.cmake). The build type
# goes into the report: a Debug build's numbers are not the shipped app's.
target_compile_definitions(chart_bench PRIVATE QT_NO_KEYWORDS "MOV_CHART_BENCH_BUILD_TYPE=\"$<CONFIG>\"")
mov_enable_static_analysis(chart_bench)
