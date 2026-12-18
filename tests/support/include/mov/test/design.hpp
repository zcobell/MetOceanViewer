// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The design system (MetOceanViewer.Design, docs/gui-design.md §6) in a
// QuickHarness: one of its controls loaded, and the engine's Tokens
// singleton.

#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include "mov/test/quick_harness.hpp"

namespace mov::test {

/// The design system's QML module.
inline const QString design_module = QStringLiteral("MetOceanViewer.Design");

/// Loads the design control `type` into `harness` (load(), once per
/// harness), or the test case stops with the component's errors.
inline QObject& load_design(QuickHarness& harness, const QString& type,
                            const QVariantMap& properties = {}) {
  return require_loaded(harness.load(design_module, type, properties));
}

/// Loads an empty Item that imports the design module, for a test of the
/// tokens alone.
inline void load_design_module(QuickHarness& harness) {
  static_cast<void>(require_loaded(harness.load_source(
      "import QtQuick\nimport MetOceanViewer.Design\nItem {}\n")));
}

/// The Tokens singleton of `harness`'s engine, once a component that
/// imports the design module has loaded.
inline QObject& design_tokens(QuickHarness& harness) {
  auto* const tokens =
      harness.engine().singletonInstance<QObject*>(design_module, "Tokens");
  REQUIRE(tokens != nullptr);
  return *tokens;
}

}  // namespace mov::test
