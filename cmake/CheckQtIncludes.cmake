# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_SOURCE_DIRS=<dir>;<dir>" [-D "MOV_ALLOWED_QT_MODULES=Core;Concurrent"]
#       -P CheckQtIncludes.cmake
#
# The source-level counterpart of cmake/Layering.cmake's link check.
#
# Without MOV_ALLOWED_QT_MODULES (a Qt-free layer) it fails if any C++ file
# under the given directories includes a Qt header: class headers
# (<QString>), module and umbrella headers (<QtCore>, <QtGlobal>,
# <QtCore/qstring.h>), lower-case headers ("qglobal.h") and private ones
# (<private/qobject_p.h>). Registered as the ctest test qt_free_sources.
#
# With it (a Qt layer limited to some modules: app, whose list is
# MOV_LAYER_app_QT_ALLOWED) it fails on every module-qualified include
# (<QtX>, <QtX/...>, "QtX/...") whose module X is not in the list. The
# module is the whole first path component, so QtCoreXyz is not QtCore, and
# Qt's own top-level names that look like modules (<QtGlobal>) count as
# modules too: include them as <QtCore/QtGlobal>. A class header such as
# <QColor> is not checked: the module's include directory is not on the
# layer's include path unless the layer links the module, which the link
# check rejects. Registered as the ctest test app_qt_includes.
#
# Either way it also fails if a directory is missing or holds no C++ files,
# so a renamed layer cannot pass vacuously.

set(include_prefix "^[ \t]*#[ \t]*include[ \t]*[<\"]")
if(MOV_ALLOWED_QT_MODULES)
    set(qt_include_regex "${include_prefix}Qt[A-Za-z0-9]*(/|[>\"])")
    set(rule "Qt modules not allowed here (allowed: ${MOV_ALLOWED_QT_MODULES})")
    set(allowed "")
    foreach(module IN LISTS MOV_ALLOWED_QT_MODULES)
        list(APPEND allowed "Qt${module}")
    endforeach()
else()
    set(qt_include_regex
        "${include_prefix}(Qt[A-Za-z0-9]*(/[^>\"]*)?|Q[A-Z][A-Za-z0-9]*|q[a-z0-9_]+\\.h|private/q[a-z0-9_]+_p\\.h)[>\"]"
    )
    set(rule "Qt headers included in Qt-free code")
endif()
set(extensions
    cpp
    cc
    cxx
    c++
    hpp
    hh
    hxx
    h
    ipp
    inl
    tpp
    ixx
    cppm
)

if(NOT MOV_SOURCE_DIRS)
    message(FATAL_ERROR "MOV_SOURCE_DIRS is empty")
endif()

set(violations "")
foreach(dir IN LISTS MOV_SOURCE_DIRS)
    if(NOT IS_DIRECTORY "${dir}")
        message(FATAL_ERROR "Source directory ${dir} does not exist")
    endif()
    set(globs "")
    foreach(extension IN LISTS extensions)
        list(APPEND globs "${dir}/*.${extension}")
    endforeach()
    file(GLOB_RECURSE sources ${globs})
    if(NOT sources)
        message(FATAL_ERROR "No C++ files under ${dir}")
    endif()
    foreach(source IN LISTS sources)
        file(STRINGS "${source}" lines REGEX "${qt_include_regex}")
        foreach(line IN LISTS lines)
            if(MOV_ALLOWED_QT_MODULES)
                string(REGEX MATCH "${include_prefix}(Qt[A-Za-z0-9]*)" unused "${line}")
                if(CMAKE_MATCH_1 IN_LIST allowed)
                    continue()
                endif()
            endif()
            list(APPEND violations "  ${source}: ${line}")
        endforeach()
    endforeach()
endforeach()

if(violations)
    list(JOIN violations "\n" report)
    message(FATAL_ERROR "${rule}:\n${report}")
endif()
list(JOIN MOV_SOURCE_DIRS ", " dirs)
if(MOV_ALLOWED_QT_MODULES)
    message(STATUS "Only Qt modules ${MOV_ALLOWED_QT_MODULES} included under ${dirs}")
else()
    message(STATUS "No Qt includes under ${dirs}")
endif()
