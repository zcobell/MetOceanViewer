# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_REPO=<root>" -P CheckQmlPlainText.cmake
#
# Fails unless every text element written in the application's QML shows
# plain text (docs/gui-design.md §3.3, decision S10): Qt's Text defaults to
# AutoText, which renders any markup it detects, so text from outside
# (station names, release notes, error messages) could restyle itself.
# The house controls (§6.4) are what keep it plain, so the gate also keeps
# Qt's styled controls from standing in for them. Every .qml file under
# <root>/src/ui is read. Eight rules, and unbalanced braces:
#
#   raw_text_element   Outside src/ui/qml/design/, an element whose type is
#                      Text, Label, TextEdit or TextArea, qualified or not
#                      (Q.Text, T.Label): the design system's controls wrap
#                      them.
#   text_format_set    Outside src/ui/qml/design/, the name textFormat at
#                      all: a consumer has no reason to set it.
#   markup_format      Anywhere, a name ending in .RichText, .StyledText,
#                      .MarkdownText or .AutoText (Text., Qt., Label., ...).
#   not_plain_text     Inside src/ui/qml/design/, a text element, qualified
#                      or not, whose own block does not set
#                      `textFormat: Text.PlainText` (a nested element's
#                      setting does not count).
#   format_not_plain   Inside src/ui/qml/design/, a textFormat, wherever it
#                      is (a State's PropertyChanges too), that is not
#                      followed by `: Text.PlainText`.
#   unqualified_controls_import
#                      Outside src/ui/qml/design/, an import of
#                      QtQuick.Controls or one of its styles without `as`:
#                      its Button, CheckBox, TextField and ToolTip and the
#                      house ones share names, and the later import wins,
#                      so reordering the imports would silently swap them.
#   controls_import_in_design
#                      Inside src/ui/qml/design/, any import of
#                      QtQuick.Controls: the house controls are built on
#                      QtQuick.Templates only.
#   attached_tool_tip  Anywhere, the attached ToolTip (`ToolTip.text`,
#                      `Basic.ToolTip.visible`): it makes Qt's shared
#                      tooltip, a Basic one showing AutoText, which belongs
#                      to the engine, so the run-time check below never
#                      sees it. Declare a house ToolTip in the control.
#
# Scope: elements written in our QML. A control's own text (a Basic
# Dialog's title Label) is checked at run time instead: every QuickHarness
# and the main window's GUI test run mov::test::non_plain_text_items
# (tests/support/include/mov/test/plain_text.hpp).
#
# The files are tokenized, not matched line by line: comments and string
# and template literals are skipped, an element is a type name followed by
# `{`, and braces are matched, so "its own block" is exact. A brace that
# does not match is reported (unbalanced). One known limit: a JavaScript
# regular expression literal is not recognized, so a brace or quote inside
# one (/[{]/) is read as code and unbalances the file; write such a pattern
# as new RegExp("[{]") instead. The test QML (tests/ui/qml) is not read:
# its probes test the harness, not the application's text. The one
# exception, ToastListProbe.qml, stands in for G9's toast area and shows
# only house Toasts, which this gate reads in src/ui/qml/design; G9
# deletes it. Registered as
# the ctest test qml_plain_text; its twin, qml_plain_text_rejects_violations
# (tests/cmake/qml_plain_text/run.cmake), shows it rejecting each rule.

cmake_minimum_required(VERSION 4.4)

if(NOT MOV_REPO)
    message(FATAL_ERROR "MOV_REPO is not set")
endif()

set(scanned_dir "src/ui")
set(design_dir "src/ui/qml/design/")
if(NOT IS_DIRECTORY "${MOV_REPO}/${scanned_dir}")
    message(FATAL_ERROR "QML directory '${MOV_REPO}/${scanned_dir}' does not exist")
endif()
file(GLOB_RECURSE sources "${MOV_REPO}/${scanned_dir}/*.qml")
if(NOT sources)
    message(FATAL_ERROR "No .qml files under ${MOV_REPO}/${scanned_dir}")
endif()

# A file's text becomes a CMake list of tokens, so `;`, `[`, `]` and `\`,
# which list handling interprets, are replaced by control characters first.
string(ASCII 1 semicolon)
string(ASCII 2 open_bracket)
string(ASCII 3 close_bracket)
string(ASCII 4 backslash)

