# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# mov_set_version(<release> <pre-release> <for a tag>)
#
# The version the application shows and the packages are named by.
# <release> is project(VERSION), always numbers. <pre-release> is
# MOV_PRERELEASE, what the build is of it:
#
#   dev, or empty        a development build, which no tag names: 5.0.0-dev
#   dev+<commit>         the same, of a known commit (7 hexadecimal digits)
#   alpha.<n>, beta.<n>, rc.<n>
#                        a pre-release, n from 1 and of at most 9 digits
#   none                 the release itself: 5.0.0
#
# as mov::core::parse_running_version reads them. <for a tag> is
# MOV_RELEASE_BUILD, true in the workflow's builds of a tag, which must not be
# development builds. Sets, for the caller:
#
#   MOV_VERSION             "5.0.0", "5.0.0-beta.1", "5.0.0-dev+abc1234"
#   MOV_WINDOWS_FILEFLAGS   FILEFLAGS of the VERSIONINFO, which mark every
#                           build but a release (its binary version is numbers
#                           only)
function(mov_set_version release pre_release for_tag)
    if(pre_release STREQUAL "none")
        set(MOV_VERSION "${release}" PARENT_SCOPE)
        set(MOV_WINDOWS_FILEFLAGS "0x0L" PARENT_SCOPE)
        return()
    endif()
    if(pre_release STREQUAL "")
        set(pre_release dev)
    endif()
    set(hex "[0-9a-f]")
    if(pre_release MATCHES "^dev(\\+${hex}${hex}${hex}${hex}${hex}${hex}${hex})?$")
        if(for_tag)
            message(
                FATAL_ERROR
                "MOV_PRERELEASE is '${pre_release}' in the build of a tag: a release needs 'none', or its pre-release"
            )
        endif()
    else()
        set(number "")
        if(pre_release MATCHES "^(alpha|beta|rc)\\.([1-9][0-9]*)$")
            set(number "${CMAKE_MATCH_2}")
        endif()
        string(LENGTH "${number}" digits)
        if(digits EQUAL 0 OR digits GREATER 9)
            message(
                FATAL_ERROR
                "MOV_PRERELEASE is '${pre_release}', not none, dev, dev+<commit>, or alpha.<n>, beta.<n> or rc.<n> "
                "with n from 1, of at most 9 digits"
            )
        endif()
    endif()
    set(MOV_VERSION "${release}-${pre_release}" PARENT_SCOPE)
    set(MOV_WINDOWS_FILEFLAGS "VS_FF_PRERELEASE" PARENT_SCOPE)
endfunction()
