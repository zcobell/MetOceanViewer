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
        test_catalog_refresher.cpp
        test_catalog_startup.cpp
        test_clock.cpp
        test_geo_point.cpp
        test_map_camera.cpp
        test_message.cpp
        test_netcdf_queue.cpp
        test_notification_list_model.cpp
        test_refresh_toasts.cpp
        test_selection.cpp
        test_settings.cpp
        test_station_layers.cpp
        test_timer.cpp
    LIBRARIES mov::app mov::test_manual_time mov::test_providers Qt6::Core
)
mov_enforce_layer(mov_app_tests app)
