# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Label qt: the app layer under a QCoreApplication, offscreen. The tests are
# held to app's layer rules (docs/gui-design.md §3.3, §8): the link check
# below, and the app_qt_includes scan of this directory.
mov_add_test(
    mov_app_tests
    QT
    SOURCES
        main.cpp
        test_app_services.cpp
        test_appearance.cpp
        test_clock.cpp
        test_geo_point.cpp
        test_message.cpp
        test_netcdf_queue.cpp
        test_notification_list_model.cpp
        test_secret_store.cpp
        test_settings.cpp
        test_timer.cpp
    LIBRARIES mov::app mov::test_manual_time mov::test_providers Qt6::Core
)
mov_enforce_layer(mov_app_tests app)

# The keychain thread's stop when the QCoreApplication goes
# (keychain_teardown.cpp, its own main): a process stops the thread once, so
# each case is its own run.
mov_add_test(mov_app_keychain_teardown QT SOURCES keychain_teardown.cpp LIBRARIES mov::app Qt6::Core)
mov_enforce_layer(mov_app_keychain_teardown app)
add_test(NAME mov_app_keychain_teardown_blocked COMMAND mov_app_keychain_teardown blocked)
set_tests_properties(
    mov_app_keychain_teardown_blocked
    PROPERTIES LABELS qt TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

# SecretStore over the real QtKeychain (test_keychain_backend.cpp), which
# includes QtKeychain's header for the error mapping. QtKeychain
# picks its Linux backend once per process, so each environment is its own
# run; a case skips unless its run's variable is set, so the executable run
# by hand never touches the user's keychain.
find_package(Qt6Keychain CONFIG REQUIRED)
mov_add_test(
    mov_app_keychain_tests
    QT
    SOURCES main.cpp test_keychain_backend.cpp
    LIBRARIES mov::app Qt6Keychain::Qt6Keychain Qt6::Core
)
mov_enforce_layer(mov_app_keychain_tests app)
# Catch2 exits 4 when every case skipped (macOS; the private keyring's tools
# missing).
set_tests_properties(mov_app_keychain_tests PROPERTIES SKIP_RETURN_CODE 4)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The default run: no session bus to reach (an address that does not
    # exist, no display to autolaunch one from), so QtKeychain finds no
    # Secret Service and the store falls back to its file, for real.
    set_property(
        TEST mov_app_keychain_tests
        APPEND
        PROPERTY ENVIRONMENT MOV_TEST_NO_KEYCHAIN=1 "DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/mov-test-no-bus"
    )
    set_property(
        TEST mov_app_keychain_tests
        APPEND
        PROPERTY ENVIRONMENT_MODIFICATION DISPLAY=unset: WAYLAND_DISPLAY=unset: QTKEYCHAIN_BACKEND=unset:
    )
    # The libsecret path against gnome-keyring on a private bus.
    add_test(
        NAME mov_app_keychain_private_keyring
        COMMAND
            sh "${CMAKE_CURRENT_SOURCE_DIR}/with_private_keyring.sh" "$<TARGET_FILE:mov_app_keychain_tests>" "[real]"
            --warn NoAssertions
    )
    set_tests_properties(
        mov_app_keychain_private_keyring
        PROPERTIES
            LABELS qt
            TIMEOUT 120
            SKIP_RETURN_CODE 4
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "QTKEYCHAIN_BACKEND=unset:;MOV_TEST_NO_KEYCHAIN=unset:"
    )
    # A private bus on which no Secret Service exists or can be activated.
    add_test(
        NAME mov_app_keychain_no_secret_service
        COMMAND
            sh "${CMAKE_CURRENT_SOURCE_DIR}/with_private_keyring.sh" --no-secret-service
            "$<TARGET_FILE:mov_app_keychain_tests>" "[no_secret_service]" --warn NoAssertions
    )
    set_tests_properties(
        mov_app_keychain_no_secret_service
        PROPERTIES
            LABELS qt
            TIMEOUT 120
            SKIP_RETURN_CODE 4
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "QTKEYCHAIN_BACKEND=unset:;MOV_TEST_NO_KEYCHAIN=unset:"
    )
endif()
