# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

mov_add_test(
    mov_core_tests
    SOURCES
        test_version.cpp
        test_time.cpp
        test_units.cpp
        test_datum.cpp
        test_quantity.cpp
        test_toolchain_probe.cpp
        test_meta.cpp
        test_timeseries.cpp
        test_station.cpp
        test_station_table.cpp
        test_vector_columns.cpp
        test_vector_series.cpp
        test_stop_token.cpp
    CONSTEXPR_SOURCES
        test_version_constexpr.cpp
        test_numeric_constexpr.cpp
        test_time_constexpr.cpp
        test_rfc3339_constexpr.cpp
        test_sample_constexpr.cpp
        test_geo_constexpr.cpp
        test_units_constexpr.cpp
        test_datum_constexpr.cpp
        test_quantity_constexpr.cpp
        test_toolchain_probe_constexpr.cpp
        test_algorithms_constexpr.cpp
        test_timeseries_constexpr.cpp
        test_station_constexpr.cpp
        test_station_table_constexpr.cpp
        test_type_list_constexpr.cpp
    LIBRARIES mov::core
)

# Map geometry (docs/gui-design.md section 5.3): Web Mercator, PointIndex and
# great-circle distance. bench_point_index.cpp holds hidden benchmarks
# ("[benchmark]", run on a Release build).
mov_add_test(
    mov_core_geometry_tests
    SOURCES test_geometry.cpp test_point_index.cpp test_nearest_on_ground.cpp bench_point_index.cpp
    CONSTEXPR_SOURCES test_geometry_constexpr.cpp
    LIBRARIES mov::core
)
# The compile-time index checks build and search 150-point trees: more than
# cl's default 100,000 constexpr steps (Clang allows 1,048,576).
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set_source_files_properties(test_geometry_constexpr.cpp PROPERTIES COMPILE_OPTIONS "/constexpr:steps2000000")
endif()

mov_add_fuzz_test(fuzz_parse_version SOURCES fuzz_parse_version.cpp LIBRARIES mov::core CORPUS core/parse_version)
mov_add_fuzz_test(fuzz_parse_unit SOURCES fuzz_parse_unit.cpp LIBRARIES mov::core CORPUS core/parse_unit)
mov_add_fuzz_test(
    fuzz_parse_utc_datetime
    SOURCES fuzz_parse_utc_datetime.cpp
    LIBRARIES mov::core
    CORPUS core/parse_utc_datetime
)
mov_add_fuzz_test(fuzz_rfc3339 SOURCES fuzz_rfc3339.cpp LIBRARIES mov::core CORPUS core/rfc3339)
mov_add_fuzz_test(
    fuzz_parse_vertical_datum
    SOURCES fuzz_parse_vertical_datum.cpp
    LIBRARIES mov::core
    CORPUS core/parse_vertical_datum
)
mov_add_fuzz_test(
    fuzz_parse_quantity_token
    SOURCES fuzz_parse_quantity_token.cpp
    LIBRARIES mov::core
    CORPUS core/parse_quantity_token
)
mov_add_fuzz_test(fuzz_checked_time SOURCES fuzz_checked_time.cpp LIBRARIES mov::core CORPUS core/checked_time)
mov_add_fuzz_test(fuzz_normalize SOURCES fuzz_normalize.cpp LIBRARIES mov::core CORPUS core/normalize)

# HWM statistics. A separate executable only because it was added as a pure
# append to this file; it can be folded into mov_core_tests above.
mov_add_test(
    mov_core_hwm_tests
    SOURCES test_hwm.cpp test_hwm_stats.cpp
    CONSTEXPR_SOURCES test_hwm_constexpr.cpp test_hwm_stats_constexpr.cpp
    LIBRARIES mov::core
)

# The sums of model against observed, the measures and the peaks.
mov_add_test(
    mov_core_skill_tests
    SOURCES test_pair_moments.cpp test_skill.cpp test_peaks.cpp
    CONSTEXPR_SOURCES test_pair_moments_constexpr.cpp test_skill_constexpr.cpp
    LIBRARIES mov::core
)

# Each golden.txt is what the golden.py beside it prints; the golden tests read
# it. This keeps the two from drifting. The scripts need Python 3.11
# (statistics.linear_regression with proportional=True). CI presets set
# MOV_REQUIRE_GOLDEN_CHECKS so a runner without Python cannot skip the check
# silently.
option(MOV_REQUIRE_GOLDEN_CHECKS "Fail configuration if Python >= 3.11 is missing (the golden checks need it)" OFF)
find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    foreach(golden IN ITEMS hwm skill)
        add_test(
            NAME ${golden}_golden_is_current
            COMMAND
                ${Python3_EXECUTABLE} -I "${PROJECT_SOURCE_DIR}/tests/fixtures/core/${golden}/golden.py" --check
                "${PROJECT_SOURCE_DIR}/tests/fixtures/core/${golden}/golden.txt"
        )
    endforeach()
elseif(MOV_REQUIRE_GOLDEN_CHECKS)
    message(FATAL_ERROR "Python >= 3.11 not found, and MOV_REQUIRE_GOLDEN_CHECKS is ON")
else()
    message(STATUS "Python >= 3.11 not found: hwm_golden_is_current and skill_golden_is_current are not registered")
endif()

# Series operations, the datum shift and the settings of series. A separate executable only because
# it was added as a pure append to this file; it can be folded into
# mov_core_tests above.
mov_add_test(
    mov_core_ops_tests
    SOURCES test_series_ops.cpp test_datum_shift.cpp test_series_settings.cpp test_unit_system.cpp
    CONSTEXPR_SOURCES test_series_ops_constexpr.cpp test_unit_system_constexpr.cpp
    LIBRARIES mov::core
)

# Provider request vocabulary: windows, days, CO-OPS, USGS and NDBC requests,
# capabilities and offered(), the daily series; the app's queries, their
# defaults and the station types.
mov_add_test(
    mov_core_provider_tests
    SOURCES
        test_windows.cpp
        test_usgs.cpp
        test_capabilities.cpp
        test_daily_series.cpp
        test_query.cpp
        test_shared.cpp
        test_station_type.cpp
        test_gauge.cpp
        test_file_name.cpp
    CONSTEXPR_SOURCES
        test_windows_constexpr.cpp
        test_coops_constexpr.cpp
        test_usgs_constexpr.cpp
        test_capabilities_constexpr.cpp
        test_query_constexpr.cpp
        test_station_type_constexpr.cpp
        test_networks_constexpr.cpp
    LIBRARIES mov::core
)
mov_add_fuzz_test(fuzz_split SOURCES fuzz_split.cpp LIBRARIES mov::core CORPUS core/split)

# The tide engine: constituents, catalogue, astronomy (mov_core_tide_tests).
add_subdirectory(tide)
