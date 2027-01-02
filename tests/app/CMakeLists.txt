# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Label qt: the app layer under a QCoreApplication, offscreen. The tests are
# held to app's layer rules (docs/gui-design.md §3.3, §8): the link check
# below, and the app_qt_includes scan of this directory.
# bench_station_search.cpp, bench_add_data.cpp, bench_compare_chart.cpp and
# bench_displayed.cpp are
# hidden benchmarks ("[.][benchmark]"), run by name.
mov_add_test(
    mov_app_tests
    QT
    SOURCES
        main.cpp
        bench_station_search.cpp
        bench_all_stations.cpp
        bench_add_data.cpp
        bench_compare_chart.cpp
        bench_displayed.cpp
        test_add_data.cpp
        test_run_options.cpp
        test_app_services.cpp
        test_all_stations.cpp
        test_all_stations_job.cpp
        test_all_stations_plan.cpp
        test_all_stations_table.cpp
        test_appearance.cpp
        test_catalog_refresher.cpp
        test_catalog_startup.cpp
        test_chart.cpp
        test_chart_content.cpp
        test_chart_drawing.cpp
        test_chart_page.cpp
        test_chart_keys.cpp
        test_chart_letters.cpp
        test_chart_models.cpp
        test_chart_picture.cpp
        test_chart_readout.cpp
        test_chart_surface.cpp
        test_chart_table_model.cpp
        test_chart_words.cpp
        test_clock.cpp
        test_compare_announcer.cpp
        test_compare_chart_feed.cpp
        test_compare_data.cpp
        test_compare_saved.cpp
        test_compare_export.cpp
        test_compare_panel.cpp
        test_compare_range_field.cpp
        test_compare_set.cpp
        test_compare_runs.cpp
        test_compare_undo.cpp
        test_compare_words.cpp
        test_comparison_card.cpp
        test_comparison_export.cpp
        test_comparison_reason.cpp
        test_comparison_words.cpp
        test_content_policy.cpp
        test_details.cpp
        test_details_chart.cpp
        test_details_runs.cpp
        test_details_words.cpp
        test_display_setting.cpp
        test_export.cpp
        test_file_saver.cpp
        test_export_words.cpp
        test_first_run.cpp
        test_hwm_export.cpp
        test_hwm_plot.cpp
        test_plot_picture.cpp
        test_geo_point.cpp
        test_kept_answers.cpp
        test_layer_forms.cpp
        test_layer_settings.cpp
        test_layer_words.cpp
        test_list_row.cpp
        test_locale_country.cpp
        test_map_camera.cpp
        test_map_marks.cpp
        test_marks.cpp
        test_map_pointer.cpp
        test_map_scale.cpp
        test_map_settings.cpp
        test_mapbox_setting.cpp
        test_menu_list_model.cpp
        test_message.cpp
        test_netcdf_queue.cpp
        test_network_tree_list_model.cpp
        test_notification_list_model.cpp
        test_pair_fetch.cpp
        test_project_layers.cpp
        test_query.cpp
        test_refresh_toasts.cpp
        test_release_check.cpp
        test_run_pairs.cpp
        test_saved_answers.cpp
        test_secret_store.cpp
        test_selection.cpp
        test_selection_fetch.cpp
        test_session_answer.cpp
        test_session_commands.cpp
        test_session_interleavings.cpp
        test_sessions.cpp
        test_settings.cpp
        test_settings_page.cpp
        test_side_panel_state.cpp
        test_stall_clock.cpp
        test_station_fetch.cpp
        test_station_layers.cpp
        test_station_search.cpp
        test_stations_here.cpp
        test_timer.cpp
        test_to_list.cpp
        test_usgs_key_setting.cpp
        test_zone_offsets.cpp
    # mov_nc_fixtures: Add data's netCDF files of the kinds not read.
    LIBRARIES mov::app mov::test_manual_time mov::test_providers mov_nc_fixtures Qt6::Core
    PARTS
        compare_data
        compare_announcer
        compare_chart
        station_fetch
        selection_fetch
        export
        details
        sessions
        session_commands
        all_stations
)
mov_enforce_layer(mov_app_tests app)
# The high-water marks' coordinate systems are looked up. The listener points
# mov::io at this build's proj.db: on Windows PROJ searches beside its DLL only,
# where a build tree has none.
target_sources(mov_app_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/io/support/proj_data_listener.cpp")
if(MOV_PROJ_DB)
    cmake_path(GET MOV_PROJ_DB PARENT_PATH app_tests_proj_dir)
    target_compile_definitions(mov_app_tests PRIVATE MOV_TEST_PROJ_DATA_DIR="${app_tests_proj_dir}")
endif()
# In parts, side by side: as one test it took 260 s of a full run, some of it
# waiting for the request gate's real spacing. An instrumented build takes
# longer.
get_target_property(app_tests mov_app_tests MOV_CTEST_NAMES)
set(app_tests_timeout 200)
if(MOV_ENABLE_COVERAGE OR MOV_ENABLE_SANITIZER_ADDRESS)
    set(app_tests_timeout 600)
endif()
set_tests_properties(${app_tests} PROPERTIES TIMEOUT ${app_tests_timeout})

# The startup cases (test_catalog_startup.cpp, hidden from the run above):
# each loads the compiled-in snapshots, seconds apiece and several times
# that under the sanitizers and coverage, so they are their own test with
# their own time limit.
add_test(NAME mov_app_startup COMMAND mov_app_tests "[startup]" --warn NoAssertions)
set_tests_properties(
    mov_app_startup
    PROPERTIES LABELS qt TIMEOUT 300 ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
if(WIN32)
    set_property(
        TEST mov_app_startup
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# The hidden [stress] cases of the selection's fetch (test_selection_fetch.cpp;
# docs/gui-design.md §8), as their own test, so they can be repeated alone:
#   ctest --preset dev-qt -R '^mov_app_selection_fetch_stress$' --repeat until-fail:200
add_test(NAME mov_app_selection_fetch_stress COMMAND mov_app_tests "[stress][selection_fetch]" --warn NoAssertions)
set_tests_properties(
    mov_app_selection_fetch_stress
    PROPERTIES LABELS qt TIMEOUT 120 ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
if(WIN32)
    set_property(
        TEST mov_app_selection_fetch_stress
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# The hidden [stress] cases of one station's fetch (C11; test_station_fetch.cpp):
# fetches added, restarted, cancelled and dropped at random, from their own
# signals and sink too (MOV_STRESS_SEED=<n> replays a run's actions).
#   ctest --preset dev-qt -R '^mov_app_station_fetch_stress$' --repeat until-fail:200
add_test(NAME mov_app_station_fetch_stress COMMAND mov_app_tests "[stress][station_fetch]" --warn NoAssertions)
set_tests_properties(
    mov_app_station_fetch_stress
    PROPERTIES LABELS qt TIMEOUT 120 ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
if(WIN32)
    set_property(
        TEST mov_app_station_fetch_stress
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# The hidden [stress] case of the compare set's fetches (C25;
# test_compare_data.cpp): members added, removed, retried and cancelled, and
# the range and the units changed, at random, from their signals too.
#   ctest --preset dev-qt -R '^mov_app_compare_data_stress$' --repeat until-fail:200
add_test(NAME mov_app_compare_data_stress COMMAND mov_app_tests "[stress][compare_data]" --warn NoAssertions)
set_tests_properties(
    mov_app_compare_data_stress
    PROPERTIES LABELS qt TIMEOUT 120 ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
if(WIN32)
    set_property(
        TEST mov_app_compare_data_stress
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# The keychain thread's stop when the QCoreApplication goes
# (keychain_teardown.cpp, its own main): a process stops the thread once, so
# each case is its own run.
mov_add_test(mov_app_keychain_teardown QT SOURCES keychain_teardown.cpp LIBRARIES mov::app Qt6::Core)
mov_enforce_layer(mov_app_keychain_teardown app)
add_test(NAME mov_app_keychain_teardown_blocked COMMAND mov_app_keychain_teardown blocked)
set_tests_properties(
    mov_app_keychain_teardown_blocked
    PROPERTIES LABELS qt TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# SecretStore over the real QtKeychain (test_keychain_backend.cpp), which
# includes QtKeychain's header for the error mapping. QtKeychain
# picks its Linux backend once per process, so each environment is its own
# run; a case skips unless its run's variable is set, so the executable run
# by hand never touches the user's keychain.
find_package(Qt6Keychain CONFIG REQUIRED)
mov_add_test(
    mov_app_keychain_tests
    QT
    SOURCES main.cpp test_keychain_backend.cpp
    LIBRARIES mov::app Qt6Keychain::Qt6Keychain Qt6::Core
)
mov_enforce_layer(mov_app_keychain_tests app)
# Catch2 exits 4 when every case skipped (macOS; the private keyring's tools
# missing).
set_tests_properties(mov_app_keychain_tests PROPERTIES SKIP_RETURN_CODE 4)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The default run: no session bus to reach (an address that does not
    # exist, no display to autolaunch one from), so QtKeychain finds no
    # Secret Service and the store falls back to its file, for real.
    set_property(
        TEST mov_app_keychain_tests
        APPEND
        PROPERTY ENVIRONMENT MOV_TEST_NO_KEYCHAIN=1 "DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/mov-test-no-bus"
    )
    set_property(
        TEST mov_app_keychain_tests
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION DISPLAY=unset: WAYLAND_DISPLAY=unset: QTKEYCHAIN_BACKEND=unset:
    )
    # The libsecret path against gnome-keyring on a private bus.
    add_test(
        NAME mov_app_keychain_private_keyring
        COMMAND
            sh "${CMAKE_CURRENT_SOURCE_DIR}/with_private_keyring.sh" "$<TARGET_FILE:mov_app_keychain_tests>" "[real]"
            --warn NoAssertions
    )
    set_tests_properties(
        mov_app_keychain_private_keyring
        PROPERTIES
            LABELS qt
            TIMEOUT 120
            SKIP_RETURN_CODE 4
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "QTKEYCHAIN_BACKEND=unset:;MOV_TEST_NO_KEYCHAIN=unset:"
    )
    # A private bus on which no Secret Service exists or can be activated.
    add_test(
        NAME mov_app_keychain_no_secret_service
        COMMAND
            sh "${CMAKE_CURRENT_SOURCE_DIR}/with_private_keyring.sh" --no-secret-service
            "$<TARGET_FILE:mov_app_keychain_tests>" "[no_secret_service]" --warn NoAssertions
    )
    set_tests_properties(
        mov_app_keychain_no_secret_service
        PROPERTIES
            LABELS qt
            TIMEOUT 120
            SKIP_RETURN_CODE 4
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "QTKEYCHAIN_BACKEND=unset:;MOV_TEST_NO_KEYCHAIN=unset:"
    )
endif()
