# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_providers: the Qt edge of the fetches (docs/providers-design.md §6):
# the network, the transport, the jobs that drive fetch's machine, the
# providers, station catalogs, the update check and describe(), and the
# SerialQueue. QFuture and QString are in its interface, and Qt Concurrent
# (run_guarded and the jobs' pool tasks are templates in its headers); Qt
# Network stays private.
# Built with the Qt layers (MOV_ENABLE_QT).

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
    PUBLIC_LINK mov::fetch Qt6::Core Qt6::Concurrent
    PRIVATE_LINK Qt6::Network
)
# The station catalog snapshots (docs/providers-design.md §7): one per
# provider, gzipped (decision 44), compiled in as
# :/mov/stations/<provider>.json.gz, made by tools/update_station_snapshot.sh
# (docs/providers-design.md §7.1).
qt_add_resources(
    mov_providers
    "mov_station_snapshots"
    PREFIX "/mov/stations"
    BASE "${PROJECT_SOURCE_DIR}/data/stations"
    FILES
        "${PROJECT_SOURCE_DIR}/data/stations/noaa_coops.json.gz"
        "${PROJECT_SOURCE_DIR}/data/stations/usgs.json.gz"
        "${PROJECT_SOURCE_DIR}/data/stations/ndbc.json.gz"
)
