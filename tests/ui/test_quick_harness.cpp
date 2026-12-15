// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The QML harness's self-test (docs/gui-design.md §8), on the probes of the
// MetOceanViewerTests module (tests/ui/qml/).

#include <QByteArray>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace std::chrono_literals;
using mov::test::QuickHarness;

namespace {

const QString test_module = QStringLiteral("MetOceanViewerTests");

const QObject& load_probe(QuickHarness& harness) {
  const auto loaded =
      harness.load(test_module, QStringLiteral("HarnessProbe"),
                   {{QStringLiteral("title"), QStringLiteral("Press me")}});
  INFO((loaded ? QString{} : loaded.error()).toStdString());
  REQUIRE(loaded.has_value());
  REQUIRE(harness.show());
  return **loaded;
}

}  // namespace

TEST_CASE("The harness loads a module's component into a window",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_probe(harness);
  CHECK(&harness.root() == &probe);
  CHECK(harness.window().width() == 320);
  CHECK(harness.window().height() == 200);
  REQUIRE(harness.find(QStringLiteral("button")) != nullptr);
  CHECK(harness.find(QStringLiteral("no such item")) == nullptr);
  CHECK(harness.warnings().isEmpty());
}

TEST_CASE("The harness clicks with events sent to the window",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_probe(harness);
  const QQuickItem* const button = harness.find(QStringLiteral("button"));
  REQUIRE(button != nullptr);
  harness.click(*button);
  CHECK(probe.property("clicks").toInt() == 1);
  // Outside the button: nothing.
  harness.click(QPointF{300.0, 190.0});
  CHECK(probe.property("clicks").toInt() == 1);
  harness.click(*button);
  CHECK(probe.property("clicks").toInt() == 2);
}

TEST_CASE("The harness's keys reach the item with active focus",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_probe(harness);
  const QQuickItem* const field = harness.find(QStringLiteral("keyField"));
  REQUIRE(field != nullptr);
  CHECK(field->hasActiveFocus());
  harness.press_key(Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
  harness.press_key(Qt::Key_Escape);
  CHECK(probe.property("keys").toInt() == 2);
  CHECK(probe.property("lastKey").toInt() == Qt::Key_Escape);
}

TEST_CASE("The harness waits only through drive_until", "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_probe(harness);
  // The probe's Timer fires from the event loop, which only drive_until
  // runs.
  CHECK(mov::test::drive_until(
      [&probe] { return probe.property("timerFired").toBool(); }, 5s));
}

TEST_CASE("The harness dumps the accessibility tree", "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(load_probe(harness));
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.startsWith(QStringLiteral("Window ")));
  // The probe's root, a plain Item, has no accessible node of its own.
  CHECK(tree.contains(QStringLiteral("\n  Button \"Press me\"\n")));
  CHECK(tree.contains(QStringLiteral("\n  EditableText \"Key field\"\n")));
}

TEST_CASE("Each harness has a fresh engine", "[ui][harness]") {
  // The probe counts its loads in a singleton, which lives per engine: a
  // shared engine would count 2 in the second round.
  for (int round = 0; round < 2; ++round) {
    QuickHarness harness;
    static_cast<void>(load_probe(harness));
    const QObject* const counter = harness.engine().singletonInstance<QObject*>(
        test_module, u"ProbeCounter");
    REQUIRE(counter != nullptr);
    CHECK(counter->property("loads").toInt() == 1);
  }
}

TEST_CASE("A harness loads one component", "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(load_probe(harness));
  const auto again = harness.load_data("import QtQuick\nItem {}\n");
  REQUIRE_FALSE(again.has_value());
  CHECK(again.error().contains(QStringLiteral("loaded already")));
}

TEST_CASE("The harness reports a component that does not load",
          "[ui][harness]") {
  SECTION("an unknown type") {
    QuickHarness harness;
    const auto loaded =
        harness.load(test_module, QStringLiteral("NoSuchComponent"));
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("NoSuchComponent")));
  }
  SECTION("a required property left unset") {
    QuickHarness harness;
    const auto loaded =
        harness.load(test_module, QStringLiteral("HarnessProbe"));
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("title")));
  }
  SECTION("a root that is not an Item or a Window") {
    QuickHarness harness;
    const auto loaded = harness.load_data("import QtQml\nQtObject {}\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("neither")));
  }
}

TEST_CASE("The harness uses a Window root as its window", "[ui][harness]") {
  QuickHarness harness;
  const auto loaded =
      harness.load_data("import QtQuick\nWindow { width: 64; height: 48 }\n");
  REQUIRE(loaded.has_value());
  CHECK(static_cast<QObject*>(&harness.window()) == *loaded);
  REQUIRE(harness.show());
  CHECK(harness.window().width() == 64);
}
