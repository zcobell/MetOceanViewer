# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_ui_map: the map glue of the station layers (docs/gui-design.md §5.2,
# §5.5), part of the ui layer: the style expressions and css() from view's
# tables and the tokens' colors (StationStyle), and the sprites
# (GlyphSprite, sprite_atlas.hpp). Its headers carry no QML macros:
# ../qml_types/map_types.hpp registers the two types in the MetOceanViewer
# module (QML_FOREIGN), from the metatypes extracted here, as app's are.
find_package(Qt6 REQUIRED COMPONENTS Gui Concurrent)
add_library(
    mov_ui_map
    STATIC
    glyph_sprite.cpp
    sprite_atlas.cpp
    station_style.cpp
    # AUTOMOC finds a header only beside its source file or listed here.
    include/mov/ui/map/glyph_sprite.hpp
    include/mov/ui/map/station_style.hpp
)
target_include_directories(mov_ui_map PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mov_ui_map PUBLIC cxx_std_23)
target_link_libraries(
    mov_ui_map
    PUBLIC mov::view Qt6::Gui
    PRIVATE Qt6::Concurrent mov::options mov::warnings
)
mov_enable_static_analysis(mov_ui_map)
mov_enforce_layer(mov_ui_map ui)
qt_extract_metatypes(mov_ui_map)
