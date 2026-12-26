# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# MapLibre Native Qt, built from a pinned commit of `main`: no release supports
# Qt 6.11 (v3.0.0 targets Qt <= 6.7; main's CI targets Qt 6.11.2).
#
# Qt is not a vcpkg dependency; it comes from $QT_ROOT_DIR (aqtinstall), like
# the rest of the project. The QMapLibre Location plugin uses Qt *private*
# API, so a build is valid only for the exact Qt it was compiled against.
# vcpkg's ABI hash cannot see an external Qt, so the Qt version is pinned
# here (it must equal QT_VERSION in tools/versions.env): bumping Qt means
# editing this file, which changes the hash and invalidates cached binaries.
# The port records the version in share/QMapLibre/mov-qt-version.cmake, and
# cmake/MapLibre.cmake checks it, so a stale cached binary fails the configure.

set(mov_qt_version 6.11.3)

# maplibre-native-qt `main` and the maplibre-native core it pins as a submodule.
set(mln_qt_ref c3485f3a9590081c7be8edbc542341e688f6663d) # 2026-09-20
# Core submodules the Qt build compiles, reads licenses from or needs at
# configure time (googletest and benchmark: core always defines its test
# targets, though they are not built). Vulkan/WebGPU, HarfBuzz/FreeType, the
# Windows vcpkg and the rest are left out. On a bump, compare with
# vendor/maplibre-native/.gitmodules.
set(mln_core_submodules
    vendor/args
    vendor/benchmark
    vendor/boost
    vendor/earcut.hpp
    vendor/eternal
    vendor/expected-lite
    vendor/filesystem
    vendor/googletest
    vendor/kdbush.hpp
    vendor/maplibre-native-base/deps/cheap-ruler-cpp
    vendor/maplibre-native-base/deps/geojson-vt-cpp
    vendor/maplibre-native-base/deps/geojson.hpp
    vendor/maplibre-native-base/deps/geometry.hpp
    vendor/maplibre-native-base/deps/jni.hpp
    vendor/maplibre-native-base/deps/pixelmatch-cpp
    vendor/maplibre-native-base/deps/shelf-pack-cpp
    vendor/maplibre-native-base/deps/variant
    vendor/maplibre-tile-spec
    vendor/metal-cpp
    vendor/PMTiles
    vendor/polylabel
    vendor/protozero
    vendor/rapidjson
    vendor/supercluster
    vendor/unique_resource
    vendor/unordered_dense
    vendor/vector-tile
    vendor/wagyu
)
# ...and those of vendor/maplibre-native/vendor/maplibre-tile-spec.
set(mln_tile_spec_submodules cpp/vendor/earcut cpp/vendor/fsst)

# The Qt version of a Qt6 package directory (<prefix>/lib/cmake/Qt6).
function(mov_qt_version_of qt6_dir out_var)
    file(STRINGS "${qt6_dir}/Qt6ConfigVersionImpl.cmake" line REGEX "^set\\(PACKAGE_VERSION \"")
    string(REGEX REPLACE "^set\\(PACKAGE_VERSION \"([^\"]*)\"\\)$" "\\1" version "${line}")
    set(${out_var} "${version}" PARENT_SCOPE)
endfunction()

if(NOT DEFINED ENV{QT_ROOT_DIR})
    message(FATAL_ERROR "maplibre-native-qt needs Qt ${mov_qt_version}: set QT_ROOT_DIR to its prefix")
endif()
file(TO_CMAKE_PATH "$ENV{QT_ROOT_DIR}" qt_root)
set(qt6_dir "${qt_root}/lib/cmake/Qt6")
mov_qt_version_of("${qt6_dir}" qt_version)
if(NOT qt_version STREQUAL mov_qt_version)
    message(
        FATAL_ERROR
        "QT_ROOT_DIR (${qt_root}) holds Qt '${qt_version}', but this port is pinned to Qt ${mov_qt_version}. "
        "Update mov_qt_version in ${CMAKE_CURRENT_LIST_FILE} together with QT_VERSION in tools/versions.env."
    )
endif()

# Qt builds shared libraries and plugins; QMapLibre follows it.
vcpkg_check_linkage(ONLY_DYNAMIC_LIBRARY)
# The app links release QMapLibre in every configuration; a debug copy would
# double a long build for nothing. (cmake/MapLibre.cmake therefore rejects
# MSVC Debug builds of the app.) With no debug set there is nothing to pair
# the release binaries with; say so rather than rely on the release-only skip.
set(VCPKG_BUILD_TYPE release)
set(VCPKG_POLICY_MISMATCHED_NUMBER_OF_BINARIES enabled)

