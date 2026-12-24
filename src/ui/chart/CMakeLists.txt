# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_ui_chart: the chart's lines on Qt Graphs (docs/chart-design.md §3.2,
# K6), part of the ui layer: GraphsLineFeeder, which LineLayer.qml uses, and
# the placing and clipping of its points (line_geometry.hpp, no Qt Graphs).
# These and LineLayer.qml are all of the application that knows Qt Graphs,
# and the headers here do not show it: hence the private link. As with
# mov_ui_map, ../qml_types/ registers the types, from the metatypes
# extracted here.
find_package(Qt6 REQUIRED COMPONENTS Graphs Quick)
add_library(
    mov_ui_chart
    STATIC
    graphs_line_feeder.cpp
    line_geometry.cpp
    # AUTOMOC finds a header only beside its source file or listed here.
    include/mov/ui/chart/graphs_line_feeder.hpp
)
target_include_directories(mov_ui_chart PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mov_ui_chart PUBLIC cxx_std_23)
target_link_libraries(mov_ui_chart PUBLIC mov::app Qt6::Quick PRIVATE Qt6::Graphs mov::options mov::warnings)
mov_enable_static_analysis(mov_ui_chart)
mov_enforce_layer(mov_ui_chart ui)
qt_extract_metatypes(mov_ui_chart)
