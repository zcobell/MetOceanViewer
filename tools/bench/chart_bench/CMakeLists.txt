# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# chart_bench: the chart benchmark of GH1 (docs/gui-design.md §9, decision
# 69); how to run it: README.md here. A developer tool: never installed or
# packaged.
#   mov::chart_bench_core  the part without Qt (the scenarios and their
#                          synthetic series, command line, statistics, D69's
#                          rule, the stall monitor); built in every preset so
#                          its tests run everywhere
#   chart_bench            the benchmark on the application's chart, also the
#                          QML module ChartBench; with MOV_BUILD_CHART_BENCH
#                          (cmake/ProjectOptions.cmake)

add_library(mov_chart_bench_core STATIC scenario.cpp bench_core.cpp stall_monitor.cpp)
add_library(mov::chart_bench_core ALIAS mov_chart_bench_core)
target_include_directories(mov_chart_bench_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(mov_chart_bench_core PUBLIC cxx_std_23)
find_package(Threads REQUIRED)
target_link_libraries(
    mov_chart_bench_core
    PUBLIC mov::view Threads::Threads
    PRIVATE mov::core mov::options mov::warnings
)
mov_enable_static_analysis(mov_chart_bench_core)

if(NOT MOV_BUILD_CHART_BENCH)
    return()
endif()
if(NOT MOV_ENABLE_QT)
    message(FATAL_ERROR "MOV_BUILD_CHART_BENCH needs MOV_ENABLE_QT")
endif()

# QRhi (rhi/qrhi.h, for the GPU's name and timestamps) is Qt's semi-public
# API: Qt asks users to link GuiPrivate and accept that it may change between
# minor versions. Only this tool uses it.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 ${MOV_QT_MINIMUM_VERSION} REQUIRED COMPONENTS GuiPrivate)

set(chart_bench_sources
    main.cpp
    bench_controller.cpp
    chart_content.cpp
    report.cpp
    system_info.cpp
)
# A console program on Windows (no WIN32), so the JSON reaches the terminal;
# a plain executable on macOS (no bundle). qt_standard_project_setup puts it
# at the build directory's top on Windows (with the Qt DLLs' neighbours).
qt_add_executable(chart_bench ${chart_bench_sources})
qt_add_qml_module(
    chart_bench
    URI ChartBench
    VERSION 1.0
    # The directory must end in the module's URI, under the directory qmllint
    # gets as an import path (this one, for an executable's module).
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/ChartBench"
    QML_FILES LinesOnly.qml Main.qml
    SOURCES bench_controller.hpp
    DEPENDENCIES MetOceanViewer MetOceanViewer.Design
    # Where the application's modules are: for qmllint.
    IMPORT_PATH "${PROJECT_BINARY_DIR}/qml"
)
# The application's module must exist before this one compiles against it.
add_dependencies(chart_bench mov_ui_qml)
target_link_libraries(
    chart_bench
    PRIVATE
        mov::chart_bench_core
        mov::ui
        mov_ui_chart
        mov_ui_qmlplugin
        mov_ui_designplugin
        mov::app
        mov::view
        mov::core
        Qt6::Quick
        Qt6::GuiPrivate
        mov::options
)
# The project's warnings on our sources only: the QML module adds generated
# C++ (type registration, the qmlcache loader) that does not meet them, as
# src/ui/qml/CMakeLists.txt notes for the app's module. Only mov_warnings'
# INTERFACE_COMPILE_OPTIONS are copied: it has no definitions or link
# options to miss.
set_source_files_properties(
    ${chart_bench_sources}
    TARGET_DIRECTORY chart_bench
    PROPERTIES COMPILE_OPTIONS "$<TARGET_PROPERTY:mov_warnings,INTERFACE_COMPILE_OPTIONS>"
)
# QT_NO_KEYWORDS as in every Qt layer (cmake/Layering.cmake). The build's
# type, compiler and hardening go into the report: a Debug or hardened
# build's numbers are not the shipped app's.
if(MOV_ENABLE_HARDENING)
    set(hardening 1)
else()
    set(hardening 0)
endif()
target_compile_definitions(
    chart_bench
    PRIVATE
        QT_NO_KEYWORDS
        "MOV_CHART_BENCH_BUILD_TYPE=\"$<CONFIG>\""
        "MOV_CHART_BENCH_COMPILER=\"${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}\""
        "MOV_CHART_BENCH_HARDENING=${hardening}"
)
mov_enable_static_analysis(chart_bench)
# mov_ui links QMapLibre::Core: its DLL beside the program on Windows.
mov_stage_maplibre_runtime(chart_bench)
