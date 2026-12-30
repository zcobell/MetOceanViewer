# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DCPACK_CONFIG=<CPackConfig.cmake> -DVERSION=<MOV_VERSION> -P package.cmake
#
# CPack must name the packages of this build by its whole version, a beta's
# too, and give it to the installer.

include("${CPACK_CONFIG}")
if(NOT CPACK_PACKAGE_VERSION STREQUAL VERSION)
    message(FATAL_ERROR "CPACK_PACKAGE_VERSION is '${CPACK_PACKAGE_VERSION}', not '${VERSION}'")
endif()
string(REGEX REPLACE "([.+])" "\\\\\\1" version "${VERSION}")
if(NOT CPACK_PACKAGE_FILE_NAME MATCHES "^MetOceanViewer-${version}-(linux|macos|windows)-[a-z0-9_]+$")
    message(FATAL_ERROR "the packages are named '${CPACK_PACKAGE_FILE_NAME}', which is not of version ${VERSION}")
endif()
