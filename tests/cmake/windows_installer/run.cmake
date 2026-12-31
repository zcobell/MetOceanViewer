# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DMOV_REPO=... -DWORK_DIR=... -DCPACK=<cpack> [-DISCC=<Inno Setup's compiler>] -P run.cmake
#
# The Inno Setup script that CPack writes from packaging/windows/installer.cmake
# must install for the user alone: without administrator rights, without a way
# to ask for them, and into the user's own places. It must know a running
# program by the mutex both programs hold, and offer no task that does nothing.
# CPack writes the script on any system; what compiles it here is a stand-in,
# or with ISCC the real compiler (a wrapper that runs it under Wine will do).

set(tree "${WORK_DIR}/tree")
file(REMOVE_RECURSE "${WORK_DIR}")
file(WRITE "${tree}/bin/metoceanviewer.exe" "")
file(WRITE "${tree}/bin/metocean-data.exe" "")
file(WRITE "${tree}/bin/msvcp140.dll" "")

set(stand_in OFF)
if(NOT ISCC)
    set(stand_in ON)
    # CPack asks for the version first, then has the script compiled.
    set(ISCC "${WORK_DIR}/iscc.sh")
    file(WRITE "${ISCC}" "#!/bin/sh\necho 'Inno Setup 6 (a stand-in)'\n")
    file(CHMOD "${ISCC}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

# What packaging/CMakeLists.txt and include(CPack) would write, for one tree.
file(
    WRITE "${WORK_DIR}/CPackConfig.cmake"
    "
set(MOV_APP_NAME MetOceanViewer)
set(MOV_APP_ID io.github.zcobell.metoceanviewer)
set(MOV_PACKAGING_DIR \"${MOV_REPO}/packaging\")
include(\"${MOV_REPO}/packaging/windows/installer.cmake\")
set(CPACK_INNOSETUP_EXECUTABLE \"${ISCC}\")
set(CPACK_INSTALLED_DIRECTORIES \"${tree}\" /)
set(CPACK_PACKAGE_DESCRIPTION none)
set(CPACK_PACKAGE_DIRECTORY \"${WORK_DIR}/packages\")
set(CPACK_PACKAGE_FILE_NAME MetOceanViewer-5.0.0-dev+abc1234-windows-x64)
set(CPACK_PACKAGE_INSTALL_DIRECTORY MetOceanViewer)
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY MetOceanViewer)
set(CPACK_PACKAGE_NAME MetOceanViewer)
set(CPACK_PACKAGE_VENDOR \"Zach Cobell\")
set(CPACK_PACKAGE_VERSION 5.0.0-dev+abc1234)
set(CPACK_TOPLEVEL_TAG windows-x64)
"
)
execute_process(
    COMMAND "${CPACK}" --config "${WORK_DIR}/CPackConfig.cmake"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)
if(output MATCHES "Could not create CPack generator: INNOSETUP")
    message(STATUS "skipped: this CPack has INNOSETUP on Windows only")
    return()
endif()
file(GLOB_RECURSE script "${WORK_DIR}/packages/*/ISScript.iss")
if(NOT script)
    message(FATAL_ERROR "cpack (${result}) wrote no ISScript.iss:\n${output}")
endif()
# The stand-in makes no installer, which CPack may complain of.
if(NOT stand_in AND NOT result EQUAL 0)
    message(FATAL_ERROR "cpack failed (${result}):\n${output}")
endif()
file(READ "${script}" generated)
string(REPLACE "\r" "" generated "${generated}")
file(READ "${MOV_REPO}/packaging/windows/installer.iss" ours)

set(failures "")

file(READ "${MOV_REPO}/packaging/windows/running_mutex.cpp" source)
if(NOT source MATCHES "CreateMutexW\\([^\"]*L\"([^\"]+)\"\\)")
    list(APPEND failures "running_mutex.cpp makes no mutex")
endif()
set(mutex "${CMAKE_MATCH_1}")

# One line of [Setup] each, the whole line.
foreach(
    line
    "PrivilegesRequired=lowest"
    "DefaultDirName={userpf}\\MetOceanViewer"
    "AppId=io.github.zcobell.metoceanviewer"
    "AppMutex=${mutex}"
    "AppVersion=5.0.0-dev+abc1234"
    "DisableDirPage=yes"
    "OutputBaseFilename=MetOceanViewer-5.0.0-dev+abc1234-windows-x64"
)
    string(FIND "${generated}" "\n${line}\n" position)
    if(position EQUAL -1)
        list(APPEND failures "not in the script: ${line}")
    endif()
endforeach()

# The Start menu entry. {group} is the user's own in an install without
# administrator rights.
if(NOT generated MATCHES "Name: \"{group}\\\\MetOceanViewer\"")
    list(APPEND failures "no Start menu entry in {group}")
endif()

# Each task the user is offered must do something: an entry that has it.
# Without semicolons, which would split the lines in CMake's lists.
string(REPLACE ";" "," generated_lines "${generated}")
string(REPLACE ";" "," our_lines "${ours}")
string(REGEX MATCHALL "\nName: \"[a-z]+\", [^\n]*GroupDescription:" tasks "${generated_lines}")
if(NOT tasks)
    list(APPEND failures "no task in the script")
endif()
foreach(task IN LISTS tasks)
    string(REGEX REPLACE "^\nName: \"([a-z]+)\".*$" "\\1" task "${task}")
    if(NOT generated_lines MATCHES ", Tasks: ${task}[,\n]")
        list(APPEND failures "the task ${task} does nothing")
    endif()
endforeach()

# What an upgrade deletes must be of an earlier install of ours.
string(REGEX MATCHALL "\nType: [^\n]+" deletions "${our_lines}")
foreach(deletion IN LISTS deletions)
    if(NOT deletion MATCHES ", Check: ReplacesOurInstall$")
        list(APPEND failures "deletes in any directory:${deletion}")
    endif()
endforeach()
if(NOT deletions)
    list(APPEND failures "an upgrade deletes nothing")
endif()

# MetOceanViewer 4 may be the default program of its sessions: only "Open with"
# is ours.
if(our_lines MATCHES "Subkey: \"Software\\\\Classes\\\\\\.mvs\", ValueType: string")
    list(APPEND failures "installer.iss: sets the default program of .mvs")
endif()
if(NOT our_lines MATCHES "\\.mvs\\\\OpenWithProgids\", ValueType: string, ValueName: \"MetOceanViewer.LegacySession\"")
    list(APPEND failures "installer.iss: does not offer the application for .mvs")
endif()

# In [Code] a semicolon starts no comment, and one before the next section
# stops the compiler. The stand-in for ISCC would not notice.
if(our_lines MATCHES "\n\\[Code\\].*\n,")
    list(APPEND failures "installer.iss: a comment with a semicolon after [Code], which must be the last section")
endif()

# The user's own desktop, in an install without administrator rights.
string(REPLACE "{autodesktop}" "" generated "${generated}")
# No way to install for all users, and nothing in the machine's places.
foreach(
    pattern
    "PrivilegesRequiredOverridesAllowed"
    "{(common|auto)[a-z]*}"
    "{(pf|cf|win|sys)[0-9]*}"
    "Root: *(HKLM|HKCR|HKU|HKA)"
    "ChangesEnvironment"
)
    foreach(file generated ours)
        if("${${file}}" MATCHES "${pattern}")
            list(APPEND failures "${file}: '${CMAKE_MATCH_0}' is not the user's alone")
        endif()
    endforeach()
endforeach()

if(failures)
    list(JOIN failures "\n" report)
    message(FATAL_ERROR "${report}\n\n${generated}")
endif()
