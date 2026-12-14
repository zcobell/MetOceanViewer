# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Runs metocean-data once and checks what it left behind (tests/cli):
#   -DCLI=<binary> [-DEMULATOR=<runner;args>] (CMAKE_CROSSCOMPILING_EMULATOR: Wine)
#   -DARGS=<arguments, separated by |>
#   -DEXPECT_CODE=<exit code>
#   -DEXPECT_STDOUT_FILE=<golden file>    standard output, byte for byte
#   -DEXPECT_STDOUT_REGEX=<regex>
#   -DEXPECT_STDERR_REGEX=<regex>
#   -DEXPECT_STDERR_EMPTY=ON
#   -DOUTPUT_FILE=<path> -DEXPECT_OUTPUT_FILE=<golden>
#                                        a file the run writes, byte for byte
#                                        (removed before the run)
#   -DRELOCATE_DIR=<dir> -DPROJ_DATA_DIR=<relative dir>
#                                        runs a hard link (or a copy) of the
#                                        binary in <dir>, whose parent is made
#                                        afresh, with an
#                                        empty <dir>/<relative dir>/proj.db:
#                                        a package whose proj.db is broken
#                                        (removed after the run: the link
#                                        would keep an old binary alive)

string(REPLACE "|" ";" args "${ARGS}")
string(REPLACE "|" ";" EMULATOR "${EMULATOR}")
if(DEFINED OUTPUT_FILE)
    file(REMOVE "${OUTPUT_FILE}")
endif()

if(DEFINED RELOCATE_DIR)
    # The parent too: <relative dir> leads out of <dir> (../share/..., ../Resources/...).
    get_filename_component(parent "${RELOCATE_DIR}" DIRECTORY)
    file(REMOVE_RECURSE "${parent}")
    file(MAKE_DIRECTORY "${RELOCATE_DIR}/${PROJ_DATA_DIR}")
    file(TOUCH "${RELOCATE_DIR}/${PROJ_DATA_DIR}/proj.db")
    get_filename_component(name "${CLI}" NAME)
    # A hard link, not a symbolic one: the program must find itself in <dir>.
    file(CREATE_LINK "${CLI}" "${RELOCATE_DIR}/${name}" COPY_ON_ERROR)
    set(CLI "${RELOCATE_DIR}/${name}")
endif()

execute_process(COMMAND ${EMULATOR} "${CLI}" ${args} RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(DEFINED RELOCATE_DIR)
    file(REMOVE_RECURSE "${parent}")
endif()

set(failures "")
if(NOT code STREQUAL "${EXPECT_CODE}")
    string(APPEND failures "exit code ${code}, expected ${EXPECT_CODE}\n")
endif()
if(DEFINED EXPECT_STDOUT_FILE)
    file(READ "${EXPECT_STDOUT_FILE}" golden)
    if(NOT out STREQUAL golden)
        string(APPEND failures "standard output differs from ${EXPECT_STDOUT_FILE}\n")
    endif()
endif()
if(DEFINED EXPECT_STDOUT_REGEX AND NOT out MATCHES "${EXPECT_STDOUT_REGEX}")
    string(APPEND failures "standard output does not match '${EXPECT_STDOUT_REGEX}'\n")
endif()
if(DEFINED EXPECT_STDERR_REGEX AND NOT err MATCHES "${EXPECT_STDERR_REGEX}")
    string(APPEND failures "standard error does not match '${EXPECT_STDERR_REGEX}'\n")
endif()
if(EXPECT_STDERR_EMPTY AND NOT err STREQUAL "")
    string(APPEND failures "standard error is not empty\n")
endif()
if(DEFINED OUTPUT_FILE)
    if(NOT EXISTS "${OUTPUT_FILE}")
        string(APPEND failures "${OUTPUT_FILE} was not written\n")
    else()
        file(READ "${OUTPUT_FILE}" written)
        file(READ "${EXPECT_OUTPUT_FILE}" golden)
        if(NOT written STREQUAL golden)
            string(APPEND failures "${OUTPUT_FILE} differs from ${EXPECT_OUTPUT_FILE}\n")
        endif()
        file(REMOVE "${OUTPUT_FILE}")
    endif()
endif()

if(failures)
    message(
        FATAL_ERROR
        "metocean-data ${args}\n${failures}--- standard output ---\n${out}\n--- standard error ---\n${err}"
    )
endif()
