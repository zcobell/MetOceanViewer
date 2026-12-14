# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# station_snapshots_not_empty_rejects_placeholders:
#   cmake -D "CHECKER=<check_station_snapshots>" [-D "EMULATOR=<runner|args>"] -P run.cmake
#   (EMULATOR: CMAKE_CROSSCOMPILING_EMULATOR, e.g. Wine, joined with "|")
#
# The snapshot gate (tests/io/check_station_snapshots.cpp) must fail and
# name every problem: over this directory (two empty placeholders, one
# snapshot missing), and over over_budget/ (a snapshot that inflates past
# io::max_snapshot_bytes, one that is not gzip).

cmake_minimum_required(VERSION 4.4)

if(NOT CHECKER)
    message(FATAL_ERROR "CHECKER is not set")
endif()
string(REPLACE "|" ";" EMULATOR "${EMULATOR}")

function(expect_rejected dir)
    execute_process(
        COMMAND ${EMULATOR} "${CHECKER}" "${dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE out
    )
    if(result EQUAL 0)
        message(FATAL_ERROR "check_station_snapshots accepted ${dir}:\n${out}")
    endif()
    foreach(expected IN LISTS ARGN)
        string(FIND "${out}" "${expected}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "check_station_snapshots did not report '${expected}' in ${dir}:\n${out}")
        endif()
    endforeach()
endfunction()

expect_rejected(
    "${CMAKE_CURRENT_LIST_DIR}"
    "noaa_coops.json.gz is missing"
    "usgs.json.gz lists no station"
    "ndbc.json.gz lists no station"
)
expect_rejected(
    "${CMAKE_CURRENT_LIST_DIR}/over_budget"
    "usgs.json.gz: parse error"
    "inflates past the limit"
    "ndbc.json.gz: parse error"
    "not gzip"
)
message(STATUS "check_station_snapshots rejects placeholders, snapshots over the budget and non-gzip files")
