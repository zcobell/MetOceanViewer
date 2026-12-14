# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_cli_qt: the Qt edge of metocean-data (docs/providers-design.md §9.2):
# fetch and stations run on the QCoreApplication's event loop through the
# providers, the interrupt wakes the loop, and --record-cassette records.
# A library of the cli layer, built with the Qt layers (MOV_ENABLE_QT);
# metocean-data links it and then runs every command on the loop.

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent)
add_library(mov_cli_qt STATIC)
add_library(mov::cli_qt ALIAS mov_cli_qt)
target_sources(
    mov_cli_qt
    PRIVATE fetch_session.cpp interrupt_wake.cpp recording_transport.cpp runner.cpp session.cpp stations_session.cpp
)
target_include_directories(mov_cli_qt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mov_cli_qt PUBLIC cxx_std_23)
target_link_libraries(
    mov_cli_qt
    PUBLIC mov::cli mov::providers Qt6::Core
    PRIVATE Qt6::Concurrent mov::options mov::warnings
)
mov_enable_static_analysis(mov_cli_qt)
mov_enforce_layer(mov_cli_qt cli)

target_link_libraries(metocean-data PRIVATE mov::cli_qt)
target_compile_definitions(
    metocean-data
    PRIVATE
        MOV_CLI_NETWORK=1
        MOV_APP_NAME="${MOV_APP_NAME}"
        MOV_APP_DOMAIN="zcobell.github.io"
        MOV_APP_PROJ_DATA_DIR="${MOV_APP_PROJ_DATA_DIR}"
)
