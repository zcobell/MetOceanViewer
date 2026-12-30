# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# mov_set_version(<release> <pre-release>)
#
# The version the application shows and the packages are named by.
# <release> is project(VERSION), always numbers; <pre-release> is
# MOV_PRERELEASE: empty, or alpha.<n>, beta.<n> or rc.<n> with n from 1
# and of at most 9 digits, as mov::core::parse_version reads it. Sets, for the caller:
#
#   MOV_VERSION             "5.0.0", or "5.0.0-beta.1"
#   MOV_WINDOWS_FILEFLAGS   FILEFLAGS of the VERSIONINFO, which mark a
#                           pre-release (its binary version is numbers only)
function(mov_set_version release pre_release)
    if(pre_release STREQUAL "")
        set(MOV_VERSION "${release}" PARENT_SCOPE)
        set(MOV_WINDOWS_FILEFLAGS "0x0L" PARENT_SCOPE)
        return()
    endif()
    set(number "")
    if(pre_release MATCHES "^(alpha|beta|rc)\\.([1-9][0-9]*)$")
        set(number "${CMAKE_MATCH_2}")
    endif()
    string(LENGTH "${number}" digits)
    if(digits EQUAL 0 OR digits GREATER 9)
        message(
            FATAL_ERROR
            "MOV_PRERELEASE is '${pre_release}', not alpha.<n>, beta.<n> or rc.<n> with n from 1, of at most 9 digits"
        )
    endif()
    set(MOV_VERSION "${release}-${pre_release}" PARENT_SCOPE)
    set(MOV_WINDOWS_FILEFLAGS "VS_FF_PRERELEASE" PARENT_SCOPE)
endfunction()
