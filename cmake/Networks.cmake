# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2027 Zach Cobell

# The networks of plain gauges, by token. Each has files of its own in every
# layer, named after it, and no list names them one by one: two networks that
# are built side by side then change no file in common.
set(MOV_GAUGE_NETWORKS
    kartverket
    pegelonline
    uk_ea
    eccc
    jma_tides
    ioos
    geonet
    qld_rivers
    qld_tides
    vic_rivers
    sa_water
)

# mov_network_files(<out> <pattern>...)
#
# The files of the current source directory that a network has: each pattern
# with every token in place of its `@`, where there is such a file. One that is
# added later is found at the next build.
function(mov_network_files out)
    set(files)
    foreach(network IN LISTS MOV_GAUGE_NETWORKS)
        foreach(pattern IN LISTS ARGN)
            string(REPLACE "@" "${network}" name "${pattern}")
            file(
                GLOB found
                CONFIGURE_DEPENDS
                RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
                "${CMAKE_CURRENT_SOURCE_DIR}/${name}"
            )
            list(APPEND files ${found})
        endforeach()
    endforeach()
    set(${out} "${files}" PARENT_SCOPE)
endfunction()
