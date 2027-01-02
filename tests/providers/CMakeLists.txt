# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Label qt: the providers and the test driver, offscreen. No test of this
# label reaches the internet: the providers run over a FakeTransport
# replaying recorded exchanges (tests/fixtures/providers/cassettes/;
# mov::test_providers, tests/support/providers/), and the
# real transport talks to a local server on loopback (docs/providers-design.md
# §10.2, §10.3).
find_package(Qt6 REQUIRED COMPONENTS Network Concurrent)
mov_add_test(
    mov_providers_tests
    QT
    SOURCES
        main.cpp
        local_http_server.cpp
        test_forward_clock.cpp
        test_user_agent.cpp
        test_qt_drive.cpp
        test_api_key.cpp
        test_url.cpp
        test_providers.cpp
        test_gauge_provider.cpp
        test_built_gauges.cpp
        test_network.cpp
        test_job_tasks.cpp
        test_catalog_store.cpp
        test_chain.cpp
        test_progress.cpp
        test_serial_queue.cpp
        test_qnam_transport.cpp
        bench_finish.cpp
    LIBRARIES mov::providers mov::test_providers Qt6::Core Qt6::Network Qt6::Concurrent
)
# 88 s with ASan and UBSan and two other tests beside it.
set_tests_properties(mov_providers_tests PROPERTIES TIMEOUT 300)

# The hidden [stress] cases (test_chain.cpp: both chain shapes the app keeps,
# reselected at random points; docs/gui-design.md §8), as their own test, so
# they can be repeated alone:
#   ctest --preset dev-qt -R '^mov_providers_stress$' --repeat until-fail:200
add_test(NAME mov_providers_stress COMMAND mov_providers_tests "[stress]" --warn NoAssertions)
set_tests_properties(
    mov_providers_stress
    PROPERTIES LABELS qt TIMEOUT 120 ENVIRONMENT QT_QPA_PLATFORM=offscreen
)
if(WIN32)
    set_property(
        TEST mov_providers_stress
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

# Label live (§10.5; skipped unless MOV_LIVE_API=1): the shapes of the live
# APIs as io reads them, and one fetch per provider through the real
# transport. Run by build directory:
#   MOV_LIVE_API=1 ctest --test-dir build/<preset> -L live
mov_network_files(live_gauge_tests live_@.cpp)
mov_add_test(
    mov_providers_live_tests
    LIVE
    QT
    SOURCES main.cpp live_client.cpp test_live_wire.cpp test_live_providers.cpp ${live_gauge_tests}
    LIBRARIES mov::providers mov::test_providers Qt6::Core Qt6::Network Qt6::Concurrent
)
# One executable, ten cases. A bad night: each of five wire checks may
# spend two 30 s inactivity timeouts and the 5 s pause per request (the USGS
# chain four requests), each of four provider fetches its 150 s deadline;
# about 21 minutes in all. A ctest timeout reads as a failure, so 30.
set_tests_properties(mov_providers_live_tests PROPERTIES TIMEOUT 1800)