# macOS: upstream builds QMapLibre, QMapLibreLocation and QMapLibreQuickPrivate
# as frameworks (FRAMEWORK ON), installed to lib/<Name>.framework/Versions/A/
# <Name> with the install name @rpath/<Name>.framework/Versions/A/<Name>.
# vcpkg's Mach-O fix-up (z_vcpkg_fixup_macho_rpath_in_dir, run after this
# portfile) rewrites the id of every shared library to @rpath/<file name>,
# i.e. @rpath/QMapLibre, and points the dependents at it; no rpath directory
# holds a file of that name, so dyld fails with "Library not loaded:
# @rpath/QMapLibre". CMake already installs correct ids and leaves the
# consumers' rpaths (the app's, from its link line) to resolve them, so the
# fix-up is switched off for this port.
if(VCPKG_TARGET_IS_OSX)
    set(VCPKG_FIXUP_MACHO_RPATH OFF)
endif()

# The GitHub archives omit submodules, so fetch with git: shallow, at pinned
# commits (the core commit is pinned by mln_qt_ref's tree).
vcpkg_find_acquire_program(GIT)
string(SUBSTRING "${mln_qt_ref}" 0 10 short_ref)
set(SOURCE_PATH "${CURRENT_BUILDTREES_DIR}/src/${short_ref}")
function(mov_git step)
    vcpkg_execute_required_process(
        COMMAND "${GIT}" -c core.longpaths=true -c advice.detachedHead=false ${ARGN}
        WORKING_DIRECTORY "${SOURCE_PATH}"
        LOGNAME "git-${step}-${TARGET_TRIPLET}"
    )
