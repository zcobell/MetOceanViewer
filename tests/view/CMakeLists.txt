# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The view's rules (docs/gui-design.md section 8, the view rows): tables and
# truth tables at compile time (CONSTEXPR_SOURCES), pick, and the payload
# invariant on the catalog fixtures and the station snapshots, its GeoJSON
# parsed back with nlohmann/json (tests may include it; src may not, outside
# src/io/json/). bench_view.cpp holds hidden benchmarks.
find_package(nlohmann_json CONFIG REQUIRED)
mov_add_test(
    mov_view_tests
    SOURCES test_frosting.cpp test_marker.cpp test_pick.cpp test_station_payload.cpp test_station_ref.cpp bench_view.cpp
    CONSTEXPR_SOURCES test_layer_id_constexpr.cpp test_view_rules_constexpr.cpp
    LIBRARIES mov::view nlohmann_json::nlohmann_json
)
target_compile_definitions(mov_view_tests PRIVATE MOV_TEST_REPO_DIR="${PROJECT_SOURCE_DIR}")
