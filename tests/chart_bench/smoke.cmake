# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D BENCH=<chart_bench> -P smoke.cmake
#
# Runs chart_bench on tiny scenarios and all parts for a few frames, and
# checks the shape of what it prints: per scenario and parts, a JSON line per
# run and then the pooled summary, each with every field of the report and the
# right JSON type, the frame counts asked for, lines that were drawn, no QML
# warning. Once more with every option that makes a run special. Never a
# timing: the values are whatever the machine gives (ctest: chart_bench_smoke,
# label gui).

if(NOT BENCH)
    message(FATAL_ERROR "BENCH must be set")
endif()

set(frames 12)
set(runs 2)

# run_bench(<lines out> <count> <argument>...): the JSON lines, that many.
function(run_bench out_lines expected)
    execute_process(
        COMMAND "${BENCH}" --frames ${frames} --warmup 4 --size 480x320 ${ARGN}
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        RESULT_VARIABLE result
        TIMEOUT 80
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
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "expected ${expected} JSON lines, got ${count}:\n${out}")
    endif()
    set(${out_lines} "${lines}" PARENT_SCOPE)
endfunction()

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

# What every line has.
function(expect_line line kind scenario parts)
    expect_value("${line}" chart_bench tool)
    expect_value("${line}" 3 format)
    expect_value("${line}" ${kind} kind)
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
    expect_type("${line}" NULL graphics declared_device_type)
    expect_value("${line}" ${scenario} scenario name)
    expect_type("${line}" STRING scenario what)
    foreach(member IN ITEMS series samples step_min)
        expect_type("${line}" NUMBER scenario ${member})
    endforeach()
    expect_type("${line}" STRING scenario gaps)
    expect_type("${line}" "NUMBER|NULL" scenario pan_days)
    expect_value("${line}" ${parts} parts)
    expect_value("${line}" ${frames} options frames)
    expect_value("${line}" 4 options warmup_frames)
    expect_value("${line}" 480 window width)
    expect_value("${line}" 320 window height)
    expect_type("${line}" NUMBER window device_pixel_ratio)
    expect_type("${line}" BOOLEAN window exposed)
    expect_type("${line}" NUMBER refresh screen_hz)
    expect_type("${line}" "NUMBER|NULL" refresh inferred_hz)
    expect_type("${line}" BOOLEAN refresh keeps_period)
    foreach(
        member
        IN
        ITEMS count mean p50 p95 p99 max
    )
        expect_type("${line}" NUMBER frame_interval_ms ${member})
    endforeach()
    foreach(member IN ITEMS p50 p95 slow_p50)
        foreach(
            stage
            IN
            ITEMS gui drawing feeding polish wait copy recording present
        )
            expect_type("${line}" NUMBER stages_ms ${stage} ${member})
        endforeach()
        foreach(
            count
            IN
            ITEMS moves drawings readouts lines points dashed
        )
            expect_type("${line}" NUMBER per_frame ${count} ${member})
        endforeach()
    endforeach()
    string(JSON drawn GET "${line}" per_frame lines p50)
    if(drawn EQUAL 0)
        message(FATAL_ERROR "no line was drawn\nin ${line}")
    endif()
    expect_type("${line}" NUMBER disturbed_frames)
    expect_type("${line}" BOOLEAN disturbed)
    foreach(member IN ITEMS rule verdict reason)
        expect_type("${line}" STRING d69 ${member})
    endforeach()
    foreach(member IN ITEMS limit_ms p95_ms)
        expect_type("${line}" NUMBER d69 ${member})
    endforeach()
    expect_type("${line}" BOOLEAN d69 exceeds_limit)
    # D69 is judged on its own scenario only.
    expect_value("${line}" not-applicable d69 verdict)
endfunction()

# 2 scenarios x 2 parts x (2 runs + a summary).
run_bench(
    lines
    12
    --scenario
    tiny
    --scenario
    card
    --runs
    ${runs}
)
set(index 0)
foreach(scenario IN ITEMS tiny card)
    foreach(parts IN ITEMS chart lines)
        foreach(kind IN ITEMS run run summary)
            list(GET lines ${index} line)
            math(EXPR index "${index} + 1")
            expect_line("${line}" ${kind} ${scenario} ${parts})
            expect_value("${line}" ${runs} options runs)
            expect_type("${line}" NULL options pointer_hz)
            expect_type("${line}" NULL options line_samples)
            expect_value("${line}" OFF options cold_cache)
            expect_value("${line}" OFF options gpu_timestamps)
            expect_type("${line}" NULL stages_ms gpu_earlier_frame)
            if(kind STREQUAL "summary")
                math(EXPR pooled "${runs} * ${frames}")
                expect_value("${line}" ${pooled} frame_interval_ms count)
                continue()
            endif()
            expect_value("${line}" ${frames} frame_interval_ms count)
            expect_type("${line}" NUMBER run)
            expect_type("${line}" BOOLEAN cold)
            foreach(member IN ITEMS generate_ms first_frame_ms)
                expect_type("${line}" NUMBER ${member})
            endforeach()
        endforeach()
    endforeach()
endforeach()

run_bench(
    lines
    2
    --scenario
    tiny
    --parts
    lines
    --runs
    1
    --pointer
    1000
    --samples
    1
    --cold-cache
    --gpu-timestamps
)
list(GET lines 0 line)
expect_line("${line}" run tiny lines)
expect_value("${line}" 1000 options pointer_hz)
# Many moves of the pointer, one drawing.
expect_value("${line}" 1 per_frame drawings p50)
expect_value("${line}" 1 options line_samples)
expect_value("${line}" ON options cold_cache)
expect_value("${line}" ON options gpu_timestamps)
expect_type("${line}" "OBJECT|NULL" stages_ms gpu_earlier_frame)
# The expanded chart, whose overview is not drawn for every move either.
run_bench(
    lines
    2
    --scenario
    tiny
    --parts
    expanded
    --runs
    1
    --pointer
    1000
)
list(GET lines 0 line)
expect_line("${line}" run tiny expanded)
expect_value("${line}" 1 per_frame drawings p50)
message(STATUS "chart_bench_smoke: the report's shape is as expected")
