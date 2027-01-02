# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The view's rules (docs/gui-design.md section 8, the view rows): tables and
# truth tables at compile time (CONSTEXPR_SOURCES, one file per header), the
# settings, pick, and the payload invariant on the catalog fixtures and the
# station snapshots, its GeoJSON parsed back with nlohmann/json (tests may
# include it; src may not, outside src/io/json/). bench_view.cpp holds hidden
# benchmarks; bench_chart_kernel.cpp the chart kernel's at D69's workload.
find_package(nlohmann_json CONFIG REQUIRED)
mov_add_test(
    mov_view_tests
    SOURCES
        test_add_data.cpp
        test_add_form.cpp
        test_adjusted_table.cpp
        test_hwm_content.cpp
        test_hwm_payload.cpp
        test_hwm_plot.cpp
        test_run_form.cpp
        test_axis_key.cpp
        test_camera_position.cpp
        test_camera_view.cpp
        test_civil_time.cpp
        test_chart_facts.cpp
        test_chart_span.cpp
        test_class_limits.cpp
        test_column_grid.cpp
        test_compare.cpp
        test_compare_mark.cpp
        test_comparison.cpp
        test_peak_against.cpp
        test_coops_choice.cpp
        test_cursor_path.cpp
        test_dash.cpp
        test_decimate.cpp
        test_display.cpp
        test_export.cpp
        test_frosting.cpp
        test_history_limit.cpp
        test_menu_rows.cpp
        test_in_view.cpp
        test_map_description.cpp
        test_nested_rings.cpp
        test_last_shown.cpp
        test_network_tree.cpp
        test_type_states.cpp
        test_min_max_index.cpp
        test_observed_choice.cpp
        test_pairing.cpp
        test_pairing_snapshot.cpp
        test_pick.cpp
        test_plot_series.cpp
        test_project_payload.cpp
        test_project_summary.cpp
        test_query_state.cpp
        test_saved_answer.cpp
        test_saved_station.cpp
        test_search.cpp
        test_search_scope.cpp
        test_scale_bar.cpp
        test_series_display.cpp
        test_session.cpp
        test_session_laws.cpp
        test_shift_example.cpp
        test_settings.cpp
        test_same_place.cpp
        test_station_payload.cpp
        test_station_ref.cpp
        test_stations_here.cpp
        test_layer_choices.cpp
        test_layer_color.cpp
        test_letter_column.cpp
        test_tick_label_places.cpp
        test_time_steps.cpp
        test_time_ticks.cpp
        test_usgs_series_menu.cpp
        test_value_axis.cpp
        test_value_digits.cpp
        test_view_scale.cpp
        test_viewport.cpp
        test_zone_offsets.cpp
        bench_view.cpp
        bench_chart_kernel.cpp
    CONSTEXPR_SOURCES
        test_add_data_constexpr.cpp
        test_basemap_constexpr.cpp
        test_color_scheme_constexpr.cpp
        test_country_constexpr.cpp
        test_column_grid_constexpr.cpp
        test_compare_slot_constexpr.cpp
        test_coops_product_menu_constexpr.cpp
        test_dash_constexpr.cpp
        test_line_style_constexpr.cpp
        test_export_constexpr.cpp
        test_frosting_constexpr.cpp
        test_layer_id_constexpr.cpp
        test_marker_constexpr.cpp
        test_network_table_constexpr.cpp
        test_observed_choice_constexpr.cpp
        test_palette_constexpr.cpp
        test_plot_series_constexpr.cpp
        test_query_menus_constexpr.cpp
        test_range_preset_constexpr.cpp
        test_search_scope_constexpr.cpp
        test_state_keys_constexpr.cpp
        test_station_layer_constexpr.cpp
        test_tick_space_constexpr.cpp
        test_time_amount_constexpr.cpp
        test_time_span_constexpr.cpp
        test_time_steps_constexpr.cpp
        test_type_visibility_constexpr.cpp
        test_view_scale_constexpr.cpp
        test_viewport_constexpr.cpp
    LIBRARIES mov::view nlohmann_json::nlohmann_json
)
# session_maker.hpp: the sessions that the laws are tried on.
target_include_directories(mov_view_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/io" "${PROJECT_SOURCE_DIR}/src/io")
target_compile_definitions(mov_view_tests PRIVATE MOV_TEST_REPO_DIR="${PROJECT_SOURCE_DIR}")
mov_add_fuzz_test(fuzz_civil_time SOURCES fuzz_civil_time.cpp LIBRARIES mov::view CORPUS view/civil_time)

# Autoscale and the value ticks over any four doubles: a range, an extent
# and a spacing (docs/chart-design.md section 5.6).
mov_add_fuzz_test(fuzz_value_ticks SOURCES fuzz_value_ticks.cpp LIBRARIES mov::view CORPUS view/value_ticks)

# Decimation over any series, window and column count, against the oracle of
# decimate_oracle.hpp (docs/chart-design.md sections 5.2 and 5.3). Inputs
# longer than 4 kB add nothing: the samples repeat, and stop at 2,048.
mov_add_fuzz_test(
    fuzz_decimate
    SOURCES fuzz_decimate.cpp
    LIBRARIES mov::view mov::test_support
    CORPUS view/decimate
    MAX_LEN 4096
)

# ZoneOffsets and the time ticks over any table of transitions, window and
# space (docs/chart-design.md section 5.5).
mov_add_fuzz_test(fuzz_time_ticks SOURCES fuzz_time_ticks.cpp LIBRARIES mov::view CORPUS view/time_ticks)

# File names from station names of any file: every one is legal, short and
# valid UTF-8.
mov_add_fuzz_test(fuzz_file_stem SOURCES fuzz_file_stem.cpp LIBRARIES mov::view CORPUS view/file_stem)
