# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DMOV_REPO=... -P run.cmake
#
# cmake/CheckQmlPlainText.cmake must report each rule's violations in the
# fixture tree here (src/ui/qml/Panel.qml, Imports.qml, Unbalanced.qml,
# design/Labels.qml, design/Imports.qml),
# with their lines (after multi-line comments and literals too), and nothing
# else: not comments, string and template literals, a type that is only
# named, or PlainText set where it counts. It must accept the clean tree
# and fail on a missing directory and on one without QML.

set(scanner "${MOV_REPO}/cmake/CheckQmlPlainText.cmake")

function(run_scanner root out_result out_output)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DMOV_REPO=${root}" -P "${scanner}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    set(${out_result} "${result}" PARENT_SCOPE)
    set(${out_output} "${output}" PARENT_SCOPE)
endfunction()

set(failures "")

run_scanner("${CMAKE_CURRENT_LIST_DIR}" result output)
if(result EQUAL 0)
    list(APPEND failures "a tree with markup-capable text was accepted")
endif()
set(expected
    "src/ui/qml/Panel.qml:20: [raw_text_element] Text {"
    "src/ui/qml/Panel.qml:24: [raw_text_element] Label {"
    "src/ui/qml/Panel.qml:29: [raw_text_element] TextEdit {"
    "src/ui/qml/Panel.qml:34: [raw_text_element] TextArea {"
    "src/ui/qml/Panel.qml:40: [raw_text_element] T.Label {"
    "src/ui/qml/Panel.qml:44: [raw_text_element] Q.Text {"
    "src/ui/qml/Panel.qml:48: [text_format_set] textFormat"
    "src/ui/qml/Panel.qml:48: [markup_format] Text.StyledText"
    "src/ui/qml/Panel.qml:52: [text_format_set] textFormat"
    "src/ui/qml/Panel.qml:64: [text_format_set] textFormat"
    "src/ui/qml/Panel.qml:64: [markup_format] Text.RichText"
    "src/ui/qml/Panel.qml:68: [markup_format] Text.MarkdownText"
    "src/ui/qml/Panel.qml:69: [markup_format] Qt.RichText"
    "src/ui/qml/Panel.qml:70: [markup_format] TextEdit.RichText"
    "src/ui/qml/Panel.qml:71: [markup_format] Label.StyledText"
    "src/ui/qml/Imports.qml:9: [unqualified_controls_import] import QtQuick.Controls"
    "src/ui/qml/Imports.qml:10: [unqualified_controls_import] import QtQuick.Controls.Basic"
    "src/ui/qml/Imports.qml:21: [attached_tool_tip] ToolTip.text"
    "src/ui/qml/Imports.qml:22: [attached_tool_tip] Basic.ToolTip.visible"
    "src/ui/qml/Imports.qml:29: [attached_tool_tip] ToolTip.show"
    "src/ui/qml/Unbalanced.qml:11: [unbalanced] } closes no block"
    "src/ui/qml/Unbalanced.qml:13: [unbalanced] { is never closed"
    "src/ui/qml/design/Labels.qml:21: [not_plain_text] T.Label {"
    "src/ui/qml/design/Labels.qml:25: [not_plain_text] Text {"
    "src/ui/qml/design/Labels.qml:33: [not_plain_text] Text {"
    "src/ui/qml/design/Labels.qml:34: [markup_format] Text.AutoText"
    "src/ui/qml/design/Labels.qml:34: [format_not_plain] textFormat"
    "src/ui/qml/design/Labels.qml:37: [not_plain_text] TextEdit {"
    "src/ui/qml/design/Labels.qml:42: [not_plain_text] Text {"
    "src/ui/qml/design/Labels.qml:43: [format_not_plain] textFormat"
    "src/ui/qml/design/Labels.qml:52: [markup_format] Text.RichText"
    "src/ui/qml/design/Labels.qml:52: [format_not_plain] textFormat"
    "src/ui/qml/design/Imports.qml:9: [controls_import_in_design] import QtQuick.Controls.Basic"
    "src/ui/qml/design/Imports.qml:10: [controls_import_in_design] import QtQuick.Controls"
)
foreach(reported IN LISTS expected)
    string(FIND "${output}" "${reported}" position)
    if(position EQUAL -1)
        list(APPEND failures "not reported: ${reported}")
    endif()
endforeach()
# Nothing else: one report per expected line.
string(REGEX MATCHALL "\\.qml:[0-9]+: " reports "${output}")
list(LENGTH reports report_count)
list(LENGTH expected expected_count)
if(NOT report_count EQUAL expected_count)
    list(APPEND failures "${report_count} reports, expected ${expected_count}")
endif()
if(failures)
    list(APPEND failures "scanner output:\n${output}")
endif()

run_scanner("${CMAKE_CURRENT_LIST_DIR}/clean" result output)
if(NOT result EQUAL 0)
    list(APPEND failures "the clean tree was rejected:\n${output}")
endif()

run_scanner("${CMAKE_CURRENT_LIST_DIR}/does-not-exist" result output)
if(result EQUAL 0 OR NOT output MATCHES "does not exist")
    list(APPEND failures "a missing directory was accepted")
endif()

run_scanner("${CMAKE_CURRENT_LIST_DIR}/no_qml" result output)
if(result EQUAL 0 OR NOT output MATCHES "No \\.qml files")
    list(APPEND failures "a directory without QML was accepted")
endif()

if(failures)
    list(JOIN failures "\n" report)
    message(FATAL_ERROR "${report}")
endif()
message(STATUS "QML plain-text gate: all cases behave")
