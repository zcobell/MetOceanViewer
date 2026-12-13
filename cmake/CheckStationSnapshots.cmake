# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_SNAPSHOT_DIR=<dir>" -P CheckStationSnapshots.cmake
#
# Fails if a station catalog snapshot in <dir> (noaa_coops.json, usgs.json,
# ndbc.json; docs/providers-design.md §7) is missing or lists no station: an
# empty catalog is the placeholder the source tree carries until
# tools/update_station_snapshot.sh commits real ones (P10), and a package
# must not ship it (Nate N7). Registered as the ctest test
# station_snapshots_not_empty in the package presets
# (MOV_REQUIRE_STATION_SNAPSHOTS); the twin
# station_snapshots_not_empty_rejects_placeholders runs it over
# tests/cmake/station_snapshots/ and expects it to fail.

cmake_minimum_required(VERSION 4.4)

if(NOT MOV_SNAPSHOT_DIR)
    message(FATAL_ERROR "MOV_SNAPSHOT_DIR is not set")
endif()

set(problems "")
foreach(name IN ITEMS noaa_coops usgs ndbc)
    set(path "${MOV_SNAPSHOT_DIR}/${name}.json")
    if(NOT EXISTS "${path}")
        list(APPEND problems "${name}.json is missing")
        continue()
    endif()
    file(READ "${path}" text)
    string(JSON stations ERROR_VARIABLE json_error GET "${text}" stations)
    if(json_error)
        list(APPEND problems "${name}.json: ${json_error}")
        continue()
    endif()
    string(JSON count ERROR_VARIABLE json_error LENGTH "${text}" stations)
    if(json_error OR count EQUAL 0)
        list(APPEND problems "${name}.json lists no station (the placeholder)")
    endif()
endforeach()

if(problems)
    list(JOIN problems "\n  " text)
    message(FATAL_ERROR "Station snapshots not fit to ship (tools/update_station_snapshot.sh):\n  ${text}")
endif()
message(STATUS "Every station snapshot in ${MOV_SNAPSHOT_DIR} lists stations")
