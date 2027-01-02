# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# 4.4: the only CMake version CI and the dev image exercise (tools/versions.env).
cmake_minimum_required(VERSION 4.4)

# The vcpkg toolchain installs the manifest during the first project() call,
# so the features must be chosen before it. The Qt layers need the map and
# the keychain (vcpkg.json feature "gui": MapLibre Native Qt, QtKeychain).
if(MOV_ENABLE_QT)
    list(APPEND VCPKG_MANIFEST_FEATURES gui)
endif()

# vcpkg need not say after each install how to use every package. Here, not in
# the presets: a build that configures again by itself does not read those.
if(NOT "--no-print-usage" IN_LIST VCPKG_INSTALL_OPTIONS)
    list(APPEND VCPKG_INSTALL_OPTIONS --no-print-usage)
endif()

# The single source of truth for the version's numbers: cmake/version.hpp.in,
# Info.plist, the Windows VERSIONINFO and manifest, and the CPack metadata are
# generated from it (cmake/Packaging.cmake, packaging/).
project(
    MetOceanViewer
    VERSION 5.0.0
    DESCRIPTION "Viewer for hydrodynamic model output and observed met-ocean data"
    HOMEPAGE_URL "https://github.com/zcobell/MetOceanViewer"
    LANGUAGES CXX
)

# MOV_VERSION is project(VERSION) and what this build is of it: a development
# build, unless told otherwise. The package presets take both variables from the
# environment, where package.yml puts what the tag says (tools/release.py).
include(cmake/Version.cmake)
set(MOV_PRERELEASE
    dev
    CACHE STRING
    "What to build of the version: dev or dev+<commit>, alpha.<n>, beta.<n>, rc.<n>, or none for the release"
)
set(MOV_RELEASE_BUILD OFF CACHE STRING "Refuse to configure a development build (the workflow's builds of a tag)")
mov_set_version("${PROJECT_VERSION}" "${MOV_PRERELEASE}" "${MOV_RELEASE_BUILD}")

include(cmake/PreventInSourceBuilds.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# C++20 modules are not used; skip the dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(NOT DEFINED BUILD_TESTING)
    set(BUILD_TESTING ${PROJECT_IS_TOP_LEVEL} CACHE BOOL "Build the testing tree")
endif()
include(CTest)

include(cmake/ProjectOptions.cmake)
mov_declare_options()
mov_create_option_targets()

include(cmake/Layering.cmake)
include(cmake/Networks.cmake)

# Qt and the map, for src/providers, src/ui and their tests; the layering
# check keeps them out of core, io and fetch. The exact Qt is QT_VERSION in tools/versions.env; this is
# the oldest the build accepts.
set(MOV_QT_MINIMUM_VERSION 6.11)
if(MOV_ENABLE_QT)
    # Qt Gui's link interface carries OpenGL; on Linux link it as libGL.so.1,
    # which every system with OpenGL has, not GLVND's libOpenGL.so.0, which
    # many lack (the MapLibre port does the same; docs/packaging.md).
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(OpenGL_GL_PREFERENCE LEGACY)
    endif()
    # On macOS it is the system's framework. vcpkg's toolchain looks for
    # frameworks last, so where XQuartz is installed FindOpenGL took its
    # /usr/X11R6/lib/libGL.dylib, and CMake warned for every target. A
    # variable that is set is neither searched for again nor read from an older
    # build tree's cache.
    if(APPLE)
        block()
            set(CMAKE_FIND_FRAMEWORK ONLY)
            find_library(MOV_OPENGL_FRAMEWORK OpenGL REQUIRED)
            mark_as_advanced(MOV_OPENGL_FRAMEWORK)
        endblock()
        set(OPENGL_gl_LIBRARY "${MOV_OPENGL_FRAMEWORK}")
        set(OPENGL_glu_LIBRARY "${MOV_OPENGL_FRAMEWORK}")
    endif()
    # Known, and meant: <rhi/qrhi.h>, for the renderer's name, comes with
    # Qt6::GuiPrivate, which ties the build to the Qt it was built with. The
    # packages carry that Qt.
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    find_package(
        Qt6
        ${MOV_QT_MINIMUM_VERSION}
        REQUIRED
        COMPONENTS
            Core
            Concurrent
            Gui
            Network
            Sql
            Qml
            QmlModels
            Quick
            QuickControls2
            QuickEffects
            QuickTemplates2
            Location
            Positioning
    )
    qt_standard_project_setup(REQUIRES ${MOV_QT_MINIMUM_VERSION})
    include(cmake/MapLibre.cmake)
    include(cmake/Packaging.cmake)
    if(WIN32)
        # The application's VERSIONINFO and icon (packaging/windows/).
        enable_language(RC)
    endif()
endif()

add_subdirectory(src)
# Developer tools built with the project, never installed: the chart
# benchmark (GH1). Its Qt-free part is built always, so its tests run in
# every preset; the program with MOV_BUILD_CHART_BENCH: every Qt preset but the
# packages'.
add_subdirectory(tools/bench/chart_bench)

# The packages of the application (CPack), after src/ has declared its
# install rules.
if(MOV_ENABLE_QT)
    add_subdirectory(packaging)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
    if(MOV_ENABLE_COVERAGE)
        mov_add_coverage_target()
    endif()
endif()

# Runs last, once every target and its link interface exist.
mov_check_layering()
