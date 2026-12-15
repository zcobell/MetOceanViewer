# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_SOURCE_DIRS=<dir>;<dir>" [-D "MOV_FORBIDDEN_QT_MODULES=Gui;Qml;..."]
#       -P CheckQtIncludes.cmake
#
# The source-level counterpart of cmake/Layering.cmake's link check.
#
# Without MOV_FORBIDDEN_QT_MODULES (a Qt-free layer) it fails if any C++
# file under the given directories includes a Qt header: class headers
# (<QString>), module and umbrella headers (<QtCore>, <QtGlobal>,
# <QtCore/qstring.h>), lower-case headers ("qglobal.h") and private ones
# (<private/qobject_p.h>). Registered as the ctest test qt_free_sources.
#
# With it (a Qt layer that may use only some modules: app, whose list is
# MOV_LAYER_app_QT_FORBIDDEN) it fails on a module-qualified include of a
# listed module: <QtGui>, <QtGui/QColor>, "QtQml/qqml.h". Module names are
# matched whole (Qml does not cover QmlIntegration). A class header such as
# <QColor> needs no rule: the module's include directory is not on the
# layer's include path, so it does not compile. Registered as the ctest test
# app_qt_includes.
#
# Either way it also fails if a directory is missing or holds no C++ files,
# so a renamed layer cannot pass vacuously.

if(MOV_FORBIDDEN_QT_MODULES)
    list(JOIN MOV_FORBIDDEN_QT_MODULES "|" modules)
    set(qt_header "Qt(${modules})(/[^>\"]*)?")
    set(rule "Qt modules forbidden here (${MOV_FORBIDDEN_QT_MODULES})")
else()
    set(qt_header "(Qt[A-Za-z0-9]*(/[^>\"]*)?|Q[A-Z][A-Za-z0-9]*|q[a-z0-9_]+\\.h|private/q[a-z0-9_]+_p\\.h)")
    set(rule "Qt headers included in Qt-free code")
endif()
set(qt_include_regex "^[ \t]*#[ \t]*include[ \t]*[<\"]${qt_header}[>\"]")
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
            list(APPEND violations "  ${source}: ${line}")
        endforeach()
    endforeach()
endforeach()

if(violations)
    list(JOIN violations "\n" report)
    message(FATAL_ERROR "${rule}:\n${report}")
endif()
list(JOIN MOV_SOURCE_DIRS ", " dirs)
if(MOV_FORBIDDEN_QT_MODULES)
    message(STATUS "No include of ${MOV_FORBIDDEN_QT_MODULES} under ${dirs}")
else()
    message(STATUS "No Qt includes under ${dirs}")
endif()
