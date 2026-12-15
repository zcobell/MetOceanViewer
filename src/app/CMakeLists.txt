# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# mov_app: the application's state and orchestration on Qt Core
# (docs/gui-design.md §3, §4): AppState and the view-models, AppServices,
# the clock and timers. No Qt Gui, Qml or Quick, linked or included
# (MOV_LAYER_app_QT_FORBIDDEN in cmake/Layering.cmake; the app_qt_includes
# test), so app and its tests build against Qt Core and Concurrent alone.
# Its headers carry no QML macros: ui registers the types QML sees
# (src/ui/qml_types/), finding them in the metatypes extracted here.
# Built with the Qt layers (MOV_ENABLE_QT).

find_package(Qt6 REQUIRED COMPONENTS Core Concurrent)
mov_add_module(
    app
    SOURCES
        app_state.cpp
        clock.cpp
        timer.cpp
        # AUTOMOC finds a header only beside its source file or listed here:
        # every public header with Q_OBJECT or Q_GADGET.
        include/mov/app/app_state.hpp
        include/mov/app/geo_point.hpp
    PUBLIC_LINK mov::providers mov::view Qt6::Core
    PRIVATE_LINK Qt6::Concurrent
)
# The metatypes of app's Q_OBJECTs and Q_GADGETs, for the QML type registrar
# of a module that links mov_app (QML_FOREIGN; docs/gui-design.md §3.2).
qt_extract_metatypes(mov_app)
