# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov::test_support: helpers shared by every test executable.

set(MOV_TEST_FIXTURES_DIR "${PROJECT_SOURCE_DIR}/tests/fixtures")
configure_file(fixtures_dir.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/mov/test/fixtures_dir.hpp" @ONLY)

add_library(mov_test_support INTERFACE)
add_library(mov::test_support ALIAS mov_test_support)
target_include_directories(
    mov_test_support
    INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_compile_features(mov_test_support INTERFACE cxx_std_23)

# mov::test_providers (Qt builds): the FakeTransport, the cassettes and the
# providers' test helpers (docs/providers-design.md §10.2), shared by every
# Qt test that drives the providers (tests/providers, tests/cli, the app's).
if(MOV_ENABLE_QT)
    add_subdirectory(providers)
endif()

# mov::test_manual_time: mov::test::ManualTime (mov/test/manual_time.hpp),
# the Clock and TimerSource of the app layer's tests. It builds on app's
# interfaces, so it is held to app's layer rules.
if(MOV_ENABLE_QT)
    add_library(mov_test_manual_time STATIC manual_time.cpp)
    add_library(mov::test_manual_time ALIAS mov_test_manual_time)
    target_link_libraries(mov_test_manual_time PUBLIC mov::app mov::test_support PRIVATE mov::options mov::warnings)
    mov_enable_static_analysis(mov_test_manual_time)
    mov_enforce_layer(mov_test_manual_time app)
endif()
