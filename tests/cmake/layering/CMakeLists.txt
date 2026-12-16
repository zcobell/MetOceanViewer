# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Fixture project for tests/cmake/layering/run.cmake: the real
# cmake/Layering.cmake and mov_add_module(), plus one deliberate violation
# selected by CASE. Configured only, never built.

cmake_minimum_required(VERSION 4.4)
project(layering_fixture LANGUAGES CXX)

# Stand-ins for what the real top-level CMakeLists.txt provides.
add_library(mov_options INTERFACE)
add_library(mov_warnings INTERFACE)
add_library(mov::options ALIAS mov_options)
add_library(mov::warnings ALIAS mov_warnings)
function(mov_enable_static_analysis target)
endfunction()

include("${MOV_REPO}/cmake/Layering.cmake")

# A fake Qt that looks like the real imported targets.
# Its include directory exists (the clean case links it through app, and the
# generate step rejects a missing one); the check strips the build directory
# from the path, leaving the token QtCore.
add_library(Qt6::Core INTERFACE IMPORTED)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/qt/include/QtCore")
set_target_properties(
    Qt6::Core
    PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/qt/include/QtCore"
)
# Ones the clean case may link (from providers up): no path to check.
add_library(Qt6::Network INTERFACE IMPORTED)
add_library(Qt6::Concurrent INTERFACE IMPORTED)
set_target_properties(Qt6::Concurrent PROPERTIES INTERFACE_LINK_LIBRARIES Qt6::Core)
# Modules app may not link (MOV_LAYER_app_QT_FORBIDDEN), linked by the cases.
add_library(Qt6::Gui INTERFACE IMPORTED)
set_target_properties(Qt6::Gui PROPERTIES INTERFACE_LINK_LIBRARIES Qt6::Core)
add_library(Qt6::GuiPrivate INTERFACE IMPORTED)
add_library(Qt6::Qml INTERFACE IMPORTED)
add_library(Qt6::QmlIntegration INTERFACE IMPORTED)

mov_add_module(core SOURCES stub.cpp)
mov_add_module(io SOURCES stub.cpp PUBLIC_LINK mov::core)
# A header-only layer is an INTERFACE library, checked the same way.
mov_add_module(fetch PUBLIC_LINK mov::io)
mov_add_module(providers SOURCES stub.cpp PUBLIC_LINK mov::fetch PRIVATE_LINK Qt6::Network)
mov_add_module(view SOURCES stub.cpp PUBLIC_LINK mov::fetch)
mov_add_module(app SOURCES stub.cpp PUBLIC_LINK mov::providers mov::view Qt6::Core PRIVATE_LINK Qt6::Concurrent)
mov_add_module(ui SOURCES stub.cpp PUBLIC_LINK mov::app Qt6::Gui Qt6::Qml)
add_library(mov_cli STATIC stub.cpp)
target_link_libraries(mov_cli PRIVATE mov::providers)
mov_enforce_layer(mov_cli cli)

if(CASE STREQUAL "clean")
    # No violation: configure must succeed.
elseif(CASE STREQUAL "fetch_links_qt")
    target_link_libraries(mov_fetch INTERFACE $<LINK_ONLY:Qt6::Core>)
elseif(CASE STREQUAL "io_links_fetch")
    target_link_libraries(mov_io PRIVATE mov::fetch)
elseif(CASE STREQUAL "fetch_links_providers")
    target_link_libraries(mov_fetch INTERFACE mov_providers)
elseif(CASE STREQUAL "genex_link")
    target_link_libraries(mov_core PRIVATE $<$<CONFIG:Debug>:$<LINK_ONLY:Qt6::Core>>)
elseif(CASE STREQUAL "versionless_target")
    add_library(Qt::Core ALIAS Qt6::Core)
    target_link_libraries(mov_io PRIVATE Qt::Core)
