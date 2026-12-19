# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# The layer order of docs/rearchitecture-plan.md §2.1,
# docs/providers-design.md §2 and docs/gui-design.md §3, declared once, and
# the configure-time check that enforces it.
#
#   core <- io <- fetch <- providers <- view <- app <- ui
#                                       (a layer links only layers below it)
#   cli  -> providers, fetch, io, core  (never view, app or ui)
#   core, io, fetch and view never link Qt
#   view never links providers (MOV_LAYER_view_MAY_NOT_LINK): it comes
#   after providers only so that app may link it
#   app links none of the Qt modules of MOV_LAYER_app_QT_FORBIDDEN (no Gui,
#   Qml or Quick; docs/gui-design.md §3.3)
#
# mov_add_module(<layer> [SOURCES ...] [PUBLIC_LINK ...] [PRIVATE_LINK ...])
#   creates the static library mov_<layer> (alias mov::<layer>) from
#   src/<layer>, with public headers in src/<layer>/include, and registers it
#   for the check. Without SOURCES the layer is header-only: an INTERFACE
#   library, whose PUBLIC_LINK becomes its interface (PRIVATE_LINK is an
#   error); a static library needs at least one source file, and an empty
#   one would only add a symbol-less object. The layering check walks its
#   INTERFACE_LINK_LIBRARIES like any other target's. Executables (the cli, the app binary) call
#   mov_enforce_layer(<target> <layer>) themselves.
#
# mov_check_layering(), called once at the end of the top-level CMakeLists.txt,
# walks every registered target's link graph and fails the configure on a
# violation. What it inspects, per target, transitively:
#   LINK_LIBRARIES, INTERFACE_LINK_LIBRARIES, INTERFACE_LINK_LIBRARIES_DIRECT,
#   LINK_OPTIONS, INTERFACE_LINK_OPTIONS, INCLUDE_DIRECTORIES and
#   INTERFACE_INCLUDE_DIRECTORIES.
# Every name-like token in those values counts, including ones inside generator
# expressions ($<LINK_ONLY:Qt6::Core>, $<TARGET_PROPERTY:Qt6::Core,...>) and
# flags (-lQt6Core). This over-approximates on purpose: a conditional Qt link
# is still a Qt link. It cannot see link flags added through
# CMAKE_*_LINKER_FLAGS or toolchain files. The source-level counterpart is
# cmake/CheckQtIncludes.cmake: the qt_free_sources test (no Qt include in a
# Qt-free layer) and app_qt_includes (in app and its tests, module-qualified
# includes of MOV_LAYER_app_QT_ALLOWED's modules only).

# Lowest first.
set(MOV_LAYERS
    core
    io
    fetch
    providers
    view
    app
    ui
)
set(MOV_QT_FREE_LAYERS core io fetch view)
# Qt modules a Qt layer may not link, directly or through anything it links:
# MOV_LAYER_<layer>_QT_FORBIDDEN. Each name is a whole module,
# so Qml does not cover QmlIntegration; a module's private part
# (Qt6::GuiPrivate) counts as the module.
set(MOV_LAYER_app_QT_FORBIDDEN
    Gui
    Qml
    QmlIntegration
    QmlModels
    Quick
    QuickControls2
    QuickTemplates2
    Location
    Positioning
    Widgets
    Graphs
)
# The Qt modules app's sources may include by module path (<QtCore/QTimer>,
# <QtConcurrent>): an allow-list, where the link rule above is a deny-list,
# because a module's headers can be reached without linking it.
set(MOV_LAYER_app_QT_ALLOWED Core Concurrent)
# Layers below a layer in the order that it may still not link:
# MOV_LAYER_<layer>_MAY_NOT_LINK. view is Qt-free, and providers is Qt.
set(MOV_LAYER_view_MAY_NOT_LINK providers)
# Layers outside the stack, with the layers each may link.
set(MOV_SIDE_LAYERS cli)
set(MOV_LAYER_cli_MAY_LINK core io fetch providers)

# A Qt target (Qt6::Core, versionless Qt::Core), a Qt library named as a flag
# (-lQt6Core), a file (libQt6Core.so, Qt6Core.lib) or a bare name (Qt6Core),
# a framework (QtCore.framework) or a Qt include directory (.../include/QtCore).
set(_mov_qt_token_regex "^(Qt[0-9]*::|-lQt[0-9]|(lib)?Qt[0-9]+[A-Z]|Qt[A-Z][A-Za-z0-9]*($|\\.framework))")

