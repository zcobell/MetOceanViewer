# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D BENCH=<chart_bench> -P smoke.cmake
#
# Runs chart_bench on a tiny scenario for a few frames and checks the shape of
# what it prints: one JSON line per run, each with every field of the report
# and the right JSON type, the frame count asked for, no QML warning. Never a
# timing: the values are whatever the machine gives (ctest: chart_bench_smoke,
# label gui).

if(NOT BENCH)
    message(FATAL_ERROR "BENCH must be set")
endif()

set(frames 12)
execute_process(
    COMMAND "${BENCH}" --scenario 2x2000 --scenario 1x500 --frames ${frames} --warmup 4 --runs 2 --size 480x320
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE result
    TIMEOUT 100
)
message(STATUS "stderr:\n${err}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "chart_bench exited with ${result}\nstdout:\n${out}")
endif()
if(err MATCHES "QML warning")
    message(FATAL_ERROR "chart_bench reported QML warnings")
endif()

string(STRIP "${out}" out)
# CMake lists split on ';': none may survive inside the JSON strings (the
# shape check does not read their text).
string(REPLACE ";" "," out "${out}")
string(REPLACE "\n" ";" lines "${out}")
list(LENGTH lines count)
if(NOT count EQUAL 4)
    message(FATAL_ERROR "expected 4 JSON lines (2 scenarios x 2 runs), got ${count}:\n${out}")
endif()

# expect_type(<json> <type> <member>...): the member path exists and has the
# JSON type (NUMBER, STRING, BOOLEAN, OBJECT, NULL...).
function(expect_type json type)
    string(JSON actual ERROR_VARIABLE error TYPE "${json}" ${ARGN})
    if(error)
        message(FATAL_ERROR "${ARGN}: ${error}\nin ${json}")
    endif()
    if(NOT actual MATCHES "^(${type})$")
        message(FATAL_ERROR "${ARGN}: expected ${type}, got ${actual}\nin ${json}")
    endif()
endfunction()

function(expect_value json expected)
    string(JSON actual GET "${json}" ${ARGN})
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${ARGN}: expected ${expected}, got ${actual}\nin ${json}")
    endif()
endfunction()

set(expected_series 2 2 1 1)
set(expected_points 2000 2000 500 500)
set(expected_run 1 2 1 2)
set(expected_cold ON OFF OFF OFF)
set(index 0)
foreach(line IN LISTS lines)
    expect_value("${line}" chart_bench tool)
    expect_value("${line}" 1 format)
    list(GET expected_series ${index} series)
    list(GET expected_points ${index} points)
    list(GET expected_run ${index} run)
    expect_value("${line}" ${series} scenario series)
    expect_value("${line}" ${points} scenario points)
    expect_type("${line}" NUMBER scenario step_s)
    expect_value("${line}" ${run} run)
    expect_value("${line}" 2 runs)
    list(GET expected_cold ${index} cold)
    expect_value("${line}" ${cold} cold)
    expect_value("${line}" ${frames} frames)
    expect_value("${line}" 4 warmup_frames)
    foreach(member IN ITEMS name kernel cpu_arch)
        expect_type("${line}" STRING os ${member})
    endforeach()
    expect_type("${line}" STRING qt runtime)
    expect_type("${line}" STRING qt built_with)
    expect_type("${line}" STRING build_type)
    foreach(
        member
        IN
        ITEMS api device device_type reported_device_type vendor_id device_id
    )
        expect_type("${line}" STRING graphics ${member})
    endforeach()
    expect_type("${line}" "STRING|NULL" graphics driver)
    foreach(member IN ITEMS width height device_pixel_ratio refresh_hz)
        expect_type("${line}" NUMBER window ${member})
    endforeach()
    expect_value("${line}" 480 window width)
    expect_value("${line}" 320 window height)
    foreach(member IN ITEMS generate_ms first_frame_ms refill_ms_per_frame)
        expect_type("${line}" NUMBER ${member})
    endforeach()
    foreach(
        member
        IN
        ITEMS count mean p50 p95 p99 max
    )
        expect_type("${line}" NUMBER frame_interval_ms ${member})
        expect_type("${line}" NUMBER render_thread_ms ${member})
    endforeach()
    expect_value("${line}" ${frames} frame_interval_ms count)
    expect_type("${line}" "OBJECT|NULL" gpu_ms)
    foreach(member IN ITEMS rule verdict reason)
        expect_type("${line}" STRING d69 ${member})
    endforeach()
    expect_type("${line}" NUMBER d69 limit_ms)
    expect_type("${line}" NUMBER d69 p95_ms)
    expect_type("${line}" BOOLEAN d69 exceeds_limit)
    # D69 is judged on 5 x 525600 only.
    expect_value("${line}" not-applicable d69 verdict)
    math(EXPR index "${index} + 1")
endforeach()
message(STATUS "chart_bench_smoke: ${count} runs, report shape as expected")
