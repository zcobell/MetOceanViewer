# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# station_snapshots_not_empty_rejects_placeholders: CheckStationSnapshots
# over this directory (two empty placeholders, one snapshot missing) must
# fail and name all three.

cmake_minimum_required(VERSION 4.4)

execute_process(
    COMMAND
        "${CMAKE_COMMAND}" "-DMOV_SNAPSHOT_DIR=${CMAKE_CURRENT_LIST_DIR}" -P
        "${MOV_REPO}/cmake/CheckStationSnapshots.cmake"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE out
    ERROR_VARIABLE out
)
if(result EQUAL 0)
    message(FATAL_ERROR "CheckStationSnapshots accepted placeholders:\n${out}")
endif()
foreach(expected IN ITEMS "noaa_coops.json is missing" "usgs.json lists no station" "ndbc.json lists no station")
    string(FIND "${out}" "${expected}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "CheckStationSnapshots did not report '${expected}':\n${out}")
    endif()
endforeach()
message(STATUS "CheckStationSnapshots rejects placeholders")