# The same token forms, each anchored to the whole name of one Qt module:
# its targets (Qt6::Gui, Qt::Gui, Qt6::GuiPrivate), flag (-lQt6Gui), library
# files and bare names (libQt6Gui.so.6, Qt6Gui.lib, Qt6Gui), framework and
# include directory (QtGui.framework, .../include/QtGui).
function(_mov_qt_module_regex module out_var)
    set(${out_var}
        "^(Qt[0-9]*::${module}(Private)?|-lQt[0-9]+${module}|(lib)?Qt[0-9]+${module}(\\.[A-Za-z0-9.]*)?|Qt${module}(\\.framework)?)$"
        PARENT_SCOPE
    )
endfunction()

function(_mov_layer_may_link layer out_var)
    if(layer IN_LIST MOV_SIDE_LAYERS)
        set(${out_var} ${MOV_LAYER_${layer}_MAY_LINK} PARENT_SCOPE)
        return()
    endif()
    list(FIND MOV_LAYERS "${layer}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "Unknown layer '${layer}'; known: ${MOV_LAYERS} ${MOV_SIDE_LAYERS}")
    endif()
    if(index EQUAL 0)
        set(${out_var} "" PARENT_SCOPE)
    else()
        list(SUBLIST MOV_LAYERS 0 ${index} below)
        set(${out_var} ${below} PARENT_SCOPE)
    endif()
endfunction()

# A layer's targets: mov_<layer>, mov::<layer> and suffixed ones such as
# mov_ui_qml, mov_ui_qmlplugin or mov_cli_qt.
function(_mov_layer_target_regex layers out_var)
    list(JOIN layers "|" alternatives)
    set(${out_var} "^mov(_|::)(${alternatives})(_[A-Za-z0-9_]+)?$" PARENT_SCOPE)
endfunction()

# Record that <target> belongs to <layer>: it may link only the layers below
# it but those of MOV_LAYER_<layer>_MAY_NOT_LINK, no Qt if the layer is
# Qt-free, and none of the layer's forbidden Qt modules otherwise.
function(mov_enforce_layer target layer)
    _mov_layer_may_link(${layer} allowed)
    set(forbidden ${MOV_LAYERS} ${MOV_SIDE_LAYERS})
    list(REMOVE_ITEM forbidden ${layer} ${allowed})
    _mov_layer_target_regex("${forbidden}" layer_regex)
    set(patterns "${layer_regex}")
    if(MOV_LAYER_${layer}_MAY_NOT_LINK)
        _mov_layer_target_regex("${MOV_LAYER_${layer}_MAY_NOT_LINK}" excluded_regex)
        list(APPEND patterns "${excluded_regex}")
    endif()
    if(layer IN_LIST MOV_QT_FREE_LAYERS)
        list(APPEND patterns "${_mov_qt_token_regex}")
    else()
        foreach(module IN LISTS MOV_LAYER_${layer}_QT_FORBIDDEN)
            _mov_qt_module_regex(${module} module_regex)
            list(APPEND patterns "${module_regex}")
        endforeach()
        # Qt-layer policy: Qt's signals/slots/emit/foreach macros are off in
        # every Qt layer, and in whatever links one (public), so no
        # identifier of ours can collide with them (Q_SIGNALS, Q_EMIT, ...).
        get_target_property(type ${target} TYPE)
        if(type STREQUAL "INTERFACE_LIBRARY")
            target_compile_definitions(${target} INTERFACE QT_NO_KEYWORDS)
        elseif(type MATCHES "LIBRARY$")
            target_compile_definitions(${target} PUBLIC QT_NO_KEYWORDS)
        else()
            target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
        endif()
    endif()
    set_property(GLOBAL APPEND PROPERTY MOV_LAYERED_TARGETS ${target})
    set_property(GLOBAL PROPERTY MOV_LAYER_PATTERNS_${target} ${patterns})
endfunction()

function(mov_add_module layer)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;PUBLIC_LINK;PRIVATE_LINK")
    _mov_layer_may_link(${layer} unused) # validates the layer name
    set(target mov_${layer})
    if(NOT arg_SOURCES)
        if(arg_PRIVATE_LINK)
            message(FATAL_ERROR "mov_add_module(${layer}): a header-only layer has no PRIVATE_LINK")
        endif()
        add_library(${target} INTERFACE)
        add_library(mov::${layer} ALIAS ${target})
        target_include_directories(${target} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_compile_features(${target} INTERFACE cxx_std_23)
        target_link_libraries(${target} INTERFACE ${arg_PUBLIC_LINK})
        mov_enforce_layer(${target} ${layer})
        return()
    endif()
    add_library(${target} STATIC)
    add_library(mov::${layer} ALIAS ${target})
    target_sources(${target} PRIVATE ${arg_SOURCES})
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(${target} PUBLIC cxx_std_23)
    target_link_libraries(${target} PUBLIC ${arg_PUBLIC_LINK} PRIVATE ${arg_PRIVATE_LINK} mov::options mov::warnings)
    mov_enable_static_analysis(${target})
    mov_enforce_layer(${target} ${layer})
endfunction()

# Source directories of the Qt-free layers that exist in this build.
function(mov_qt_free_source_dirs out_var)
    set(dirs "")
    foreach(layer IN LISTS MOV_QT_FREE_LAYERS)
        if(TARGET mov_${layer})
            list(APPEND dirs "${PROJECT_SOURCE_DIR}/src/${layer}")
        endif()
    endforeach()
    set(${out_var} "${dirs}" PARENT_SCOPE)
endfunction()

# Name-like tokens of a target's link and include properties. The project's own
# source and build paths are stripped first so the checkout location (say,
# ~/QtProjects/...) cannot look like a Qt directory.
function(_mov_link_tokens target out_var)
    set(tokens "")
    foreach(
        property
        LINK_LIBRARIES
        INTERFACE_LINK_LIBRARIES
        INTERFACE_LINK_LIBRARIES_DIRECT
        LINK_OPTIONS
        INTERFACE_LINK_OPTIONS
        INCLUDE_DIRECTORIES
        INTERFACE_INCLUDE_DIRECTORIES
    )
        get_target_property(values ${target} ${property})
        if(NOT values)
            continue()
        endif()
        foreach(value IN LISTS values)
            string(REPLACE "${PROJECT_BINARY_DIR}" "" value "${value}")
            string(REPLACE "${PROJECT_SOURCE_DIR}" "" value "${value}")
            string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" found "${value}")
            list(APPEND tokens ${found})
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES tokens)
    set(${out_var} "${tokens}" PARENT_SCOPE)
endfunction()

# Breadth-first walk of root's link graph. Each node remembers its path from
# root so the report names the offending chain; a branch stops at its first
# forbidden token.
function(_mov_find_violations root patterns out_var)
    set(found "")
    set(queue "${root}")
    set(visited "")
    string(MAKE_C_IDENTIFIER "${root}" key)
    set(path_${key} "${root}")
    while(queue)
        list(POP_FRONT queue node)
        if(node IN_LIST visited)
            continue()
        endif()
        list(APPEND visited "${node}")
        string(MAKE_C_IDENTIFIER "${node}" node_key)
        if(NOT node STREQUAL root)
            set(hit "")
            foreach(pattern IN LISTS patterns)
                if(node MATCHES "${pattern}")
                    set(hit "${pattern}")
                    break()
                endif()
            endforeach()
            if(hit)
                string(REPLACE ";" " -> " chain "${path_${node_key}}")
                list(APPEND found "  ${chain}  (matches ${hit})")
                continue()
            endif()
        endif()
        if(NOT TARGET "${node}")
            continue()
        endif()
        get_target_property(aliased "${node}" ALIASED_TARGET)
        if(aliased)
            set(children "${aliased}")
        else()
            _mov_link_tokens("${node}" children)
        endif()
        foreach(child IN LISTS children)
            string(MAKE_C_IDENTIFIER "${child}" child_key)
            if(NOT DEFINED path_${child_key})
                set(path_${child_key} ${path_${node_key}} "${child}")
            endif()
            list(APPEND queue "${child}")
        endforeach()
    endwhile()
    set(${out_var} "${found}" PARENT_SCOPE)
endfunction()

function(mov_check_layering)
    get_property(layered GLOBAL PROPERTY MOV_LAYERED_TARGETS)
    set(violations "")
    foreach(target IN LISTS layered)
        get_property(patterns GLOBAL PROPERTY MOV_LAYER_PATTERNS_${target})
        _mov_find_violations("${target}" "${patterns}" found)
        list(APPEND violations ${found})
    endforeach()
    if(violations)
        list(JOIN violations "\n" report)
        message(FATAL_ERROR "Layering violation (see docs/rearchitecture-plan.md §2.1):\n${report}")
    endif()
endfunction()
