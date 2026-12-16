# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D BENCH=<chart_bench> -P smoke.cmake
#
# Runs chart_bench on tiny scenarios (one with outages) and two parts for a
# few frames, and checks the shape of what it prints: per scenario and
# parts, a JSON line per run and then the pooled summary, each with every
# field of the report and the right JSON type, the frame counts asked for, no
# QML warning. Never a timing: the values are whatever the machine gives
# (ctest: chart_bench_smoke, label gui).

if(NOT BENCH)
    message(FATAL_ERROR "BENCH must be set")
endif()

set(frames 12)
set(runs 2)
execute_process(
    COMMAND
        "${BENCH}" --scenario 2x2000:gaps --scenario 1x500 --parts all --parts lines --frames ${frames} --warmup 4
        --runs ${runs} --size 480x320
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE result
    TIMEOUT 160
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
# 2 scenarios x 2 parts x (2 runs + a summary).
if(NOT count EQUAL 12)
    message(FATAL_ERROR "expected 12 JSON lines, got ${count}:\n${out}")
endif()

# expect_type(<json> <type> <member>...): the member path exists and has the
# JSON type (NUMBER, STRING, BOOLEAN, OBJECT, ARRAY, NULL...).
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

# What every line has: the tool, the machine, the graphics.
function(expect_common line)
    expect_value("${line}" chart_bench tool)
    expect_value("${line}" 2 format)
    foreach(member IN ITEMS name kernel cpu_arch)
        expect_type("${line}" STRING os ${member})
    endforeach()
    expect_type("${line}" STRING cpu model)
    expect_type("${line}" NUMBER cpu cores)
    expect_type("${line}" STRING qt runtime)
    expect_type("${line}" STRING qt built_with)
    expect_type("${line}" STRING build type)
    expect_type("${line}" STRING build compiler)
    expect_type("${line}" BOOLEAN build hardening)
    foreach(
        member
        IN
        ITEMS app_api requested_api api device device_type reported_device_type vendor_id device_id
    )
        expect_type("${line}" STRING graphics ${member})
    endforeach()
    expect_type("${line}" "STRING|NULL" graphics driver)
    expect_type("${line}" STRING graphics render_loop)
    expect_value("${line}" OFF graphics gpu_timestamps)
    expect_type("${line}" NULL graphics declared_device_type)
    expect_value("${line}" 480 window width)
    expect_value("${line}" 320 window height)
    foreach(member IN ITEMS device_pixel_ratio refresh_hz)
        expect_type("${line}" NUMBER window ${member})
    endforeach()
    expect_type("${line}" BOOLEAN window exposed)
    foreach(
        member
        IN
        ITEMS count mean p50 p95 p99 max
    )
        expect_type("${line}" NUMBER frame_interval_ms ${member})
    endforeach()
    foreach(
        stage
        IN
        ITEMS refill ticks frame_wait render_cpu present
    )
        foreach(member IN ITEMS p50 p95 slow_p50)
            expect_type("${line}" NUMBER stages_ms ${stage} ${member})
        endforeach()
    endforeach()
    expect_type("${line}" "OBJECT|NULL" stages_ms gui)
    # GPU timestamps are off by default.
    expect_type("${line}" NULL stages_ms gpu_earlier_frame)
    expect_type("${line}" BOOLEAN disturbed)
    foreach(
        member
        IN
        ITEMS rule verdict reason judged_gaps budget
    )
        expect_type("${line}" STRING d69 ${member})
    endforeach()
    foreach(member IN ITEMS limit_ms p95_ms refresh_tolerance_hz)
        expect_type("${line}" NUMBER d69 ${member})
    endforeach()
    expect_type("${line}" ARRAY d69 refresh_hz)
    expect_type("${line}" BOOLEAN d69 exceeds_limit)
    expect_value("${line}" outages d69 judged_gaps)
    expect_value("${line}" chart d69 budget)
    # D69 is judged on 5 x 525600 only.
    expect_value("${line}" not-applicable d69 verdict)
endfunction()

set(index 0)
foreach(scenario IN ITEMS "2 2000 outages" "1 500 none")
    separate_arguments(scenario)
    list(GET scenario 0 series)
    list(GET scenario 1 points)
    list(GET scenario 2 gaps)
    foreach(parts IN ITEMS all lines)
        foreach(kind IN ITEMS run run summary)
            list(GET lines ${index} line)
            math(EXPR index "${index} + 1")
            expect_common("${line}")
            expect_value("${line}" ${kind} kind)
            expect_value("${line}" ${series} scenario series)
            expect_value("${line}" ${points} scenario points)
            expect_value("${line}" ${gaps} scenario gaps)
            expect_type("${line}" NUMBER scenario step_s)
            expect_value("${line}" ${parts} parts)
            expect_value("${line}" ${runs} runs)
            foreach(member IN ITEMS p50 p95 slow_p50)
                expect_type("${line}" NUMBER lines_drawn ${member})
            endforeach()
            if(kind STREQUAL "summary")
                math(EXPR pooled "${runs} * ${frames}")
                expect_value("${line}" ${pooled} frame_interval_ms count)
                continue()
            endif()
            expect_value("${line}" ${frames} frames)
            expect_value("${line}" ${frames} frame_interval_ms count)
            expect_value("${line}" 4 warmup_frames)
            expect_type("${line}" NUMBER run)
            expect_type("${line}" BOOLEAN cold)
            expect_value("${line}" device columns mode)
            expect_type("${line}" NUMBER columns count)
            expect_type("${line}" NUMBER refresh screen_hz)
            expect_type("${line}" "NUMBER|NULL" refresh inferred_hz)
            expect_type("${line}" BOOLEAN refresh keeps_period)
            foreach(member IN ITEMS generate_ms first_frame_ms disturbed_frames)
                expect_type("${line}" NUMBER ${member})
            endforeach()
        endforeach()
    endforeach()
endforeach()
message(STATUS "chart_bench_smoke: ${count} lines, report shape as expected")