# The tokens, tried in this order at each position (the regex engine takes
# the first alternative that matches): comments, string literals (an
# escaped character is the backslash's stand-in and any character), names
# with their dots (`Text.PlainText`, `T.Label` are one token), a line
# break, a brace, a run of anything else, and any single character left (a
# lone slash, an unterminated quote).
set(token_regex
    "//[^\n]*"
    "/\\*([^*]|\\*+[^*/])*\\*+/"
    "\"([^\"${backslash}\n]|${backslash}.)*\""
    "'([^'${backslash}\n]|${backslash}.)*'"
    "`([^`${backslash}]|${backslash}.)*`"
    "[A-Za-z_][A-Za-z0-9_.]*"
    "\n"
    "[{}]"
    "[^A-Za-z_{}\n\"'`/]+"
    "."
)
list(JOIN token_regex "|" token_regex)

set(raw_text_type_regex "^([A-Za-z_][A-Za-z0-9_]*\\.)?(Text|Label|TextEdit|TextArea)$")
set(markup_format_regex "\\.(RichText|StyledText|MarkdownText|AutoText)$")
set(text_format_regex "(^|\\.)textFormat$")
set(controls_module_regex "^QtQuick\\.Controls(\\.|$)")
set(attached_tool_tip_regex "(^|\\.)ToolTip\\.[a-z]")

# What to do about each rule, printed once under the reports.
set(advice_raw_text_element "use TextLabel, NumberLabel or Icon from MetOceanViewer.Design")
set(advice_text_format_set "drop it: the design controls fix the format")
set(advice_markup_format "show plain text only")
set(advice_not_plain_text "set textFormat: Text.PlainText in the element's own block")
set(advice_format_not_plain "the only format a design control may set is Text.PlainText")
set(advice_unbalanced "match the braces (a regular expression literal with a brace: use new RegExp)")
set(advice_unqualified_controls_import "qualify it (import QtQuick.Controls.Basic as Basic) and write Basic.Pane")
set(advice_controls_import_in_design "build the control on QtQuick.Templates (import QtQuick.Templates as T)")
set(advice_attached_tool_tip "declare a house ToolTip { text: ... } in the control instead")

set(violations "")
set(rules_seen "")
macro(report line rule detail)
    string(APPEND violations "\n  ${relative}:${line}: [${rule}] ${detail}")
    list(APPEND rules_seen ${rule})
endmacro()

# Ends the line of an import of QtQuick.Controls that met no `as`.
macro(end_import)
    if(import_state STREQUAL "controls")
        report(${import_line} unqualified_controls_import "import ${import_module}")
    endif()
    set(import_state "idle")
endmacro()

# Ends a textFormat in the design directory that was not followed by
# `: Text.PlainText`, when the token at hand is anything else.
macro(end_text_format)
    if(NOT format_state STREQUAL "idle")
        report(${format_line} format_not_plain "textFormat is not followed by `: Text.PlainText`")
        set(format_state "idle")
    endif()
endmacro()

