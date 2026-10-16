# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# metocean-data (docs/providers-design.md §9, docs/cli.md):
#   mov_cli        the command line as typed Commands (to_command), the
#                  commands that need no network (convert, hwm-stats), the
#                  rendering of every error and warning, the run's outcome
#                  and exit code, the terminal (interrupts, standard streams)
#   metocean-data  main(): the terminal and the clock handed to run()
# Qt-free and built in every preset; the network commands (fetch, stations,
# P9b) join it with the Qt layers.

mov_add_module(
    cli
    SOURCES
        command.cpp
        convert_command.cpp
        describe.cpp
        help.cpp
        hwm_stats_command.cpp
        run.cpp
        terminal.cpp
        to_command.cpp
    PUBLIC_LINK mov::io
)

add_executable(metocean-data main.cpp)
target_link_libraries(metocean-data PRIVATE mov::cli mov::options mov::warnings)
mov_enable_static_analysis(metocean-data)
mov_enforce_layer(metocean-data cli)
# UTF-8 as the active code page, so argv and paths are UTF-8, and long paths
# (as the application and the tests have). MSVC's linker merges it; the
# clang-cl cross-check (lld-link) leaves it out.
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_sources(metocean-data PRIVATE windows/metocean-data.manifest)
endif()
