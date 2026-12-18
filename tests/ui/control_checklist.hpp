// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What every house control's test checks (docs/gui-design.md §6.4, the
// checklist; §8): the controls under test in a QuickHarness, keys and
// clicks sent to them, their focus ring, their colors against Tokens.
// The lookups return pointers, never null (the test stops first): GCC
// warns of a dangling reference bound to a result whose arguments include
// a temporary.

#include <QByteArray>
#include <QColor>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include "mov/test/design.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test {

/// The smallest pointer target, in pixels (checklist item 11; WCAG 2.2
/// SC 2.5.8).
inline constexpr double minimum_target = 24.0;

/// Loads `body`, QML that uses the design module, as the children of a
/// 400 × 200 root Item with a `clicks` counter for the controls to bump,
/// shows it and returns the root.
inline QObject* load_controls(QuickHarness& harness, const QByteArray& body) {
  QObject* const root = &require_loaded(harness.load_source(
      "import QtQuick\nimport MetOceanViewer.Design\n"
      "Item {\n  width: 400\n  height: 200\n  property int clicks: 0\n" +
      body + "\n}\n"));
  REQUIRE(harness.show());
  return root;
}

/// The root's `clicks` counter.
inline int clicks(const QObject& root) {
  return root.property("clicks").toInt();
}

/// The item named `name`.
inline QQuickItem* item_named(const QuickHarness& harness, const char* name) {
  QQuickItem* const item = harness.find(QString::fromLatin1(name));
  INFO("item " << name);
  REQUIRE(item != nullptr);
  return item;
}

/// Whether `control`'s FocusRing shows.
inline bool focus_ring_shown(const QQuickItem& control) {
  const auto* const ring =
      control.findChild<QQuickItem*>(QStringLiteral("focusRing"));
  REQUIRE(ring != nullptr);
  return ring->isVisible();
}

/// The width of `control`'s focus ring as drawn.
inline int focus_ring_width(const QQuickItem& control) {
  const auto* const ring =
      control.findChild<QQuickItem*>(QStringLiteral("focusRing"));
  REQUIRE(ring != nullptr);
  REQUIRE(ring->childItems().size() == 1);
  return ring->childItems()
      .front()
      ->property("border")
      .value<QObject*>()
      ->property("width")
      .toInt();
}

/// Presses Tab.
inline void tab(QuickHarness& harness) { harness.press_key(Qt::Key_Tab); }

/// Presses Shift Tab.
inline void backtab(QuickHarness& harness) {
  harness.press_key(Qt::Key_Backtab, Qt::ShiftModifier);
}

/// Presses Space, Return and the keypad's Enter, in that order.
inline void press_space_and_enter(QuickHarness& harness) {
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  harness.press_key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
  harness.press_key(Qt::Key_Enter, Qt::KeypadModifier, QStringLiteral("\r"));
}

/// Checklist items 2 and 4 for two focusable controls, `first` before
/// `second` in reading order and nothing focusable before them: Tab
/// reaches each in turn and Backtab returns, the ring showing on the
/// focused one only; a click focuses with no ring.
inline void check_tab_order_and_ring(QuickHarness& harness,
                                     const QQuickItem& first,
                                     const QQuickItem& second) {
  CHECK_FALSE(focus_ring_shown(first));
  tab(harness);
  CHECK(first.hasActiveFocus());
  CHECK(focus_ring_shown(first));
  CHECK_FALSE(focus_ring_shown(second));
  tab(harness);
  CHECK(second.hasActiveFocus());
  CHECK(focus_ring_shown(second));
  CHECK_FALSE(focus_ring_shown(first));
  backtab(harness);
  CHECK(first.hasActiveFocus());
  // Focus from the mouse: no ring.
  harness.click(second);
  CHECK(second.hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(second));
}

/// Sets the Tokens input `name` (dark, highContrast) of the harness's
/// engine.
inline void set_token_input(QuickHarness& harness, const char* name,
                            bool value) {
  INFO("Tokens." << name);
  REQUIRE(design_tokens(harness).setProperty(name, value));
}

/// The Tokens value `name`, as the harness's engine has it now.
inline QVariant token(QuickHarness& harness, const char* name) {
  const QVariant value = design_tokens(harness).property(name);
  INFO("Tokens." << name);
  REQUIRE(value.isValid());
  return value;
}

/// The Tokens color `name`, as the harness's engine has it now.
inline QColor token_color(QuickHarness& harness, const char* name) {
  return token(harness, name).value<QColor>();
}

/// The codepoint of the icon `name` (Icons.<name>).
inline QString icon_glyph(QuickHarness& harness, const char* name) {
  const auto* const icons =
      harness.engine().singletonInstance<QObject*>(design_module, "Icons");
  REQUIRE(icons != nullptr);
  const QString glyph = icons->property(name).toString();
  INFO("Icons." << name);
  REQUIRE_FALSE(glyph.isEmpty());
  return glyph;
}

/// The `color` of `item`.
inline QColor color_of(const QObject& item) {
  return item.property("color").value<QColor>();
}

/// The control's item property `name`: its background, contentItem or
/// indicator.
inline QQuickItem* part(const QObject& control, const char* name) {
  auto* const item = control.property(name).value<QQuickItem*>();
  INFO("part " << name);
  REQUIRE(item != nullptr);
  return item;
}

/// The first text item among `control`'s QObject descendants that shows
/// `text`.
inline QQuickItem* text_item(const QObject& control, const QString& text) {
  QQuickItem* found = nullptr;
  for (QQuickItem* const item : control.findChildren<QQuickItem*>()) {
    if (found == nullptr and item->inherits("QQuickText") and
        item->property("text") == text) {
      found = item;
    }
  }
  INFO("a text item showing " << text.toStdString());
  REQUIRE(found != nullptr);
  return found;
}

/// Checklist item 11: at least `minimum_target` square.
inline void check_target_size(const QQuickItem& control) {
  CHECK(control.width() >= minimum_target);
  CHECK(control.height() >= minimum_target);
}

}  // namespace mov::test
