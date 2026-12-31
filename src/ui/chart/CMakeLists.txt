# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_ui_chart: the lines of the chart for LineLayer.qml, which draws them, part
# of the ui layer: LineFeeder, their list models, and the placing and clipping of
# their points (line_geometry.hpp); the timers that give the chart one drawing a
# frame (frame_timers.hpp); the chart and the plot as images, painted
# (chart_painter.hpp, plot_painter.hpp, chart_image.hpp, picture_file.hpp); and the discs of the scatter plot of high-water marks
# (mark_discs.hpp). As with mov_ui_map, ../qml_types/ registers the types, from
# the metatypes extracted here.
add_library(
    mov_ui_chart
    STATIC
    chart_image.cpp
    chart_painter.cpp
    frame_timers.cpp
    line_feeder.cpp
    line_geometry.cpp
    disc_look.cpp
    mark_discs.cpp
    picture_file.cpp
    plot_painter.cpp
    # AUTOMOC finds a header only beside its source file or listed here.
    include/mov/ui/chart/line_feeder.hpp
    include/mov/ui/chart/disc_look.hpp
    include/mov/ui/chart/mark_discs.hpp
)
target_include_directories(mov_ui_chart PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mov_ui_chart PUBLIC cxx_std_23)
target_link_libraries(mov_ui_chart PUBLIC mov::app Qt6::Gui Qt6::Qml Qt6::Quick PRIVATE mov::options mov::warnings)
mov_enable_static_analysis(mov_ui_chart)
mov_enforce_layer(mov_ui_chart ui)
qt_extract_metatypes(mov_ui_chart)
