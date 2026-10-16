# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Label qt: the providers and the test driver, offscreen. No test here
# reaches the internet: the providers run over a FakeTransport replaying
# recorded exchanges (tests/fixtures/providers/cassettes/), and the real
# transport talks to a local server on loopback (docs/providers-design.md
# §10.2, §10.3).
find_package(Qt6 REQUIRED COMPONENTS Network Concurrent)
mov_add_test(
    mov_providers_tests
    QT
    SOURCES
        main.cpp
        cassette.cpp
        fake_transport.cpp
        local_http_server.cpp
        test_user_agent.cpp
        test_qt_drive.cpp
        test_api_key.cpp
        test_describe.cpp
        test_url.cpp
        test_providers.cpp
        test_network.cpp
        test_job_tasks.cpp
        test_catalog_store.cpp
        test_qnam_transport.cpp
        bench_finish.cpp
    LIBRARIES mov::providers Qt6::Core Qt6::Network Qt6::Concurrent
)
