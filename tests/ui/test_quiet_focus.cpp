// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The focus given for a reason (src/ui/qml/design/QuietFocus.qml): what the
// reason says of the ring, of a control and of an item that draws its own, and
// also when Qt had given the focus there already.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <Qt>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_buttons_and_an_item = R"(
  function give(target: Item, reason: int) { QuietFocus.give(target, reason); }
  function isRinged(target: Item): bool { return QuietFocus.isRinged(target); }

  Button { objectName: "first"; text: "First" }
  Button { objectName: "second"; y: 40; text: "Second" }
  Item { objectName: "plain"; y: 80; width: 40; height: 40; activeFocusOnTab: true }
)";

struct Given {
  QuickHarness harness;
  QObject* root = load_controls(harness, two_buttons_and_an_item);

  [[nodiscard]] QQuickItem& item(const char* name) const {
    return *item_named(harness, name);
  }
  void give(QQuickItem* target, Qt::FocusReason reason) const {
    REQUIRE(QMetaObject::invokeMethod(root, "give", Q_ARG(QQuickItem*, target),
                                      Q_ARG(int, static_cast<int>(reason))));
  }
  [[nodiscard]] bool ringed(const char* name) const {
    bool ringed = false;
    REQUIRE(QMetaObject::invokeMethod(root, "isRinged",
                                      Q_RETURN_ARG(bool, ringed),
                                      Q_ARG(QQuickItem*, &item(name))));
    return ringed;
  }
};

}  // namespace

TEST_CASE("the reason of a focus that is given says whether a ring shows",
          "[ui][controls][quiet_focus]") {
  const Given given;
  for (const char* const name : {"first", "plain"}) {
    INFO(name);
    QQuickItem& target = given.item(name);
    given.give(&target, Qt::OtherFocusReason);
    CHECK(target.hasActiveFocus());
    CHECK_FALSE(given.ringed(name));
    given.give(&given.item("second"), Qt::OtherFocusReason);
    CHECK_FALSE(given.ringed(name));
    given.give(&target, Qt::TabFocusReason);
    CHECK(target.hasActiveFocus());
    CHECK(given.ringed(name));
    given.give(&given.item("second"), Qt::OtherFocusReason);
  }
}

TEST_CASE("a focus that is there already takes the reason it is given",
          "[ui][controls][quiet_focus]") {
  const Given given;
  QQuickItem& first = given.item("first");
  QQuickItem& second = given.item("second");
  // Qt passes it on when the item that has it is disabled, for a reason of its
  // own.
  given.give(&first, Qt::OtherFocusReason);
  second.forceActiveFocus(Qt::OtherFocusReason);
  REQUIRE(second.hasActiveFocus());
  REQUIRE_FALSE(focus_ring_shown(second));
  given.give(&second, Qt::TabFocusReason);
  CHECK(second.hasActiveFocus());
  CHECK(focus_ring_shown(second));
  // And back: what the pointer brought shows none.
  given.give(&second, Qt::MouseFocusReason);
  CHECK(second.hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(second));
}

TEST_CASE("an item that takes no focus is not remembered",
          "[ui][controls][quiet_focus]") {
  const Given given;
  QQuickItem& plain = given.item("plain");
  plain.setEnabled(false);
  given.give(&plain, Qt::OtherFocusReason);
  CHECK_FALSE(plain.hasActiveFocus());
  // The keyboard brings the focus there later: that shows.
  plain.setEnabled(true);
  plain.forceActiveFocus(Qt::TabFocusReason);
  CHECK(given.ringed("plain"));
  given.give(nullptr, Qt::OtherFocusReason);
  CHECK(plain.hasActiveFocus());
}
