# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_METATYPES_DIR=<dir>" -P CheckQmlEnumTypes.cmake
#
# Fails if an enum that moc recorded (Q_ENUM, Q_FLAG) in one of our
# modules' metatypes files (<dir>/**/meta_types/qt6mov_*_metatypes.json)
# has a qualified underlying type, such as std::uint8_t. qmltyperegistrar
# knows only the unqualified integer names of QtQml's builtins (quint8,
# uint8_t, uchar, int, ...): for any other it warns "std::uint8_t is used as
# enum type but cannot be found" and writes a .qmltypes entry tools such as
# qmllint and qmlls cannot resolve. The registrar has no option to make that
# warning an error, so this test is the gate. Write `enum class E : quint8`
# (app and ui headers include <QtCore/QtTypes>).
#
# Registered as the ctest test qml_enum_types over the build tree; its twin,
# qml_enum_types_rejects_violations, runs it over tests/cmake/qml_enum_types.

cmake_minimum_required(VERSION 4.4)

if(NOT MOV_METATYPES_DIR)
    message(FATAL_ERROR "MOV_METATYPES_DIR is not set")
endif()

file(GLOB_RECURSE files "${MOV_METATYPES_DIR}/qt6mov_*_metatypes.json")
list(FILTER files INCLUDE REGEX "/meta_types/qt6mov_[^/]*_metatypes\\.json$")
if(NOT files)
    message(FATAL_ERROR "No qt6mov_*_metatypes.json under ${MOV_METATYPES_DIR}: nothing checked")
endif()

set(violations "")
foreach(file IN LISTS files)
    file(READ "${file}" json)
    string(JSON n_files LENGTH "${json}")
    if(n_files EQUAL 0)
        continue()
    endif()
    math(EXPR last_file "${n_files} - 1")
    foreach(i RANGE ${last_file})
        string(JSON input ERROR_VARIABLE no_input GET "${json}" ${i} inputFile)
        string(JSON n_classes ERROR_VARIABLE no_classes LENGTH "${json}" ${i} classes)
        if(no_classes OR n_classes EQUAL 0)
            continue()
        endif()
        math(EXPR last_class "${n_classes} - 1")
        foreach(c RANGE ${last_class})
            string(JSON class GET "${json}" ${i} classes ${c} qualifiedClassName)
            string(JSON n_enums ERROR_VARIABLE no_enums LENGTH "${json}" ${i} classes ${c} enums)
            if(no_enums OR n_enums EQUAL 0)
                continue()
            endif()
            math(EXPR last_enum "${n_enums} - 1")
            foreach(e RANGE ${last_enum})
                string(
                    JSON type
                    ERROR_VARIABLE no_type
                    GET "${json}"
                    ${i}
                    classes
                    ${c}
                    enums
                    ${e}
                    type
                )
                if(no_type)
                    continue() # no explicit underlying type: int
                endif()
                if(type MATCHES "::")
                    string(
                        JSON name
                        GET "${json}"
                        ${i}
                        classes
                        ${c}
                        enums
                        ${e}
                        name
                    )
                    string(
                        JSON line
                        ERROR_VARIABLE no_line
                        GET "${json}"
                        ${i}
                        classes
                        ${c}
                        enums
                        ${e}
                        lineNumber
                    )
                    list(APPEND violations "${input}:${line}: ${class}::${name} has underlying type ${type}")
                endif()
            endforeach()
        endforeach()
    endforeach()
endforeach()

if(violations)
    list(JOIN violations "\n  " text)
    message(
        FATAL_ERROR
        "Enums qmltyperegistrar cannot resolve (use quint8 or another unqualified Qt/C integer name):\n  ${text}"
    )
endif()
