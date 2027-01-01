# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The Qt Quick shell:
#   mov_ui          the composition (CompositionRoot, run_application), startup
#                   code and the --self-test, shared by the app and the Qt
#                   tests
#   mov_ui_qml      QML module "MetOceanViewer" (qml/)
#   metoceanviewer  the application
# qt_standard_project_setup() runs in the top-level CMakeLists.txt, next to
# find_package(Qt6). How the application is packaged: cmake/Packaging.cmake.

# The QML module's URI: qml/CMakeLists.txt and app_identity.hpp.
set(MOV_QML_MODULE_URI MetOceanViewer)
# The design system's module (qml/design/) and the fonts it carries as
# resources, named once: its RESOURCES and app_identity.hpp's
# bundled_font_files, which register_fonts() loads, both come from here.
# qt_add_qml_module puts RESOURCES under :/qt/qml/<URI as a path>/.
set(MOV_DESIGN_QML_MODULE_URI ${MOV_QML_MODULE_URI}.Design)
string(REPLACE "." "/" MOV_DESIGN_QML_MODULE_PATH "${MOV_DESIGN_QML_MODULE_URI}")
set(MOV_BUNDLED_FONTS Inter-Regular.ttf Inter-Medium.ttf Inter-SemiBold.ttf MaterialSymbolsRounded.ttf)
list(TRANSFORM MOV_BUNDLED_FONTS REPLACE "^(.+)$" "std::string_view{\"\\1\"}" OUTPUT_VARIABLE bundled_fonts_cxx)
list(JOIN bundled_fonts_cxx ",\n    " MOV_BUNDLED_FONTS_CXX)
# <rhi/qrhi.h>, for the renderer's name (renderer.cpp), is found on request only.
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
add_subdirectory(chart)
add_subdirectory(map)
add_subdirectory(qml)

# mov_ui_qmlplugin, not just mov_ui_qml: the module is a static QML plugin, and
# linking the plugin target pulls in Qt's generated initializer, which
# registers the module so that loadFromModule() finds it without a
# Q_IMPORT_QML_PLUGIN in main(); likewise mov_ui_designplugin for
# MetOceanViewer.Design, whose resources hold the fonts (fonts.cpp).
# QMapLibre::Core is for QMapLibre::supportedRendererType() and the tile cache's
# Clear (maplibre_tile_cache.cpp); the map itself is
# the geoservices plugin, loaded at run time (mov_stage_maplibre_runtime). mov::app is the
# application state the composition owns. mov::io is for the PROJ data
# directory and the self-test, which also checks Qt Network's TLS and Qt
# Sql's SQLite driver.
mov_add_module(
    ui
    SOURCES
        application.cpp
        color_scheme.cpp
        crash_stack.cpp
        files_to_open.cpp
        fonts.cpp
        keychain_self_test.cpp
        map_graphics.cpp
        maplibre_tile_cache.cpp
        mapbox_probe.cpp
        offscreen_surfaces.cpp
        render_self_test.cpp
        renderer.cpp
        startup.cpp
        self_test.cpp
        session_end.cpp
    PUBLIC_LINK mov::app mov_ui_chart Qt6::Gui Qt6::Qml
    PRIVATE_LINK
        mov::core
        mov::io
        Qt6::GuiPrivate
        Qt6::Quick
        Qt6::Location
        Qt6::Network
        Qt6::Sql
        QMapLibre::Core
        mov_ui_qmlplugin
        mov_ui_designplugin
)
if(WIN32)
    # The stack of a crash (crash_stack.cpp).
    target_link_libraries(mov_ui PRIVATE dbghelp)
endif()
if(APPLE)
    target_sources(mov_ui PRIVATE session_end_mac.mm)
    target_link_libraries(mov_ui PRIVATE "-framework CoreServices" "-framework Foundation")
endif()
# mov/ui/app_identity.hpp: the identity and layout values the packages use too
# (cmake/Packaging.cmake), in one place.
configure_file(
    "${PROJECT_SOURCE_DIR}/cmake/app_identity.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/mov/ui/app_identity.hpp"
    @ONLY
)
target_include_directories(mov_ui PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/generated")

qt_add_executable(metoceanviewer WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(metoceanviewer PRIVATE mov::ui mov::options mov::warnings)
# The installer must not go over a running application.
if(WIN32)
    target_sources(metoceanviewer PRIVATE "${PROJECT_SOURCE_DIR}/packaging/windows/running_mutex.cpp")
endif()
mov_enable_static_analysis(metoceanviewer)
mov_enforce_layer(metoceanviewer ui)
mov_set_app_metadata(metoceanviewer)
mov_stage_maplibre_runtime(metoceanviewer)
mov_stage_projection_data(metoceanviewer)
mov_split_debug_info(metoceanviewer)
# The packages ship metocean-data (src/cli/qt, defined before this directory)
# beside the application (decision 48, docs/packaging.md).
mov_install_app(metoceanviewer TOOLS metocean-data)
