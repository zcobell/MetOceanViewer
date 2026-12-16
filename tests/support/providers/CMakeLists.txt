# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# The transport the Qt tests replace QnamTransport with, its cassettes and the
# helpers built on them (docs/providers-design.md §10.2). Headers:
# mov/test/providers/.
find_package(Qt6 REQUIRED COMPONENTS Core)
find_package(Catch2 3 CONFIG REQUIRED)
add_library(mov_test_providers STATIC fake_transport.cpp cassette.cpp)
add_library(mov::test_providers ALIAS mov_test_providers)
target_include_directories(mov_test_providers PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(
    mov_test_providers
    PUBLIC mov::providers mov::test_support Qt6::Core Catch2::Catch2
    PRIVATE mov::options mov::warnings
)
mov_enable_static_analysis(mov_test_providers)
