# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# QtKeychain (frankosterfeld/qtkeychain), the library behind the app's
# SecretStore (docs/gui-design.md §4.12, docs/providers-design.md §8), built
# against the Qt in $QT_ROOT_DIR. vcpkg's own qtkeychain-qt6 port depends on
# vcpkg's qtbase, which this project does not use (Qt comes from aqtinstall).
#
# Static, release only:
#  - Static: no further shared library to ship, rpath or deploy on any
#    platform. A static QtKeychain is exported without dllimport
#    (GenerateExportHeader leaves the import macro empty for a static
#    library), so MSVC consumers need no define. vcpkg_check_linkage turns
#    the dynamic x64-windows triplet's choice to static for this port only.
#  - Release only, as maplibre-native-qt: the app links release QtKeychain in
#    every configuration (on Windows only release types are allowed,
#    cmake/MapLibre.cmake; on Linux and macOS Qt has one set of binaries).
#
# QtKeychain uses Qt's public API only, so unlike maplibre-native-qt any Qt 6
# would do; the version is still pinned (it must equal QT_VERSION in
# tools/versions.env) so that the vcpkg ABI hash, which cannot see an
# external Qt, changes with a Qt bump and a cached binary is rebuilt.
#
# Linux: QtKeychain needs libsecret-1 (>= 0.18) and its pkg-config file at
# build time (apt libsecret-1-dev; tools/dev/Dockerfile, the AppImage image,
# .github/actions/setup-qt). The library also dlopen()s libsecret-1.so.0 at
# run time and talks to KWallet over D-Bus (Qt6::DBus). No translations: the
# app never shows QtKeychain's own messages (they go to the log only).

set(mov_qt_version 6.11.3)

if(NOT DEFINED ENV{QT_ROOT_DIR})
    message(FATAL_ERROR "qtkeychain needs Qt ${mov_qt_version}: set QT_ROOT_DIR to its prefix")
endif()
file(TO_CMAKE_PATH "$ENV{QT_ROOT_DIR}" qt_root)
set(qt6_dir "${qt_root}/lib/cmake/Qt6")
file(STRINGS "${qt6_dir}/Qt6ConfigVersionImpl.cmake" qt_version_line REGEX "^set\\(PACKAGE_VERSION \"")
string(REGEX REPLACE "^set\\(PACKAGE_VERSION \"([^\"]*)\"\\)$" "\\1" qt_version "${qt_version_line}")
if(NOT qt_version STREQUAL mov_qt_version)
    message(
        FATAL_ERROR
        "QT_ROOT_DIR (${qt_root}) holds Qt '${qt_version}', but this port is pinned to Qt ${mov_qt_version}. "
        "Update mov_qt_version in ${CMAKE_CURRENT_LIST_FILE} together with QT_VERSION in tools/versions.env."
    )
endif()

vcpkg_check_linkage(ONLY_STATIC_LIBRARY)
set(VCPKG_BUILD_TYPE release)

# The 0.18.0 tag (commit e86bc3cbb50b172be61ed857803a372412b6ad85), released
# 2026-11-10. The archive's SHA-512 equals the one in vcpkg's qtkeychain-qt6
# port at the same version.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO frankosterfeld/qtkeychain
    REF "${VERSION}"
    SHA512 a6372738e857d5f352b2dfca7737789c129b2e5be9dd5636cd913f1a0bee998cdadd6df319697ac0d307182fa17fe0415825e522babb7ef17b141bf047a3c57c
    HEAD_REF main
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        "-DCMAKE_PREFIX_PATH=${qt_root}"
        # Explicit, so no other Qt on the system can win the search.
        "-DQt6_DIR=${qt6_dir}"
        -DBUILD_WITH_QT5=OFF
        -DBUILD_TRANSLATIONS=OFF
        -DBUILD_TEST_APPLICATION=OFF
        -DBUILD_QTQUICK_DEMO=OFF
        -DBUILD_TESTING=OFF
    MAYBE_UNUSED_VARIABLES
        BUILD_QTQUICK_DEMO
)

# The Qt the build resolved must be ours.
file(STRINGS "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-rel/CMakeCache.txt" used_qt6_dir REGEX "^Qt6_DIR:")
string(REGEX REPLACE "^Qt6_DIR:[A-Z]+=" "" used_qt6_dir "${used_qt6_dir}")
cmake_path(IS_PREFIX qt_root "${used_qt6_dir}" NORMALIZE qt_is_ours)
if(NOT qt_is_ours)
    message(FATAL_ERROR "qtkeychain resolved Qt6_DIR='${used_qt6_dir}', outside QT_ROOT_DIR (${qt_root})")
endif()

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME Qt6Keychain CONFIG_PATH lib/cmake/Qt6Keychain)
# Linux: libsecret is dlopen()ed, never linked (libsecret.cpp calls it
# through function pointers), and of GLib the library calls only glib and
# gobject functions (g_error_free, g_list_free_full, g_object_unref). The
# exported link interface still names secret-1 and gio-2.0 (pkg-config's
# libsecret-1 libraries): drop them, so the app never records libsecret as
# NEEDED and runs where it is missing (packaging/smoke-test.sh checks).
file(GLOB depends_files "${CURRENT_PACKAGES_DIR}/share/Qt6Keychain/Qt6KeychainLibraryDepends*.cmake")
foreach(depends_file IN LISTS depends_files)
    file(READ "${depends_file}" depends)
    # The file holds them escaped: \$<LINK_ONLY:secret-1>;
    string(REPLACE "\\\$<LINK_ONLY:secret-1>;" "" depends "${depends}")
    string(REPLACE "\\\$<LINK_ONLY:gio-2.0>;" "" depends "${depends}")
    file(WRITE "${depends_file}" "${depends}")
endforeach()
# The qmake .pri file is of no use here.
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/mkspecs")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/COPYING")
