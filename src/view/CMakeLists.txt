# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_view: the presentation rules of the application (docs/gui-design.md
# §3.1, decision 77): what is shown and how, as pure functions over values.
# Qt-free, under the 90 % coverage gate of core, io and fetch; it may link
# core, io and fetch (cmake/Layering.cmake). app links it; the CLI does not,
# so a design change never touches what the CLI links.

mov_add_module(
    view
    SOURCES
        camera_position.cpp
        camera_view.cpp
        civil_time.cpp
        add_data.cpp
        add_form.cpp
        adjusted_table.cpp
        hwm_content.cpp
        hwm_payload.cpp
        hwm_plot.cpp
        run_answers.cpp
        run_form.cpp
        run_sharing.cpp
        axis_key.cpp
        chart_facts.cpp
        class_limits.cpp
        compare.cpp
        compare_mark.cpp
        comparison.cpp
        coops_choice.cpp
        cursor_path.cpp
        dash.cpp
        decimate.cpp
        display.cpp
        export.cpp
        history_limit.cpp
        in_view.cpp
        layer_choices.cpp
        layer_color.cpp
        letter_column.cpp
        map_description.cpp
        nested_rings.cpp
        last_shown.cpp
        network_tree.cpp
        observed_choice.cpp
        pairing.cpp
        parting_box.cpp
        peak_against.cpp
        pick.cpp
        plot_series.cpp
        project_payload.cpp
        project_summary.cpp
        query_state.cpp
        same_place.cpp
        saved_answer.cpp
        saved_station.cpp
        search.cpp
        scale_bar.cpp
        series_display.cpp
        session.cpp
        shift_example.cpp
        settings.cpp
        station_payload.cpp
        tick_label_places.cpp
        type_states.cpp
        time_steps.cpp
        time_ticks.cpp
        usgs_series_menu.cpp
        value_axis.cpp
        value_digits.cpp
        view_scale.cpp
        viewport.cpp
        visible_range.cpp
        zone_offsets.cpp
    PUBLIC_LINK mov::core mov::io mov::fetch
)
