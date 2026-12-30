# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DMOV_REPO=... -DWORK_DIR=... -P run.cmake
#
# cmake/Version.cmake must join a pre-release to the version, call a build that
# is told nothing a development build, never a release's, refuse what is
# neither, and leave numbers alone where a file takes only numbers: Info.plist's
# keys and the binary fields of the Windows VERSIONINFO and manifest. The
# package presets must take what they build from the environment, where the
# release workflow puts it, and every other build must be a development build.

include("${MOV_REPO}/cmake/Version.cmake")

set(failures "")

# expect(<file> <text>): the configured file has the text.
function(expect file text)
    file(READ "${WORK_DIR}/${file}" content)
    string(FIND "${content}" "${text}" position)
    if(position EQUAL -1)
        list(APPEND failures "${file}, ${MOV_VERSION}: no `${text}`")
        set(failures "${failures}" PARENT_SCOPE)
    endif()
endfunction()

set(PROJECT_VERSION 5.0.0)
set(PROJECT_VERSION_MAJOR 5)
set(PROJECT_VERSION_MINOR 0)
set(PROJECT_VERSION_PATCH 0)

foreach(
    case
    "none;5.0.0;0x0L"
    "beta.1;5.0.0-beta.1;VS_FF_PRERELEASE"
    "dev;5.0.0-dev;VS_FF_PRERELEASE"
    ";5.0.0-dev;VS_FF_PRERELEASE"
    "dev+0a1b2c3;5.0.0-dev+0a1b2c3;VS_FF_PRERELEASE"
)
    # The first element may be empty: keep it.
    list(GET case 0 pre_release)
    list(GET case 1 version)
    list(GET case 2 file_flags)
    mov_set_version("${PROJECT_VERSION}" "${pre_release}" "")
    if(NOT MOV_VERSION STREQUAL version)
        list(APPEND failures "pre-release '${pre_release}': ${MOV_VERSION}, not ${version}")
    endif()

    configure_file("${MOV_REPO}/cmake/version.hpp.in" "${WORK_DIR}/version.hpp" @ONLY)
    configure_file("${MOV_REPO}/packaging/macos/Info.plist.in" "${WORK_DIR}/Info.plist" @ONLY)
    configure_file("${MOV_REPO}/packaging/windows/metoceanviewer.rc.in" "${WORK_DIR}/app.rc" @ONLY)
    configure_file("${MOV_REPO}/packaging/windows/metoceanviewer.manifest.in" "${WORK_DIR}/app.manifest" @ONLY)
    expect(version.hpp "version = \"${version}\"")
    expect(Info.plist "<key>CFBundleShortVersionString</key>\n  <string>5.0.0</string>")
    expect(Info.plist "<key>CFBundleVersion</key>\n  <string>5.0.0</string>")
    expect(app.rc "\nFILEVERSION 5,0,0,0\n")
    expect(app.rc "\nPRODUCTVERSION 5,0,0,0\n")
    expect(app.rc "\nFILEFLAGS ${file_flags}\n")
    expect(app.rc "\"FileVersion\", \"${version}\"")
    expect(app.rc "\"ProductVersion\", \"${version}\"")
    expect(app.manifest "version=\"5.0.0.0\"")
endforeach()

# refuses(<out> <pre-release> <for a tag>): whether that stops the configure, and
# for that variable's sake. mov_set_version ends the script that calls it, so
# each runs in a cmake of its own.
function(refuses out pre_release for_tag)
    file(
        WRITE "${WORK_DIR}/refused.cmake"
        "include(\"${MOV_REPO}/cmake/Version.cmake\")\nmov_set_version(5.0.0 \"${pre_release}\" \"${for_tag}\")\n"
    )
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -P "${WORK_DIR}/refused.cmake"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output
    )
    if(NOT result EQUAL 0 AND output MATCHES "MOV_PRERELEASE")
        set(${out} ON PARENT_SCOPE)
    else()
        set(${out} OFF PARENT_SCOPE)
    endif()
endfunction()

foreach(
    refused
    beta
    beta.0
    beta.01
    beta.1.2
    beta.1234567890
    Beta.1
    -beta.1
    dev.1
    dev+
    dev+0a1b2c
    dev+0a1b2c3d
    dev+0A1B2C3
    beta.1+0a1b2c3
    None
    "beta.1 "
    1
)
    refuses(is_refused "${refused}" "")
    if(NOT is_refused)
        list(APPEND failures "accepted, or refused for another reason: '${refused}'")
    endif()
endforeach()

# The build of a tag is never a development build, not even one that was told
# nothing. `false` is what the workflow says of every other build.
foreach(
    case
    "dev;true;ON"
    ";true;ON"
    "dev+0a1b2c3;true;ON"
    "none;true;OFF"
    "beta.1;true;OFF"
    "dev+0a1b2c3;false;OFF"
)
    list(GET case 0 pre_release)
    list(GET case 1 for_tag)
    list(GET case 2 expected)
    refuses(is_refused "${pre_release}" "${for_tag}")
    if(NOT is_refused STREQUAL expected)
        list(APPEND failures "'${pre_release}', for a tag: ${for_tag}: refused is ${is_refused}, not ${expected}")
    endif()
endforeach()

# presets: "<name> <its MOV_PRERELEASE> <its MOV_RELEASE_BUILD>" of each
# configure preset that sets one.
file(READ "${MOV_REPO}/CMakePresets.json" json)
string(JSON count LENGTH "${json}" configurePresets)
math(EXPR last "${count} - 1")
set(presets "")
foreach(index RANGE ${last})
    string(JSON name GET "${json}" configurePresets ${index} name)
    string(JSON value ERROR_VARIABLE none GET "${json}" configurePresets ${index} cacheVariables MOV_PRERELEASE)
    if(NOT none)
        string(
            JSON for_tag
            ERROR_VARIABLE none
            GET "${json}"
            configurePresets
            ${index}
            cacheVariables
            MOV_RELEASE_BUILD
        )
        if(none)
            set(for_tag "-")
        endif()
        list(APPEND presets "${name} ${value} ${for_tag}")
    endif()
endforeach()
set(expected
    "base dev -"
    "package-linux \$env{MOV_PRERELEASE} \$env{MOV_RELEASE_BUILD}"
    "package-macos \$env{MOV_PRERELEASE} \$env{MOV_RELEASE_BUILD}"
    "package-windows \$env{MOV_PRERELEASE} \$env{MOV_RELEASE_BUILD}"
)
if(NOT presets STREQUAL expected)
    list(APPEND failures "MOV_PRERELEASE in CMakePresets.json: '${presets}', not '${expected}'")
endif()

if(failures)
    list(JOIN failures "\n" report)
    message(FATAL_ERROR "${report}")
endif()
