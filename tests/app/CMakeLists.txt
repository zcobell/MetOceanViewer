# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# Label qt: the app layer under a QCoreApplication, offscreen. Like app
# itself, the tests link Qt Core (and Concurrent) only, never Qt Gui
# (docs/gui-design.md §3.3, §8).
mov_add_test(
    mov_app_tests
    QT
    SOURCES main.cpp test_app_state.cpp test_clock.cpp test_geo_point.cpp test_timer.cpp
    LIBRARIES mov::app Qt6::Core
)
