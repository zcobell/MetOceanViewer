# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_REPO=<root>" -P CheckQmlPlainText.cmake
#
# Fails unless every text element written in the application's QML shows
# plain text (docs/gui-design.md §3.3, decision S10): Qt's Text defaults to
# AutoText, which renders any markup it detects, so text from outside
# (station names, release notes, error messages) could restyle itself.
# Every .qml file under <root>/src/ui is read. Five rules, and unbalanced braces:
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
# its probes test the harness, not the application's text. Registered as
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

# What to do about each rule, printed once under the reports.
set(advice_raw_text_element "use TextLabel, NumberLabel or Icon from MetOceanViewer.Design")
set(advice_text_format_set "drop it: the design controls fix the format")
set(advice_markup_format "show plain text only")
set(advice_not_plain_text "set textFormat: Text.PlainText in the element's own block")
set(advice_format_not_plain "the only format a design control may set is Text.PlainText")
set(advice_unbalanced "match the braces (a regular expression literal with a brace: use new RegExp)")

set(violations "")
set(rules_seen "")
macro(report line rule detail)
    string(APPEND violations "\n  ${relative}:${line}: [${rule}] ${detail}")
    list(APPEND rules_seen ${rule})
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
        "QML text elements that may render markup (docs/gui-design.md §3.3):${violations}\nWhat to do:${advice}"
    )
endif()
list(LENGTH sources count)
message(STATUS "${count} QML files under ${MOV_REPO}/${scanned_dir} show plain text only")
