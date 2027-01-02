# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_app: the application's state and orchestration on Qt Core
# (docs/gui-design.md §3, §4): AppState and the view-models, AppServices,
# the clock and timers, settings, secrets, the netCDF queue, toasts and
# messages.
# It links none of the Qt modules of MOV_LAYER_app_QT_FORBIDDEN (Gui, Qml,
# Quick, ...) and includes by module path only those of
# MOV_LAYER_app_QT_ALLOWED (Core, Concurrent; the app_qt_includes test),
# both in cmake/Layering.cmake.
# Its headers carry no QML macros: ui registers the types QML sees
# (src/ui/qml_types/), finding them in the metatypes extracted here.
# Built with the Qt layers (MOV_ENABLE_QT).

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent)
# QtKeychain (vcpkg.json feature "gui", overlay port cmake/vcpkg-ports/
# qtkeychain): SecretStore's platform keychain (docs/gui-design.md §4.12).
# Static and private: qt_keychain.cpp alone uses it, and only the detail
# header detail/qt_keychain.hpp (for app's tests) names it. On Linux it
# links Qt6::DBus, which app's link rule allows.
find_package(Qt6Keychain CONFIG REQUIRED)
mov_add_module(
    app
    SOURCES
        add_data.cpp
        app_services.cpp
        also_here.cpp
        all_stations.cpp
        all_stations_job.cpp
        all_stations_plan.cpp
        all_stations_rows.cpp
        all_stations_table.cpp
        app_state.cpp
        appearance.cpp
        catalog_refresher.cpp
        catalog_startup.cpp
        chart.cpp
        chart_color.cpp
        chart_content.cpp
        chart_drawing.cpp
        chart_frame_models.cpp
        hover.cpp
        fitted_text.cpp
        hwm_breaks.cpp
        gauge_work.cpp
        kept_answers.cpp
        hwm_card.cpp
        hwm_classes_form.cpp
        hwm_export.cpp
        hwm_legend.cpp
        hwm_options.cpp
        hwm_plot_keys.cpp
        hwm_plot_panel.cpp
        hwm_plot_surface.cpp
        hwm_plot_words.cpp
        hwm_walk.cpp
        hwm_words.cpp
        chart_page.cpp
        image_job.cpp
        instant_text.cpp
        chart_keys.cpp
        chart_letters.cpp
        chart_models.cpp
        chart_panes.cpp
        chart_picture.cpp
        chart_readout.cpp
        chart_surface.cpp
        chart_table_model.cpp
        chart_words.cpp
        clock.cpp
        choice_catalog.cpp
        compare.cpp
        compare_announcer.cpp
        compare_chart_feed.cpp
        compare_data.cpp
        compare_panel.cpp
        compare_range_field.cpp
        compare_set.cpp
        compare_undo.cpp
        compare_words.cpp
        compared_marks.cpp
        comparison_card.cpp
        comparison_export.cpp
        comparison_models.cpp
        comparison_reason.cpp
        comparison_words.cpp
        data_state.cpp
        details.cpp
        details_chart.cpp
        details_words.cpp
        display_setting.cpp
        display_task.cpp
        displayed.cpp
        edited_series.cpp
        export.cpp
        export_source.cpp
        export_words.cpp
        file_saver.cpp
        drawn_stations.cpp
        first_run.cpp
        keychain_thread.cpp
        layer_color.cpp
        layer_words.cpp
        locale_country.cpp
        map_camera.cpp
        map_marks.cpp
        map_pointer.cpp
        map_scale.cpp
        map_settings.cpp
        mapbox_setting.cpp
        mapbox_token.cpp
        mapbox_token_check.cpp
        menu_list_model.cpp
        member_runs.cpp
        model_comparison.cpp
        model_inspection.cpp
        netcdf_queue.cpp
        network_tree_list_model.cpp
        no_keychain.cpp
        notification_list_model.cpp
        pair_fetch.cpp
        pair_picker.cpp
        pair_question.cpp
        place_looks.cpp
        place_words.cpp
        plot_picture.cpp
        position_text.cpp
        project_layer.cpp
        project_layer_list_model.cpp
        provider_layer.cpp
        qt_keychain.cpp
        query.cpp
        range_field.cpp
        quit_guard.cpp
        recent_sessions.cpp
        refresh_toasts.cpp
        release_check.cpp
        run_options.cpp
        run_pairs.cpp
        run_statistics.cpp
        run_words.cpp
        saved_answers.cpp
        saved_stations.cpp
        search_fold.cpp
        secret_store.cpp
        secret_words.cpp
        selected_file.cpp
        selection.cpp
        selection_fetch.cpp
        series_list_model.cpp
        session_capture.cpp
        session_commands.cpp
        session_install.cpp
        session_room.cpp
        session_words.cpp
        sessions.cpp
        settings_file.cpp
        settings_page.cpp
        settings_store.cpp
        settings_toasts.cpp
        settings_writer.cpp
        shift_form.cpp
        side_panel_state.cpp
        skill_row.cpp
        station_choices.cpp
        station_facts.cpp
        stall_clock.cpp
        station_fetch.cpp
        station_layers.cpp
        station_search.cpp
        stations_here.cpp
        timer.cpp
        to_message.cpp
        typed_number.cpp
        units_form.cpp
        usgs_key.cpp
        usgs_key_setting.cpp
        view_box.cpp
        zone_offsets.cpp
        zone_source.cpp
        # AUTOMOC finds a header only beside its source file or listed here:
        # every public header with Q_OBJECT or Q_GADGET.
        include/mov/app/add_data.hpp
        include/mov/app/also_here.hpp
        include/mov/app/all_stations.hpp
        include/mov/app/all_stations_job.hpp
        include/mov/app/all_stations_table.hpp
        include/mov/app/app_state.hpp
        include/mov/app/appearance.hpp
        include/mov/app/catalog_refresher.hpp
        include/mov/app/catalog_startup.hpp
        include/mov/app/chart.hpp
        include/mov/app/chart_color.hpp
        include/mov/app/chart_models.hpp
        include/mov/app/chart_surface.hpp
        include/mov/app/chart_table_model.hpp
        include/mov/app/chart_values.hpp
        include/mov/app/compare.hpp
        include/mov/app/compare_announcer.hpp
        include/mov/app/compare_chart_feed.hpp
        include/mov/app/compare_data.hpp
        include/mov/app/compare_panel.hpp
        include/mov/app/compare_range_field.hpp
        include/mov/app/compare_set.hpp
        include/mov/app/compare_undo.hpp
        include/mov/app/compare_words.hpp
        include/mov/app/comparison_card.hpp
        include/mov/app/comparison_export.hpp
        include/mov/app/comparison_models.hpp
        include/mov/app/data_state.hpp
        include/mov/app/details.hpp
        include/mov/app/display_setting.hpp
        include/mov/app/export.hpp
        include/mov/app/export_source.hpp
        include/mov/app/file_saver.hpp
        include/mov/app/first_run.hpp
        include/mov/app/geo_point.hpp
        include/mov/app/hover.hpp
        include/mov/app/hwm_breaks.hpp
        include/mov/app/hwm_card.hpp
        include/mov/app/hwm_classes_form.hpp
        include/mov/app/hwm_export.hpp
        include/mov/app/hwm_legend.hpp
        include/mov/app/hwm_options.hpp
        include/mov/app/hwm_plot_keys.hpp
        include/mov/app/hwm_plot_panel.hpp
        include/mov/app/hwm_plot_surface.hpp
        include/mov/app/hwm_plot_types.hpp
        include/mov/app/hwm_plot_words.hpp
        include/mov/app/hwm_walk.hpp
        include/mov/app/layer_color.hpp
        include/mov/app/map_camera.hpp
        include/mov/app/map_marks.hpp
        include/mov/app/map_pointer.hpp
        include/mov/app/map_scale.hpp
        include/mov/app/map_settings.hpp
        include/mov/app/mapbox_setting.hpp
        include/mov/app/menu_list_model.hpp
        include/mov/app/network_tree_list_model.hpp
        include/mov/app/notification_list_model.hpp
        include/mov/app/layer_key.hpp
        include/mov/app/member_runs.hpp
        include/mov/app/model_comparison.hpp
        include/mov/app/pair_fetch.hpp
        include/mov/app/pair_picker.hpp
        include/mov/app/place_looks.hpp
        include/mov/app/project_layer_list_model.hpp
        include/mov/app/query.hpp
        include/mov/app/range_field.hpp
        include/mov/app/quit_guard.hpp
        include/mov/app/recent_sessions.hpp
        include/mov/app/session_commands.hpp
        include/mov/app/session_question.hpp
        include/mov/app/session_room.hpp
        include/mov/app/release_check.hpp
        include/mov/app/run_options.hpp
        include/mov/app/run_pairs.hpp
        include/mov/app/saved_answers.hpp
        include/mov/app/saved_stations.hpp
        include/mov/app/selected_file.hpp
        include/mov/app/selection.hpp
        include/mov/app/selection_fetch.hpp
        include/mov/app/series_list_model.hpp
        include/mov/app/sessions.hpp
        include/mov/app/settings_page.hpp
        include/mov/app/settings_store.hpp
        include/mov/app/settings_writer.hpp
        include/mov/app/shift_form.hpp
        include/mov/app/side_panel_state.hpp
        include/mov/app/station_choices.hpp
        include/mov/app/station_fetch.hpp
        include/mov/app/station_layers.hpp
        include/mov/app/station_search.hpp
        include/mov/app/stations_here.hpp
        include/mov/app/toast.hpp
        include/mov/app/units_form.hpp
        include/mov/app/usgs_key_setting.hpp
        include/mov/app/view_box.hpp
    PUBLIC_LINK mov::providers mov::view Qt6::Core
    PRIVATE_LINK Qt6::Concurrent Qt6Keychain::Qt6Keychain
)
# The metatypes of app's Q_OBJECTs and Q_GADGETs, for the QML type registrar
# of a module that links mov_app (QML_FOREIGN; docs/gui-design.md §3.2).
qt_extract_metatypes(mov_app)