endfunction()
# Unformatted: one git command per line reads better than gersemi's one token
# per line.
# gersemi: off
file(REMOVE_RECURSE "${SOURCE_PATH}")
file(MAKE_DIRECTORY "${SOURCE_PATH}")
mov_git(init init --quiet)
mov_git(fetch fetch --quiet --depth 1 https://github.com/maplibre/maplibre-native-qt.git ${mln_qt_ref})
mov_git(checkout checkout --quiet FETCH_HEAD)
# --single-branch: without it a shallow submodule clone fetches every branch
# and tag at depth 1.
set(shallow --init --depth 1 --single-branch --jobs 8 --)
mov_git(core submodule update ${shallow} vendor/maplibre-native)
mov_git(core-deps -C vendor/maplibre-native submodule update ${shallow} ${mln_core_submodules})
mov_git(tile-spec-deps -C vendor/maplibre-native/vendor/maplibre-tile-spec
        submodule update ${shallow} ${mln_tile_spec_submodules})
# gersemi: on

# The bindings' own tests are not installed; skip building them. Without
# IGNORE_UNCHANGED, a bump that moves this line fails here instead of silently
# building the tests.
vcpkg_replace_string("${SOURCE_PATH}/CMakeLists.txt" "add_subdirectory(test)" "")

# A style that loads after a failed load keeps the map's style parameters
# (the app's station layers, docs/gui-design.md §5.1). The plugin queues
# its parameters and map items when a style starts loading and applies
# them once it "loaded", and it counts a failed load (offline, no cached
# style) as loaded: they are applied to an empty style and the queue is
# spent. MapLibre then retries the style, and the style that finally loads
# replaces everything, without a new "start loading". So a style finished
# after a failure gets the queue again, as a starting one does.
# tests/ui/test_map_layers.cpp: "A basemap style that loads late still
# shows the stations". Added in port-version 5 (G7d).
vcpkg_replace_string("${SOURCE_PATH}/src/location/qgeomap_p.hpp" "    bool m_styleLoaded = false;\n"
                     "    bool m_styleLoaded = false;\n    bool m_styleFailed = false;\n"
)
vcpkg_replace_string(
    "${SOURCE_PATH}/src/location/qgeomap.cpp"
    "    if (change == Map::MapChangeDidFinishLoadingStyle || change == Map::MapChangeDidFailLoadingMap) {
        d->m_styleLoaded = true;
    } else if (change == Map::MapChangeWillStartLoadingMap) {
        d->m_styleLoaded = false;
        d->m_styleChanges.clear();
"
    "    if (change == Map::MapChangeDidFailLoadingMap) {
        d->m_styleLoaded = true;
        d->m_styleFailed = true;
    } else if (change == Map::MapChangeDidFinishLoadingStyle && !d->m_styleFailed) {
        d->m_styleLoaded = true;
    } else if (change == Map::MapChangeWillStartLoadingMap || change == Map::MapChangeDidFinishLoadingStyle) {
        d->m_styleLoaded = change == Map::MapChangeDidFinishLoadingStyle;
        d->m_styleFailed = false;
        d->m_styleChanges.clear();
"
)

# QMapLibre::movClearAmbientCache (mov_ambient_cache.hpp, beside this file):
# Settings › Map's Clear empties the running map's tile cache (decision 103)
# through MapLibre's DatabaseFileSource, which QMapLibre does not export.
file(
    COPY "${CMAKE_CURRENT_LIST_DIR}/mov_ambient_cache.cpp" "${CMAKE_CURRENT_LIST_DIR}/mov_ambient_cache.hpp"
    DESTINATION "${SOURCE_PATH}/src/core"
)
vcpkg_replace_string("${SOURCE_PATH}/src/core/CMakeLists.txt" "        map.cpp map_p.hpp\n"
                     "        map.cpp map_p.hpp\n        mov_ambient_cache.cpp mov_ambient_cache.hpp\n"
)

# A map with Qt Quick's threaded render loop (the default on every desktop)
# could stop part-way through a paint transition until something else drew the
# window. The map lives on the scene graph's render thread, which delivers its
# posted events in one QCoreApplication::processEvents() per frame, then sleeps
# until the GUI thread asks for the next frame. An event posted *during* that
# pass waits for the pass after it. MapLibre's "repaint" report arrives as one
# posted event, and upstream answered it by posting a second one to the same
# thread (MapPrivate::needsRendering to Map::needsRendering), so the request
# for the next frame could be left in the queue of a thread nobody wakes.
# Forward it at once, and post it only to the GUI thread, whose event loop
# runs. Posting there keeps what upstream's queue was for: requests made while
# the map is synced or drawn still coalesce (MapPrivate::m_renderQueued), and
# none reaches QQuickItem::update() from inside updatePaintNode().
# Test: "A still map finishes its transitions" (tests/ui/test_map_layers.cpp).
vcpkg_replace_string("${SOURCE_PATH}/src/core/map.cpp"
    "connect(this, &MapPrivate::needsRendering, map, &Map::needsRendering, Qt::QueuedConnection);"
    "connect(this, &MapPrivate::needsRendering, map, &Map::needsRendering, Qt::DirectConnection);"
)
vcpkg_replace_string("${SOURCE_PATH}/src/location/qgeomap.cpp"
    "QObject::connect(mbglNode->map(), &Map::needsRendering, q, &QGeoMap::sgNodeChanged);"
    "QObject::connect(mbglNode->map(), &Map::needsRendering, q, &QGeoMap::sgNodeChanged, Qt::QueuedConnection);"
)

# OpenGL: a view that shows only the style's background (empty land at zoom 13
# and up on OpenFreeMap, whose land is the background) went blank. Qt
# Quick shares the GL context, so MapLibre marks its record of the GL state
# dirty before each frame. DrawableGL::draw asked that record for the program
# in use without asking whether it is dirty: when the frame's one program was
# also the last frame's, it was not set again, and the background was drawn
# with the program Qt Quick had left, which left the map transparent.
# Assigning always is right and costs nothing: gl::State sets the program only
# when it is dirty or another.
# Test: "The main window renders its map with MapLibre"
# (tests/ui/test_main_window.cpp). Added in port-version 6.
vcpkg_replace_string(
    "${SOURCE_PATH}/vendor/maplibre-native/src/mbgl/gl/drawable_gl.cpp"
    "        if (shaderGL.getGLProgramID() != context.program.getCurrentValue()) {
            context.program = shaderGL.getGLProgramID();
        }
"
    "        context.program = shaderGL.getGLProgramID();
"
)

# OpenGL: every frame of the map leaked the QSGTexture it was shown with, and
# that one's QRhiTexture: about half a kilobyte. The node makes a new one of
# MapLibre's GL texture for each frame and told Qt that it does not own it, to
# keep Qt from deleting the GL texture. Qt never would: a QSGTexture made by
# fromNative wraps the texture and does not own it ("deleting the returned
# QSGTexture [...] will not destroy the underlying" one, says its
# documentation). MapLibre deletes the GL texture itself, at the next frame.
# Owned, the wrapper goes when the next frame's takes its place, or with the
# node, both between two frames; no other code of the plugin keeps it. The
# Metal node has always owned its wrappers.
# Test: the map's gui tests under LeakSanitizer (the asan-qt preset). Added in
# port-version 7.
vcpkg_replace_string("${SOURCE_PATH}/src/quick/texture_node_opengl.cpp"
    "setOwnsTexture(false); // Don't delete MapLibre's texture!"
    "setOwnsTexture(true); // The wrapper, not MapLibre's texture."
)

if(VCPKG_TARGET_IS_OSX)
    # Qt Quick renders through Metal on macOS; OpenGL is deprecated there.
    set(renderer -DMLN_WITH_METAL=ON)
