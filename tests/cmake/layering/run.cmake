# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DMOV_REPO=... -DWORK_DIR=... -DGENERATOR=... -DCXX_COMPILER=... -P run.cmake
#
# Configures the fixture project once per CASE: "clean" must succeed, every
# other case must fail with a layering violation. A case listed in
# expected_match_<case> must also be reported as matching that pattern
# fragment: a module name is matched whole (Qml never stands for
# QmlIntegration), view's excluded layer is named, and a layer's suffixed
# targets (mov_ui_qml) count as the layer.

set(violating_cases
    genex_link
    versionless_target
    link_flag
    bare_library_name
    library_path
    include_dir
    direct_link
    transitive
    upward_link
    fetch_links_qt
    io_links_fetch
    fetch_links_providers
    view_links_qt
    view_links_providers
    fetch_links_view
    view_links_app
    cli_links_view
    cli_links_app
    app_links_qml
    app_links_qml_integration
    app_links_gui_private
    app_links_gui_transitively
    app_links_quick_library
    app_links_widgets_flag
    app_includes_gui_dir
    app_links_location_framework
    app_links_ui
    app_links_ui_qml
    cli_links_ui_qmlplugin
)
set(expected_match_view_links_providers "\\(providers\\)\\(_")
set(expected_match_app_links_ui_qml "\\^mov\\(_\\|::\\)\\(ui\\|cli\\)\\(_")
set(expected_match_cli_links_ui_qmlplugin "\\|ui\\)\\(_")
set(expected_match_app_links_qml "::Qml\\(Private\\)")
set(expected_match_app_links_qml_integration "::QmlIntegration\\(Private\\)")
set(expected_match_app_links_gui_private "::Gui\\(Private\\)")
set(expected_match_app_links_gui_transitively "::Gui\\(Private\\)")
set(expected_match_app_links_quick_library "Qt\\[0-9\\]\\+Quick\\(")
set(expected_match_app_links_widgets_flag "-lQt\\[0-9\\]\\+Widgets")
set(expected_match_app_includes_gui_dir "QtGui\\(")
set(expected_match_app_links_location_framework "QtLocation\\(")
set(failures "")
foreach(case IN ITEMS clean ${violating_cases})
    set(build_dir "${WORK_DIR}/${case}")
    file(REMOVE_RECURSE "${build_dir}")
    execute_process(
        COMMAND
            "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}" -B "${build_dir}" -G "${GENERATOR}"
            "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}" "-DMOV_REPO=${MOV_REPO}" "-DCASE=${case}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    if(case STREQUAL "clean")
        if(NOT result EQUAL 0)
            list(APPEND failures "clean: configure failed:\n${output}")
        endif()
    elseif(result EQUAL 0 OR NOT output MATCHES "Layering violation")
        list(APPEND failures "${case}: not rejected:\n${output}")
    elseif(DEFINED expected_match_${case} AND NOT output MATCHES "matches [^\n]*${expected_match_${case}}")
        list(APPEND failures "${case}: rejected, but not as ${expected_match_${case}}:\n${output}")
    else()
        string(REGEX MATCH "  mov_[a-z]+ -> [^\n]*" chain "${output}")
        message(STATUS "${case}: rejected (${chain})")
    endif()
endforeach()

if(failures)
    list(JOIN failures "\n" report)
    message(FATAL_ERROR "${report}")
endif()
