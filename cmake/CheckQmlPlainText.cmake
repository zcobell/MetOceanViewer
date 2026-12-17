# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_REPO=<root>" -P CheckQmlPlainText.cmake
#
# Fails unless every text the application's QML shows is plain text
# (docs/gui-design.md §3.3, decision S10): Qt's Text defaults to AutoText,
# which renders any markup it detects, so text from outside (station names,
# release notes, error messages) could restyle itself. Every .qml file under
# <root>/src/ui is read; three rules:
#
#   not_house_text  Outside src/ui/qml/design/, an element whose type is
#                   exactly Text, Label, TextEdit or TextArea. The design
#                   system's TextLabel, NumberLabel and Icon are used
#                   instead. A qualified type (T.Label) is not matched.
#   markup_format   Anywhere, Text.RichText, Text.StyledText,
#                   Text.MarkdownText or Text.AutoText.
#   not_plain_text  Inside src/ui/qml/design/, a Text, Label, TextEdit or
#                   TextArea element, qualified or not (T.Label), whose own
#                   block does not set `textFormat: Text.PlainText` (a
#                   setting in a nested element does not count).
#
# The files are tokenized, not matched line by line: comments and string
# literals are skipped, an element is a type name followed by `{`, and
# braces are matched, so "its own block" is exact. A brace that does not
# match is reported (unbalanced). The test QML (tests/ui/qml) is not read:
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

set(text_types "(Text|Label|TextEdit|TextArea)")
set(house_text_regex "^${text_types}$")
set(design_text_regex "^([A-Za-z_][A-Za-z0-9_]*\\.)?${text_types}$")
set(markup_format_regex "^Text\\.(RichText|StyledText|MarkdownText|AutoText)$")

set(violations "")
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
    # `textFormat` (1), then `:` (2); `Text.PlainText` next marks the
    # innermost block plain.
    set(format_state 0)
    # The open blocks, innermost last: each one's type (or `-` when it is
    # no text element to check), the line of its `{`, and whether it set
    # PlainText (0 or 1).
    set(block_types "")
    set(block_lines "")
    set(block_plain "")
    foreach(token IN LISTS tokens)
        string(SUBSTRING "${token}" 0 1 first)
        string(SUBSTRING "${token}" 0 2 first_two)
        if(token STREQUAL "\n")
            math(EXPR line "${line} + 1")
        elseif(first_two STREQUAL "//")
            # A comment: transparent.
        elseif(first_two STREQUAL "/*" OR first STREQUAL "\"" OR first STREQUAL "'" OR first STREQUAL "`")
            string(REGEX MATCHALL "\n" breaks "${token}")
            list(LENGTH breaks break_count)
            math(EXPR line "${line} + ${break_count}")
            if(NOT first_two STREQUAL "/*")
                set(name "")
                set(format_state 0)
            endif()
        elseif(token MATCHES "^[A-Za-z_]")
            if(token MATCHES "${markup_format_regex}")
                string(APPEND violations "\n  ${relative}:${line}: [markup_format] ${token}")
            endif()
            if(token STREQUAL "textFormat")
                set(format_state 1)
            elseif(format_state EQUAL 2 AND token STREQUAL "Text.PlainText" AND NOT block_lines STREQUAL "")
                list(POP_BACK block_plain)
                list(APPEND block_plain 1)
                set(format_state 0)
            else()
                set(format_state 0)
            endif()
            set(name "${token}")
            set(name_line ${line})
        elseif(token STREQUAL "{")
            set(block_type "-")
            if(NOT in_design AND name MATCHES "${house_text_regex}")
                string(APPEND violations "\n  ${relative}:${name_line}: [not_house_text] ${name} {")
            elseif(in_design AND name MATCHES "${design_text_regex}")
                set(block_type "${name}")
            endif()
            list(APPEND block_types "${block_type}")
            list(APPEND block_lines ${line})
            list(APPEND block_plain 0)
            set(name "")
            set(format_state 0)
        elseif(token STREQUAL "}")
            if(block_lines STREQUAL "")
                string(APPEND violations "\n  ${relative}:${line}: [unbalanced] } closes no block")
            else()
                list(POP_BACK block_types block_type)
                list(POP_BACK block_lines block_line)
                list(POP_BACK block_plain plain)
                if(NOT block_type STREQUAL "-" AND NOT plain)
                    string(
                        APPEND violations
                        "\n  ${relative}:${block_line}: [not_plain_text] ${block_type} { sets no textFormat: Text.PlainText"
                    )
                endif()
            endif()
            set(name "")
            set(format_state 0)
        elseif(token MATCHES "^[ \t]+$")
            # Blanks: transparent.
        elseif(format_state EQUAL 1 AND token MATCHES "^[ \t]*:[ \t]*$")
            set(format_state 2)
        else()
            set(name "")
            set(format_state 0)
        endif()
    endforeach()
    foreach(open_line IN LISTS block_lines)
        string(APPEND violations "\n  ${relative}:${open_line}: [unbalanced] { is never closed")
    endforeach()
endforeach()

if(violations)
    message(
        FATAL_ERROR
        "QML text that is not plain (docs/gui-design.md §3.3), use TextLabel, NumberLabel or Icon from MetOceanViewer.Design:${violations}"
    )
endif()
list(LENGTH sources count)
message(STATUS "${count} QML files under ${MOV_REPO}/${scanned_dir} show plain text only")
