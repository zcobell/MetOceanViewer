# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_ui_qt_tests and mov_ui_tests share main.cpp (the app's startup steps,
# then Catch2).

# Qt6::GuiPrivate (the harness's key path) is found on request only.
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

# MetOceanViewerTests: the QML probes of the harness and registration tests.
add_subdirectory(qml)

# Label qt: identity, version, the maplibre plugin and the bundled fonts,
# without GL.
mov_add_test(
    mov_ui_qt_tests
    QT
    SOURCES
        main.cpp
        test_application.cpp
        test_map_graphics.cpp
        test_fonts.cpp
        test_mapbox_probe.cpp
        test_offscreen_surfaces.cpp
        ${PROJECT_SOURCE_DIR}/tests/providers/local_http_server.cpp
    LIBRARIES mov::ui mov::core Qt6::Location Qt6::Network
)
mov_stage_maplibre_runtime(mov_ui_qt_tests)
mov_stage_projection_data(mov_ui_qt_tests)

# Label live (skipped unless MOV_LIVE_API=1, and without MOV_MAPBOX_TOKEN):
# the Mapbox token check against Mapbox. Run by build directory:
#   MOV_LIVE_API=1 MOV_MAPBOX_TOKEN=pk... ctest --test-dir build/<preset> -L live
mov_add_test(mov_ui_live_tests LIVE QT SOURCES main.cpp test_mapbox_live.cpp LIBRARIES mov::ui Qt6::Network)

# The application's own --self-test, as the packaging smoke test runs it
# (docs/packaging.md), from the build tree: it passes, its PROJ check fails
# when the database it is pointed at is missing, and (label gui) it draws a
# map frame.
add_test(NAME metoceanviewer_self_test COMMAND metoceanviewer --self-test)
add_test(NAME metoceanviewer_self_test_detects_missing_proj_db COMMAND metoceanviewer --self-test)
mov_add_gui_run(metoceanviewer_self_test_render COMMAND $<TARGET_FILE:metoceanviewer> --self-test=render)
# Where the driver is too old for MapLibre (Mesa can pretend to be),
# the self-test says so in the words that the main window shows.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    mov_add_gui_run(
        metoceanviewer_self_test_render_tells_old_opengl
        COMMAND $<TARGET_FILE:metoceanviewer> --self-test=render
    )
    set_tests_properties(
        metoceanviewer_self_test_render_tells_old_opengl
        PROPERTIES
            ENVIRONMENT "MESA_GL_VERSION_OVERRIDE=2.1"
            PASS_REGULAR_EXPRESSION "FAIL map renders: The map needs OpenGL 3.0 with the shaders of OpenGL ES 3.0"
    )
endif()
set(self_tests metoceanviewer_self_test metoceanviewer_self_test_detects_missing_proj_db)
set_tests_properties(${self_tests} PROPERTIES TIMEOUT 120)
set_tests_properties(
    metoceanviewer_self_test
    metoceanviewer_self_test_detects_missing_proj_db
    PROPERTIES LABELS qt ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
set_property(
    TEST metoceanviewer_self_test_detects_missing_proj_db
    APPEND
    PROPERTY ENVIRONMENT "MOV_PROJ_DATA=${CMAKE_CURRENT_BINARY_DIR}/no-such-proj-dir"
)
# The failure it must report (the exit status is 1 then; a pass regex makes
# ctest ignore it).
set_tests_properties(
    metoceanviewer_self_test_detects_missing_proj_db
    PROPERTIES PASS_REGULAR_EXPRESSION "FAIL PROJ database: no usable proj.db; looked in"
)
# --self-test=keychain against a private Secret Service (Linux; the
# packaging smoke test runs the same against the AppImage).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(
        NAME metoceanviewer_self_test_keychain
        COMMAND
            sh "${PROJECT_SOURCE_DIR}/tests/app/with_private_keyring.sh" $<TARGET_FILE:metoceanviewer>
            --self-test=keychain
    )
    set_tests_properties(
        metoceanviewer_self_test_keychain
        PROPERTIES
            LABELS qt
            TIMEOUT 120
            SKIP_RETURN_CODE 4
            ENVIRONMENT QT_QPA_PLATFORM=offscreen
            ENVIRONMENT_MODIFICATION "QTKEYCHAIN_BACKEND=unset:"
    )
