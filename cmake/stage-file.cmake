# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -DSRC=<file> -DDST=<file> -DTAG=<name> -P stage-file.cmake
#
# Copies SRC to DST unless DST already has the same content
# (mov_stage_projection_data, cmake/Packaging.cmake). Several targets may
# stage the same DST while they link in parallel: each copies to a file of
# its own (DST.<TAG>.part) and renames it into place, so a reader never sees
# a half-written file and two writers never share one. Leaving an unchanged
# file alone also keeps a running program's open handle from failing the
# build on Windows.

foreach(var SRC DST TAG)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "stage-file.cmake: -D${var}=... is required")
    endif()
endforeach()
if(EXISTS "${DST}")
    file(SHA256 "${SRC}" src_hash)
    file(SHA256 "${DST}" dst_hash)
    if(src_hash STREQUAL dst_hash)
        return()
    endif()
endif()
get_filename_component(dir "${DST}" DIRECTORY)
file(MAKE_DIRECTORY "${dir}")
file(COPY_FILE "${SRC}" "${DST}.${TAG}.part")
file(RENAME "${DST}.${TAG}.part" "${DST}")
