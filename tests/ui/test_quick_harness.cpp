// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The QML harness's self-test (docs/gui-design.md §8), on the probes of the
// MetOceanViewerTests module (tests/ui/qml/).

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <stdexcept>

#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace std::chrono_literals;
using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

const QString test_module = QStringLiteral("MetOceanViewerTests");

QObject& load_probe(QuickHarness& harness) {
  return require_loaded(
      harness.load(test_module, QStringLiteral("HarnessProbe"),
                   {{QStringLiteral("title"), QStringLiteral("Press me")}}));
}

QObject& load_and_show_probe(QuickHarness& harness) {
  QObject& probe = load_probe(harness);
  REQUIRE(harness.show());
  return probe;
}

}  // namespace

TEST_CASE("The harness loads a module's component into a window",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_and_show_probe(harness);
  CHECK(&harness.root() == &probe);
  CHECK(harness.window().width() == 320);
  CHECK(harness.window().height() == 200);
}

TEST_CASE("The harness finds items and other objects by name",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(load_probe(harness));
  CHECK(harness.find(QStringLiteral("button")) != nullptr);
  CHECK(harness.find(QStringLiteral("no such item")) == nullptr);
  // A closed popup's content is no part of the visual tree; it is found
  // among the root's QObject children.
  CHECK(harness.find(QStringLiteral("popupContent")) != nullptr);
  // A Popup is not an Item: find() does not return it, find_object() does.
  CHECK(harness.find(QStringLiteral("popup")) == nullptr);
  const QObject* const popup = harness.find_object(QStringLiteral("popup"));
  REQUIRE(popup != nullptr);
  CHECK(qobject_cast<const QQuickItem*>(popup) == nullptr);
  CHECK(harness.find_object(QStringLiteral("no such object")) == nullptr);
}

TEST_CASE("The harness clicks with events sent to the window",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_and_show_probe(harness);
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
  const QObject& probe = load_and_show_probe(harness);
  const QQuickItem* const field = harness.find(QStringLiteral("keyField"));
  REQUIRE(field != nullptr);
  CHECK(field->hasActiveFocus());
  harness.press_key(Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
  harness.press_key(Qt::Key_Escape);
  CHECK(probe.property("keys").toInt() == 2);
  CHECK(probe.property("lastKey").toInt() == Qt::Key_Escape);
}

TEST_CASE("The harness's keys reach a window Shortcut first", "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_and_show_probe(harness);
  harness.press_key(Qt::Key_K, Qt::ControlModifier);
  CHECK(probe.property("shortcuts").toInt() == 1);
  // The shortcut took the key: the focused item did not see it.
  CHECK(probe.property("keys").toInt() == 0);
}

TEST_CASE("The harness runs the event loop only in show() and drive_until",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject& probe = load_probe(harness);  // not shown: no loop yet
  const auto fired = [&probe] { return probe.property("timerFired").toBool(); };
  // The probe's 1 ms Timer fires from the event loop, so sending events
  // does not fire it.
  CHECK_FALSE(fired());
  harness.click(QPointF{1.0, 1.0});
  harness.press_key(Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
  CHECK_FALSE(fired());
  CHECK(mov::test::drive_until(fired, 5s));
}

TEST_CASE("The harness dumps the accessibility tree", "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(load_and_show_probe(harness));
  // The probe's root, a plain Item, has no accessible node of its own, so
  // its controls are the window's children.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Press me\"\n"
        "  EditableText \"Key field\" focused\n"
        "  CheckBox \"Check me\" checked\n"
        "  Button \"Disabled\" disabled\n"
        "  StaticText \"Say \\\"hi\\\"\\nthen \\\\ leave\"\n");
}

TEST_CASE("The accessibility tree leaves out what is not visible",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
Item {
    width: 200
    height: 100
    component Label: Text {
        textFormat: Text.PlainText
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }
    Label { text: "shown" }
    Label { text: "hidden"; visible: false }
    Item {
        visible: false
        Label { text: "inside hidden" }
    }
}
)")));
  REQUIRE(harness.show());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  StaticText \"shown\"\n");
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
  const auto again = harness.load_source("import QtQuick\nItem {}\n");
  REQUIRE_FALSE(again.has_value());
  CHECK(again.error().contains(QStringLiteral("loaded already")));
}

TEST_CASE("The harness needs a component before it drives one",
          "[ui][harness]") {
  QuickHarness harness;
  CHECK_THROWS_AS(harness.root(), std::logic_error);
  CHECK_THROWS_AS(harness.window(), std::logic_error);
  CHECK_THROWS_AS(harness.find(QStringLiteral("button")), std::logic_error);
  CHECK_THROWS_AS(harness.find_object(QStringLiteral("popup")),
                  std::logic_error);
  CHECK_THROWS_AS(harness.press_key(Qt::Key_A), std::logic_error);
  CHECK_THROWS_AS(harness.click(QPointF{1.0, 1.0}), std::logic_error);
  CHECK_THROWS_AS(harness.accessibility_tree(), std::logic_error);
  CHECK_THROWS_AS(harness.show(), std::logic_error);
  // A failed load leaves it without one.
  REQUIRE_FALSE(harness.load(test_module, QStringLiteral("NoSuchComponent")));
  CHECK_THROWS_AS(harness.root(), std::logic_error);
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
    const auto loaded = harness.load_source("import QtQml\nQtObject {}\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("neither")));
  }
}

TEST_CASE("The harness uses a Window root as its window", "[ui][harness]") {
  QuickHarness harness;
  const QObject* const root = &require_loaded(harness.load_source(
      "import QtQuick\nWindow { width: 64; height: 48 }\n"));
  CHECK(static_cast<const QObject*>(&harness.window()) == root);
  REQUIRE(harness.show());
  CHECK(harness.window().width() == 64);
}

TEST_CASE("The harness hands QML warnings to a test that expects them",
          "[ui][harness]") {
  QuickHarness harness;
  harness.warnings().expect_warnings();
  // A binding that fails at run time is only a warning to QML.
  static_cast<void>(require_loaded(
      harness.load_source("import QtQuick\nItem { width: undefined.size }\n")));
  const QStringList warnings = harness.warnings().take_warnings();
  REQUIRE(warnings.size() == 1);
  CHECK(warnings.front().contains(QStringLiteral("TypeError")));
  CHECK(harness.warnings().take_warnings().isEmpty());
}
