# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The chart benchmark (tools/bench/chart_bench). Its Qt-free part runs in
# every preset; the program itself only in the Qt presets.
mov_add_test(mov_chart_bench_tests SOURCES test_m4.cpp test_bench_core.cpp LIBRARIES mov_chart_bench_core)

if(NOT MOV_ENABLE_QT)
    return()
endif()

# Label gui: a tiny scenario for a few frames, the report's shape checked
# (smoke.cmake); never a timing. On Linux under xvfb-run (24-bit screen for
# GL), as tests/ui does.
set(launcher "")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(MOV_XVFB_RUN xvfb-run)
    if(MOV_XVFB_RUN)
        set(launcher "${MOV_XVFB_RUN}" --auto-servernum "--server-args=-screen 0 1600x1000x24")
    endif()
endif()
add_test(
    NAME chart_bench_smoke
    COMMAND
        ${launcher} ${CMAKE_COMMAND} "-DBENCH=$<TARGET_FILE:chart_bench>" -P "${CMAKE_CURRENT_SOURCE_DIR}/smoke.cmake"
)
set_tests_properties(
    chart_bench_smoke
    PROPERTIES LABELS gui RESOURCE_LOCK xvfb TIMEOUT 120
)

# Label qt: what needs no window. --help and a usage error exit before Qt
# starts; qmlformat checks the tool's QML as qml_format does src/ui's.
add_test(NAME chart_bench_help COMMAND chart_bench --help)
add_test(NAME chart_bench_usage_error COMMAND chart_bench --scenario 9x10)
set_tests_properties(chart_bench_help PROPERTIES PASS_REGULAR_EXPRESSION "--scenario SxP")
set_tests_properties(
    chart_bench_usage_error
    PROPERTIES PASS_REGULAR_EXPRESSION "chart_bench: --scenario: expected <series>x<points>"
)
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
