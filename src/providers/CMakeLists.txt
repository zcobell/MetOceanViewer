# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_providers: the Qt edge of the fetches (docs/providers-design.md §6):
# the network, the transport, the jobs that drive fetch's machine, the
# providers, station catalogs, the update check and describe(), and the
# SerialQueue. QFuture and QString are in its interface, and Qt Concurrent
# (run_guarded and the jobs' pool tasks are templates in its headers); Qt
# Network stays private.
# Built with the Qt layers (MOV_ENABLE_QT).

mov_network_files(network_files network/@.cpp)
mov_add_module(
    providers
    SOURCES
        api_key.cpp
        catalog.cpp
        data_providers.cpp
        describe.cpp
        forward_clock.cpp
        network.cpp
        qnam_transport.cpp
        serial_queue.cpp
        update_check.cpp
        url.cpp
        user_agent.cpp
        ${network_files}
    PUBLIC_LINK mov::fetch Qt6::Core Qt6::Concurrent
    PRIVATE_LINK Qt6::Network
)
# The station catalog snapshots (docs/providers-design.md §7): one per
# network, gzipped, compiled in as :/mov/stations/<network>.json.gz, made by
# tools/update_station_snapshot.sh. Each one there is is taken; a test wants one
# of every network that is built.
file(GLOB station_snapshots CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/data/stations/*.json.gz")
qt_add_resources(
    mov_providers
    "mov_station_snapshots"
    PREFIX "/mov/stations"
    BASE "${PROJECT_SOURCE_DIR}/data/stations"
    FILES ${station_snapshots}
)