elseif(CASE STREQUAL "link_flag")
    target_link_options(mov_io PRIVATE -lQt6Core)
elseif(CASE STREQUAL "bare_library_name")
    target_link_libraries(mov_core PRIVATE Qt6Core)
elseif(CASE STREQUAL "library_path")
    target_link_libraries(mov_core PRIVATE /opt/qt/lib/libQt6Core.so.6)
elseif(CASE STREQUAL "include_dir")
    target_include_directories(mov_core PRIVATE $<TARGET_PROPERTY:Qt6::Core,INTERFACE_INCLUDE_DIRECTORIES>)
elseif(CASE STREQUAL "direct_link")
    set_property(TARGET mov_core APPEND PROPERTY INTERFACE_LINK_LIBRARIES_DIRECT Qt6::Core)
elseif(CASE STREQUAL "transitive")
    add_library(helper INTERFACE)
    target_link_libraries(helper INTERFACE Qt6::Core)
    target_link_libraries(mov_io PRIVATE helper)
elseif(CASE STREQUAL "upward_link")
    target_link_libraries(mov_core PRIVATE mov::io)
elseif(CASE STREQUAL "view_links_qt")
    target_link_libraries(mov_view PRIVATE Qt6::Core)
elseif(CASE STREQUAL "view_links_providers")
    # Below view in the order, but excluded by name
    # (MOV_LAYER_view_MAY_NOT_LINK), before its Qt is reached.
    target_link_libraries(mov_view PRIVATE mov::providers)
elseif(CASE STREQUAL "fetch_links_view")
    target_link_libraries(mov_fetch INTERFACE mov::view)
elseif(CASE STREQUAL "view_links_app")
    target_link_libraries(mov_view PRIVATE mov::app)
elseif(CASE STREQUAL "cli_links_view")
    target_link_libraries(mov_cli PRIVATE mov::view)
elseif(CASE STREQUAL "cli_links_app")
    target_link_libraries(mov_cli PRIVATE mov::app)
elseif(CASE STREQUAL "app_links_qml")
    target_link_libraries(mov_app PRIVATE Qt6::Qml)
elseif(CASE STREQUAL "app_links_qml_integration")
    target_link_libraries(mov_app PUBLIC Qt6::QmlIntegration)
elseif(CASE STREQUAL "app_links_gui_private")
    target_link_libraries(mov_app PRIVATE Qt6::GuiPrivate)
elseif(CASE STREQUAL "app_links_gui_transitively")
    add_library(helper INTERFACE)
    target_link_libraries(helper INTERFACE Qt6::Gui)
    target_link_libraries(mov_app PRIVATE helper)
elseif(CASE STREQUAL "app_links_quick_library")
    target_link_libraries(mov_app PRIVATE /opt/qt/lib/libQt6Quick.so.6)
elseif(CASE STREQUAL "app_links_widgets_flag")
    target_link_options(mov_app PRIVATE -lQt6Widgets)
elseif(CASE STREQUAL "app_includes_gui_dir")
    target_include_directories(mov_app PRIVATE /opt/qt/include/QtGui)
elseif(CASE STREQUAL "app_links_location_framework")
    target_link_libraries(mov_app PRIVATE /opt/qt/lib/QtLocation.framework)
elseif(CASE STREQUAL "app_links_ui")
    target_link_libraries(mov_app PRIVATE mov::ui)
elseif(CASE STREQUAL "app_links_ui_qml")
    # A layer's suffixed targets belong to it.
    add_library(mov_ui_qml STATIC stub.cpp)
    target_link_libraries(mov_app PRIVATE mov_ui_qml)
elseif(CASE STREQUAL "cli_links_ui_qmlplugin")
    add_library(mov_ui_qmlplugin INTERFACE)
    target_link_libraries(mov_cli PRIVATE mov_ui_qmlplugin)
else()
    message(FATAL_ERROR "unknown CASE '${CASE}'")
endif()

mov_check_layering()