elseif(VCPKG_TARGET_IS_LINUX)
    # Link GL through libGL.so.1, not GLVND's libOpenGL.so.0 (CMake's default):
    # every Linux system with OpenGL has libGL.so.1, while libOpenGL.so.0
    # (libopengl0) is missing from many, and the AppImage cannot bundle
    # either (they belong to the system's driver stack). docs/packaging.md.
    set(renderer -DMLN_WITH_OPENGL=ON -DOpenGL_GL_PREFERENCE=LEGACY)
else()
    set(renderer -DMLN_WITH_OPENGL=ON)
endif()

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${renderer}
        "-DCMAKE_PREFIX_PATH=${qt_root}"
        # Explicit, so no other Qt on the system can win the search.
        "-DQt6_DIR=${qt6_dir}"
        "-DQT_DIR=${qt6_dir}"
        -DQT_VERSION_MAJOR=6
        -DMLN_QT_WITH_LOCATION=ON
        -DMLN_QT_WITH_QUICK_PLUGIN=OFF
        -DMLN_QT_WITH_WIDGETS=OFF
        # Bundled ICU (Linux only): no system ICU to match at run time, as in
        # upstream's Linux release builds.
        -DMLN_QT_WITH_INTERNAL_ICU=ON
        # Third-party warnings must not fail our build on a newer compiler.
        -DMLN_WITH_WERROR=OFF
        # With RTTI: core's default (-fno-rtti) reaches the Qt plugins too, so
        # their QObject classes (MapLibre.Location's Style, a QQuickItem) had
        # no type info. UBSan's vptr check then rejects every member call on
        # one from our code (asan-ubsan qt), and dynamic_cast or typeid on
        # one is undefined. Qt itself is built with RTTI.
        -DMLN_WITH_RTTI=ON
    MAYBE_UNUSED_VARIABLES
        MLN_QT_WITH_INTERNAL_ICU
        OpenGL_GL_PREFERENCE
        QT_DIR
)

# Record the Qt the build actually resolved, not the one asked for.
file(STRINGS "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-rel/CMakeCache.txt" used_qt6_dir REGEX "^Qt6_DIR:")
string(REGEX REPLACE "^Qt6_DIR:[A-Z]+=" "" used_qt6_dir "${used_qt6_dir}")
cmake_path(IS_PREFIX qt_root "${used_qt6_dir}" NORMALIZE qt_is_ours)
if(NOT qt_is_ours)
    message(FATAL_ERROR "MapLibre Native Qt resolved Qt6_DIR='${used_qt6_dir}', outside QT_ROOT_DIR (${qt_root})")
endif()
mov_qt_version_of("${used_qt6_dir}" used_qt_version)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME QMapLibre CONFIG_PATH lib/cmake/QMapLibre)
# Beside the library's other public headers, which it includes by plain name
# ("export_core.hpp"): include/QMapLibre, or on macOS the framework's Headers
# (consumers reach it as <QMapLibre/mov_ambient_cache.hpp> through -iframework).
if(VCPKG_TARGET_IS_OSX)
    set(mov_header_dir "${CURRENT_PACKAGES_DIR}/lib/QMapLibre.framework/Versions/A/Headers")
else()
    set(mov_header_dir "${CURRENT_PACKAGES_DIR}/include/QMapLibre")
endif()
if(NOT EXISTS "${mov_header_dir}/export_core.hpp")
    message(FATAL_ERROR "QMapLibre's public headers are not in ${mov_header_dir}")
endif()
file(INSTALL "${SOURCE_PATH}/src/core/mov_ambient_cache.hpp" DESTINATION "${mov_header_dir}")

file(
    WRITE "${CURRENT_PACKAGES_DIR}/share/QMapLibre/mov-qt-version.cmake"
    "# Written by the maplibre-native-qt overlay port; read by cmake/MapLibre.cmake.\n"
    "set(MOV_MAPLIBRE_QT_VERSION ${used_qt_version})\n"
)

# Notices for everything compiled into the binaries: the bindings' licenses,
# the core's own and its aggregated vendor notices (LICENSES.core.md: Boost,
# RapidJSON, earcut, FSST, FastPFOR, ...), and the vendored code that list
# leaves out (ICU, nunicode, MapLibre Tile).
set(core "${SOURCE_PATH}/vendor/maplibre-native")
file(GLOB binding_licenses "${SOURCE_PATH}/LICENSES/*.txt")
vcpkg_install_copyright(
    FILE_LIST
        ${binding_licenses}
        "${core}/LICENSE.md"
        "${core}/LICENSES.core.md"
        "${core}/vendor/icu/LICENSE"
        "${core}/vendor/nunicode/LICENSE"
        "${core}/vendor/maplibre-tile-spec/LICENSE-MIT"
        "${core}/vendor/maplibre-tile-spec/LICENSE-APACHE"
)