endif()
if(WIN32)
    set_property(
        TEST ${self_tests}
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# Label qt: the QML harness (mov/test/quick_harness.hpp) and its self-test
# (the plain-text check included), app's types as QML sees them, the
# composition root, the platform's color scheme, the application font in
# QML, the design system (tokens and their contrast, the text controls, the
# house controls of docs/gui-design.md §6.4, one file each), the About
# dialog, and the chart's line layer, view and timers. On Qt Quick's software renderer
# (quick_main.cpp), so no GL; no map is loaded. The harness's key path is Qt's
# platform input API (Qt6::GuiPrivate).
mov_add_test(
    mov_ui_quick_tests
    QT
    PARTS
        quit
        export
        compare_card
        session
        shell
        expanded_chart
        chart_motion
        details
        chart_view
        controls
        add_data
        scatter_plot
    SOURCES
        quick_main.cpp
        test_quick_harness.cpp
        test_app_types.cpp
        test_chart_types.cpp
        test_color_scheme.cpp
        test_composition_root.cpp
        test_files_to_open.cpp
        test_default_font.cpp
        test_plain_text_check.cpp
        test_quiet_focus.cpp
        test_text_controls.cpp
        test_tokens.cpp
        test_about_dialog.cpp
        test_all_stations_dialog.cpp
        test_also_here_row.cpp
        test_button.cpp
        test_calendar_field.cpp
        test_card.cpp
        test_check_box.cpp
        test_chip.cpp
        test_choice_list.cpp
        test_data_button.cpp
        test_date_field.cpp
        test_details_panel.cpp
        test_dialog_frame.cpp
        test_export_dialog.cpp
        test_field_button.cpp
        test_focus_ring.cpp
        test_focus_scroller.cpp
        test_icon_button.cpp
        test_menu.cpp
        test_menu_field.cpp
        test_modal_host.cpp
        test_model_comparison.cpp
        test_month_calendar.cpp
        test_motion.cpp
        test_picker_field.cpp
        test_popover.cpp
        test_progress_bar.cpp
        test_marks.cpp
        test_project_menu.cpp
        test_scatter_plot.cpp
        test_scroll_mark.cpp
        test_query_bar.cpp
        test_rail.cpp
        test_segmented_control.cpp
        test_session_menu.cpp
        test_swatch_menu.cpp
        test_text_field.cpp
        test_toast.cpp
        test_toast_area.cpp
        test_shell.cpp
        test_shell_commands.cpp
        test_add_data_drop.cpp
        test_add_data_dialog.cpp
        test_settings_dialog.cpp
        test_network_tree.cpp
        test_toggle.cpp
        test_tool_tip.cpp
        test_station_style.cpp
        test_station_map_style.cpp
        test_stations_here_view.cpp
        test_glyph_sprite.cpp
        test_map_pointer_area.cpp
        test_map_controls.cpp
        test_map_layout.cpp
        test_chart_compare.cpp
        test_compare_card.cpp
        test_chart_interaction.cpp
        test_chart_motion.cpp
        test_chart_table.cpp
        test_chart_view.cpp
        test_expanded_chart.cpp
        test_frame_timers.cpp
        test_line_geometry.cpp
        test_line_layer.cpp
    LIBRARIES
        mov::ui
        mov_ui_chart
        mov_ui_map
        mov_ui_test_qml
        mov_ui_test_qmlplugin
        mov::test_manual_time
        mov::test_providers
        Qt6::Quick
        Qt6::GuiPrivate
)
# The network tree's screenshots (test_network_tree.cpp), for review.
target_compile_definitions(mov_ui_quick_tests PRIVATE "MOV_SCREENSHOT_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/screenshots\"")
# mov_ui links QMapLibre::Core: its DLL beside the test on Windows.
mov_stage_maplibre_runtime(mov_ui_quick_tests)
# In parts, side by side: as one test it took 376 s of a full run. An
# instrumented build is several times as slow.
get_target_property(quick_tests mov_ui_quick_tests MOV_CTEST_NAMES)
set(quick_tests_timeout 200)
if(MOV_ENABLE_COVERAGE OR MOV_ENABLE_SANITIZER_ADDRESS)
    set(quick_tests_timeout 600)
endif()
set_tests_properties(${quick_tests} PROPERTIES TIMEOUT ${quick_tests_timeout})
# The sprites of a ratio-2 screen (docs/gui-design.md §5.5): the "[sprite]"
# cases again, with Qt scaling the offscreen screen by 2.
add_test(NAME mov_ui_quick_tests_dpr2 COMMAND mov_ui_quick_tests "[sprite]")
set_tests_properties(
    mov_ui_quick_tests_dpr2
    PROPERTIES LABELS qt TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2"
)
if(WIN32)
    set_property(
        TEST mov_ui_quick_tests_dpr2
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# Label gui: rendering, the screenshot for humans, the pixels of the chart's
# lines (test_line_layer_pixels.cpp) and of its axes with them
# (test_chart_view_pixels.cpp). bench_catalog_refresh.cpp and
# bench_map_layers.cpp are hidden benchmarks ("[.][benchmark]"), run by name;
# the chart's is tools/bench/chart_bench.
# In parts of about a minute or less: the chart's motion, whose clock has to be
# there before Qt's (mov/test/manual_animation.hpp), the review pictures (of the
# chart, of compared stations, then the others), the map's stillness, its layers,
# its keys, the date pickers, and the rest.
mov_add_test(
    mov_ui_tests
    GUI
    PARTS chart_motion run_window chart_window compare_window screenshot map-still map-layers map-keys date-pickers
    SOURCES
        main.cpp
        test_main_window.cpp
        test_map_layers.cpp
        test_map_keys.cpp
        test_date_pickers.cpp
        test_mapbox_tiles.cpp
        test_chart_image.cpp
        test_chart_interaction_pixels.cpp
        test_chart_motion_pixels.cpp
        test_chart_view_pixels.cpp
        test_expanded_chart_pixels.cpp
        test_plot_image.cpp
        test_scatter_plot_pixels.cpp
        test_line_layer_pixels.cpp
        bench_catalog_refresh.cpp
        bench_map_layers.cpp
        ${PROJECT_SOURCE_DIR}/tests/providers/local_http_server.cpp
    LIBRARIES
        mov::ui
        mov_ui_chart
        mov_ui_map
        mov_ui_test_qml
        mov_ui_test_qmlplugin
        mov::test_manual_time
        mov::test_providers
        Qt6::Quick
        Qt6::Location
        Qt6::Network
        Qt6::Sql
        Qt6::GuiPrivate
)
mov_stage_maplibre_runtime(mov_ui_tests)
# For the slowest part, the chart's pictures: 250 s with the others beside it on
# eight cores. The coverage and the ASan builds are about twice as slow.
get_target_property(ui_tests mov_ui_tests MOV_CTEST_NAMES)
set(ui_tests_timeout 450)
if(MOV_ENABLE_COVERAGE OR MOV_ENABLE_SANITIZER_ADDRESS)
    set(ui_tests_timeout 900)
endif()
set_tests_properties(${ui_tests} PROPERTIES TIMEOUT ${ui_tests_timeout})
# The chart's pixels ("[chart_pixels]") at a device pixel ratio of 2 (a Retina
# display), and of 1.25 and 1.5 (Windows at 125 and 150 %), where a logical
# pixel is not a whole number of the device's. The pixel reads are in logical px.
foreach(ratio IN ITEMS 2 1.25 1.5)
    string(REPLACE "." "_" suffix ${ratio})
    set(test mov_ui_tests_chart_dpr${suffix})
    mov_add_gui_run(${test} COMMAND $<TARGET_FILE:mov_ui_tests> "[chart_pixels]")
    set_tests_properties(${test} PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_SCALE_FACTOR=${ratio}")
endforeach()
# The compared stations' marks on the map at such ratios, and Mapbox's raster
# tiles, which it is asked for at the ratio.
foreach(ratio IN ITEMS 2 1.25)
    string(REPLACE "." "_" suffix ${ratio})
    set(test mov_ui_tests_compare_marks_dpr${suffix})
    mov_add_gui_run(${test} COMMAND $<TARGET_FILE:mov_ui_tests> "[compare-marks],[mapbox-tiles]")
    set_tests_properties(${test} PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_SCALE_FACTOR=${ratio}")
endforeach()
target_compile_definitions(mov_ui_tests PRIVATE "MOV_SCREENSHOT_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/screenshots\"")

# QML formatting (qmlformat), and the check rejecting what it exists to reject.
set(check_qml_format "${PROJECT_SOURCE_DIR}/cmake/CheckQmlFormat.cmake")
add_test(
    NAME qml_format
    COMMAND
        ${CMAKE_COMMAND} "-DQMLFORMAT=$<TARGET_FILE:Qt6::qmlformat>"
        "-DMOV_QML_DIRS=${PROJECT_SOURCE_DIR}/src/ui;${CMAKE_CURRENT_SOURCE_DIR}/qml" -P "${check_qml_format}"
)
add_test(
    NAME qml_format_rejects_unformatted
    COMMAND
        ${CMAKE_COMMAND} "-DQMLFORMAT=$<TARGET_FILE:Qt6::qmlformat>"
        "-DMOV_QML_DIRS=${PROJECT_SOURCE_DIR}/tests/cmake/qmlformat" -P "${check_qml_format}"
)
set_tests_properties(qml_format qml_format_rejects_unformatted PROPERTIES LABELS qt)

# Enum underlying types qmltyperegistrar can resolve, over the metatypes moc
# wrote for our modules (cmake/CheckQmlEnumTypes.cmake), and its twin.
set(check_qml_enum_types "${PROJECT_SOURCE_DIR}/cmake/CheckQmlEnumTypes.cmake")
add_test(
    NAME qml_enum_types
    COMMAND ${CMAKE_COMMAND} "-DMOV_METATYPES_DIR=${PROJECT_BINARY_DIR}/src" -P "${check_qml_enum_types}"
)
add_test(
    NAME qml_enum_types_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_METATYPES_DIR=${PROJECT_SOURCE_DIR}/tests/cmake/qml_enum_types" -P
        "${check_qml_enum_types}"
)
set_tests_properties(qml_enum_types qml_enum_types_rejects_violations PROPERTIES LABELS qt)
set_tests_properties(
    qml_enum_types_rejects_violations
    PROPERTIES PASS_REGULAR_EXPRESSION "Fixture::Qualified has underlying type std::uint8_t"
)
set_tests_properties(qml_format_rejects_unformatted PROPERTIES PASS_REGULAR_EXPRESSION "Not qmlformat-formatted")
