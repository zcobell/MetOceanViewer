// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QMetaObject>
#include <QObject>
#include <catch2/catch_test_macros.hpp>
#include <string_view>

#include "mov/app/app_state.hpp"

// QML finds the type by this name in app's metatypes (QML_FOREIGN in
// src/ui/qml_types/app_types.hpp), so it is checked here.
TEST_CASE("AppState is a QObject QML can name", "[app][app_state]") {
  const mov::app::AppState state;
  CHECK(std::string_view{state.metaObject()->className()} ==
        "mov::app::AppState");
  // Composition only: no parent, so its owner (ui's composition) decides
  // when it is destroyed.
  CHECK(state.parent() == nullptr);
}
