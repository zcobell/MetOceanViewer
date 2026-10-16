# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_providers: the Qt edge of the fetches (docs/providers-design.md §6):
# the network, the transport, the jobs that drive fetch's machine, the
# providers, station catalogs, the update check and describe(). QFuture and
# QString are in its interface; Qt Network and Qt Concurrent stay private.
# Built with the Qt layers (MOV_ENABLE_QT).

mov_add_module(
    providers
    SOURCES
        api_key.cpp
        catalog.cpp
        data_providers.cpp
        describe.cpp
        network.cpp
        qnam_transport.cpp
        update_check.cpp
        url.cpp
        user_agent.cpp
    PUBLIC_LINK mov::fetch Qt6::Core
    PRIVATE_LINK Qt6::Network Qt6::Concurrent
)
# fetch's headers name members `slots` (a unit's exchanges), which Qt's
# keyword macros would rewrite: the Qt layers spell Q_SIGNALS, Q_SLOTS and
# Q_EMIT instead.
target_compile_definitions(mov_providers PUBLIC QT_NO_KEYWORDS)

# The station catalog snapshots (docs/providers-design.md §7): one per
# provider, compiled in as :/mov/stations/<provider>.json. P10 commits the
# real ones (tools/update_station_snapshot.sh); until then each is an empty
# catalog, older than any refresh.
qt_add_resources(
    mov_providers
    "mov_station_snapshots"
    PREFIX "/mov/stations"
    BASE "${PROJECT_SOURCE_DIR}/data/stations"
    FILES
        "${PROJECT_SOURCE_DIR}/data/stations/noaa_coops.json"
        "${PROJECT_SOURCE_DIR}/data/stations/usgs.json"
        "${PROJECT_SOURCE_DIR}/data/stations/ndbc.json"
)