foreach(source IN LISTS sources)
    file(RELATIVE_PATH relative "${MOV_REPO}" "${source}")
    string(FIND "${relative}" "${design_dir}" design_position)
    set(in_design FALSE)
    if(design_position EQUAL 0)
        set(in_design TRUE)
    endif()

    file(READ "${source}" content)
    string(REPLACE "\r" "" content "${content}")
    string(REPLACE "\\" "${backslash}" content "${content}")
    string(REPLACE ";" "${semicolon}" content "${content}")
    string(REPLACE "[" "${open_bracket}" content "${content}")
    string(REPLACE "]" "${close_bracket}" content "${content}")
    string(REGEX MATCHALL "${token_regex}" tokens "${content}")

    set(line 1)
    # The last name and its line, while only blanks and comments follow it:
    # the type of the element a `{` opens.
    set(name "")
    set(name_line 0)
    # In the design directory, where a textFormat stands: "idle" (none
    # pending), "after_name" (expecting `:`), "after_colon" (expecting
    # Text.PlainText); format_line is the textFormat's line.
    set(format_state "idle")
    set(format_line 0)
    # On an import line: "idle" (none), "module" (expecting the module's
    # name), "controls" (a QtQuick.Controls import, expecting `as` before
    # the line ends); its module and line.
    set(import_state "idle")
    set(import_module "")
    set(import_line 0)
    # The open blocks, innermost last: each one's type (or `-` when it is
    # no text element to check), the line of its `{`, and whether it set
    # PlainText (0 or 1).
    set(block_types "")
    set(block_lines "")
    set(block_plain "")
    foreach(token IN LISTS tokens)
        string(SUBSTRING "${token}" 0 1 first)
        string(SUBSTRING "${token}" 0 2 first_two)
        # Line breaks and line comments: transparent (a name may precede its
        # `{` on the next line; so may Text.PlainText its colon).
        if(token STREQUAL "\n")
            end_import()
            math(EXPR line "${line} + 1")
        elseif(first_two STREQUAL "//")
            # Nothing to do.

            # Block comments, string and template literals: count their line
            # breaks. A literal also ends a pending name or textFormat; a
            # comment is transparent.
        elseif(first_two STREQUAL "/*" OR first STREQUAL "\"" OR first STREQUAL "'" OR first STREQUAL "`")
            string(REGEX MATCHALL "\n" breaks "${token}")
            list(LENGTH breaks break_count)
            math(EXPR line "${line} + ${break_count}")
            if(NOT first_two STREQUAL "/*")
                end_text_format()
                set(name "")
            endif()

            # Names: a markup format anywhere; the value or the start of a
            # textFormat; and the candidate type of the next `{`.
        elseif(token MATCHES "^[A-Za-z_]")
            if(import_state STREQUAL "module")
                set(import_state "idle")
                if(token MATCHES "${controls_module_regex}")
                    if(in_design)
                        report(${line} controls_import_in_design "import ${token}")
                    else()
                        set(import_state "controls")
                        set(import_module "${token}")
                        set(import_line ${line})
                    endif()
                endif()
            elseif(import_state STREQUAL "controls" AND token STREQUAL "as")
                set(import_state "idle")
            elseif(token STREQUAL "import")
                set(import_state "module")
            endif()
            if(token MATCHES "${attached_tool_tip_regex}")
                report(${line} attached_tool_tip "${token}")
            endif()
            if(token MATCHES "${markup_format_regex}")
                report(${line} markup_format "${token}")
            endif()
            if(format_state STREQUAL "after_colon" AND token STREQUAL "Text.PlainText")
                if(NOT block_lines STREQUAL "")
                    list(POP_BACK block_plain)
                    list(APPEND block_plain 1)
                endif()
                set(format_state "idle")
            else()
                end_text_format()
            endif()
            if(token MATCHES "${text_format_regex}")
                if(in_design)
                    set(format_state "after_name")
                    set(format_line ${line})
                else()
                    report(${line} text_format_set "${token}")
                endif()
            endif()
            set(name "${token}")
            set(name_line ${line})

            # Braces: a `{` opens a block, an element's when a text type
            # names it; a `}` closes one and checks the element it ends.
        elseif(token STREQUAL "{")
            end_text_format()
            set(block_type "-")
            if(name MATCHES "${raw_text_type_regex}")
                if(in_design)
                    set(block_type "${name}")
                else()
                    report(${name_line} raw_text_element "${name} {")
                endif()
            endif()
            list(APPEND block_types "${block_type}")
            list(APPEND block_lines ${line})
            list(APPEND block_plain 0)
            set(name "")
        elseif(token STREQUAL "}")
            end_text_format()
            if(block_lines STREQUAL "")
                report(${line} unbalanced "} closes no block")
            else()
                list(POP_BACK block_types block_type)
                list(POP_BACK block_lines block_line)
                list(POP_BACK block_plain plain)
                if(NOT block_type STREQUAL "-" AND NOT plain)
                    report(${block_line} not_plain_text "${block_type} { sets no textFormat: Text.PlainText")
                endif()
            endif()
            set(name "")

            # Everything else: blanks are transparent; a colon carries a
            # textFormat on; anything else ends a pending name or textFormat.
        elseif(token MATCHES "^[ \t]+$")
            # Nothing to do.
        elseif(format_state STREQUAL "after_name" AND token MATCHES "^[ \t]*:[ \t]*$")
            set(format_state "after_colon")
        else()
            end_text_format()
            set(name "")
        endif()
    endforeach()
    end_text_format()
    end_import()
    foreach(open_line IN LISTS block_lines)
        report(${open_line} unbalanced "{ is never closed")
    endforeach()
endforeach()

if(violations)
    list(REMOVE_DUPLICATES rules_seen)
    set(advice "")
    foreach(rule IN LISTS rules_seen)
        string(APPEND advice "\n  ${rule}: ${advice_${rule}}")
    endforeach()
    message(
        FATAL_ERROR
        "QML that may render markup or bypass the house controls (docs/gui-design.md §3.3, §6.4):${violations}\nWhat to do:${advice}"
    )
endif()
list(LENGTH sources count)
message(STATUS "${count} QML files under ${MOV_REPO}/${scanned_dir} show plain text only")
