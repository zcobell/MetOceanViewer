# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The chart benchmark (tools/bench/chart_bench). Its Qt-free part runs in
# every preset; the program itself where it is built (MOV_BUILD_CHART_BENCH).
mov_add_test(
    mov_chart_bench_tests
    SOURCES test_bench_core.cpp test_scenario.cpp test_stall_monitor.cpp
    CONSTEXPR_SOURCES test_bench_core_constexpr.cpp
    LIBRARIES mov::chart_bench_core mov::view mov::core
)
# The command line is the tool's only parser of outside input.
mov_add_fuzz_test(
    fuzz_chart_bench_command_line
    SOURCES fuzz_command_line.cpp
    LIBRARIES mov::chart_bench_core
    CORPUS chart_bench/command_line
)

if(NOT TARGET chart_bench)
    return()
endif()

# Label gui: tiny scenarios for a few frames, the report's shape checked
# (smoke.cmake); never a timing.
mov_gui_test_launcher(launcher)
add_test(
    NAME chart_bench_smoke
    COMMAND
        ${launcher} ${CMAKE_COMMAND} "-DBENCH=$<TARGET_FILE:chart_bench>" -P "${CMAKE_CURRENT_SOURCE_DIR}/smoke.cmake"
)
set_tests_properties(
    chart_bench_smoke
    PROPERTIES LABELS gui RESOURCE_LOCK xvfb TIMEOUT 180
)

# Label qt: what needs no window. --help and a usage error exit before Qt
# starts; qmlformat checks the tool's QML as qml_format does src/ui's.
add_test(NAME chart_bench_help COMMAND chart_bench --help)
add_test(NAME chart_bench_usage_error COMMAND chart_bench --scenario nine)
set_tests_properties(chart_bench_help PROPERTIES PASS_REGULAR_EXPRESSION "--scenario NAME")
set_tests_properties(chart_bench_usage_error PROPERTIES PASS_REGULAR_EXPRESSION "chart_bench: --scenario: no scenario")
add_test(
    NAME chart_bench_qml_format
    COMMAND
        ${CMAKE_COMMAND} "-DQMLFORMAT=$<TARGET_FILE:Qt6::qmlformat>"
        "-DMOV_QML_DIRS=${PROJECT_SOURCE_DIR}/tools/bench/chart_bench" -P
        "${PROJECT_SOURCE_DIR}/cmake/CheckQmlFormat.cmake"
)
set(qt_tests chart_bench_help chart_bench_usage_error chart_bench_qml_format)
set_tests_properties(${qt_tests} PROPERTIES LABELS qt ENVIRONMENT QT_QPA_PLATFORM=offscreen)
if(WIN32)
    set_property(
        TEST chart_bench_smoke chart_bench_help chart_bench_usage_error
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()
