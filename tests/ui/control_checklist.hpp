// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What every house control's test checks (docs/gui-design.md §6.4, the
// checklist; §8): the controls under test in a QuickHarness, keys and
// clicks sent to them, their focus ring, their colors against Tokens, the
// popups they open and what they announce.
// The lookups return pointers, never null (the test stops first): GCC
// warns of a dangling reference bound to a result whose arguments include
// a temporary.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QColor>
#include <QList>
#include <QMetaObject>
#include <QMetaProperty>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

#include "mov/test/design.hpp"
#include "mov/test/plain_text.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test {

/// The smallest pointer target, in pixels (checklist item 11; WCAG 2.2
/// SC 2.5.8).
inline constexpr double minimum_target = 24.0;

/// The root Item load_controls makes, in pixels.
struct RootSize {
  int width = 400;
  int height = 200;
};

/// The imports of every QML source the checklist loads.
inline constexpr const char* design_imports =
    "import QtQuick\nimport MetOceanViewer.Design\n";

/// Loads `body`, QML that uses the design module, as the children of a
/// root Item of `size` with a `clicks` counter for the controls to bump,
/// shows it and returns the root.
inline QObject* load_controls(QuickHarness& harness, const QByteArray& body,
                              RootSize size = {}) {
  QObject* const root = &require_loaded(
      harness.load_source(QByteArray{design_imports} +
                          "Item {\n  width: " + QByteArray::number(size.width) +
                          "\n  height: " + QByteArray::number(size.height) +
                          "\n  property int clicks: 0\n" + body + "\n}\n"));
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

/// The item named `name` in `item`'s visual tree (childItems, depth
/// first), which reaches a Repeater's delegates: they are not their
/// parent's QObject children, so findChild misses them.
inline QQuickItem* find_visual_child(const QQuickItem& item,
                                     const QString& name) {
  for (QQuickItem* const child : item.childItems()) {
    if (child->objectName() == name) {
      return child;
    }
    if (QQuickItem* const found = find_visual_child(*child, name)) {
      return found;
    }
  }
  return nullptr;
}

/// The item named `name` inside `item` (find_visual_child), required.
inline QQuickItem* item_in(const QQuickItem& item, const char* name) {
  QQuickItem* const found = find_visual_child(item, QString::fromLatin1(name));
  INFO("item " << name);
  REQUIRE(found != nullptr);
  return found;
}

/// item_in, for an item that may not be made yet: a ListView makes its rows
/// when it is next laid out, not when its model gets them. It waits only for
/// one that is not there, so it can be asked for inside a drive_until once it
/// is.
inline QQuickItem* made_item_in(const QQuickItem& item, const char* name) {
  using namespace std::chrono_literals;
  const auto is_made = [&] {
    return find_visual_child(item, QString::fromLatin1(name)) != nullptr;
  };
  INFO("item " << name);
  REQUIRE((is_made() or drive_until(is_made, 5s)));
  return item_in(item, name);
}

/// Checklist item 3: `element` (QML of the design module, such as
/// `ModalHost {}`) does not load without its required `property`, which
/// names it to screen readers.
inline void check_requires(const QByteArray& element, const char* property) {
  QuickHarness harness;
  const auto loaded = harness.load_source(QByteArray{design_imports} +
                                          "Item { " + element + " }\n");
  INFO("required " << property);
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains(QString::fromLatin1(property)));
}

/// Whether `control`'s FocusRing shows.
inline bool focus_ring_shown(const QQuickItem& control) {
  const QString name = QStringLiteral("focusRing");
  // The background's ring first: a control's popup (a MenuField's filter, a
  // picker's fields) may hold rings of its own, made before the
  // background.
  const auto* const background = qobject_cast<const QQuickItem*>(
      control.property("background").value<QObject*>());
  const QQuickItem* ring = background == nullptr ? nullptr
                           : background->objectName() == name
                               ? background
                               : background->findChild<QQuickItem*>(name);
  if (ring == nullptr) {
    ring = control.findChild<QQuickItem*>(name);
  }
  REQUIRE(ring != nullptr);
  return ring->isVisible();
}

/// The `border` group of the Rectangle `outlined`.
inline QObject* border_of(const QQuickItem& outlined) {
  auto* const border = outlined.property("border").value<QObject*>();
  REQUIRE(border != nullptr);
  return border;
}

/// The width of `control`'s focus ring as drawn.
inline int focus_ring_width(const QQuickItem& control) {
  const auto* const ring =
      control.findChild<QQuickItem*>(QStringLiteral("focusRing"));
  REQUIRE(ring != nullptr);
  REQUIRE(ring->childItems().size() == 1);
  return border_of(*ring->childItems().front())->property("width").toInt();
}

/// Presses Tab.
inline void tab(QuickHarness& harness) { harness.press_key(Qt::Key_Tab); }

/// Types `characters` where the focus is.
inline void type_text(QuickHarness& harness, const QString& characters) {
  for (const QChar character : characters) {
    harness.press_key(static_cast<Qt::Key>(character.toUpper().unicode()),
                      Qt::NoModifier, QString{character});
  }
}

/// Presses Shift Tab.
inline void backtab(QuickHarness& harness) {
  harness.press_key(Qt::Key_Backtab, Qt::ShiftModifier);
}

/// A key that activates the focused control, with the modifiers and text
/// a keyboard sends with it.
struct ActivationKey {
  const char* name;
  Qt::Key key;
  Qt::KeyboardModifiers modifiers;
  const char* text;
};

/// Space, Return and the keypad's Enter: the keys that click a button,
/// open a picker's list and choose in it, and trigger a menu row.
inline constexpr std::array activation_keys{
    ActivationKey{.name = "Space",
                  .key = Qt::Key_Space,
                  .modifiers = Qt::NoModifier,
                  .text = " "},
    ActivationKey{.name = "Return",
                  .key = Qt::Key_Return,
                  .modifiers = Qt::NoModifier,
                  .text = "\r"},
    ActivationKey{.name = "Enter",
                  .key = Qt::Key_Enter,
                  .modifiers = Qt::KeypadModifier,
                  .text = "\r"},
};

/// Presses `key`.
inline void press(QuickHarness& harness, const ActivationKey& key) {
  harness.press_key(key.key, key.modifiers, QString::fromLatin1(key.text));
}

/// Presses each of the activation_keys in turn, checking that each one
/// clicks the focused control once (`root`'s counter).
inline void press_space_and_enter(QuickHarness& harness, const QObject& root) {
  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    const int before = clicks(root);
    press(harness, key);
    CHECK(clicks(root) == before + 1);
  }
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

/// A disabled control, for two focusable controls, `first` before `second`
/// and nothing focusable before them: disabled, `first` is skipped by Tab,
/// ignores a click (the root's counter stays 0, it takes no focus) and is
/// drawn at Tokens.disabledOpacity. The click lands on the centre of
/// `target`, `first` itself unless given: a point where a click would
/// reach `first` were it enabled (for a group, one of its members, not a
/// gap between them).
inline void check_disabled_is_skipped(QuickHarness& harness, QQuickItem& first,
                                      const QQuickItem& second,
                                      const QQuickItem* target = nullptr) {
  first.setEnabled(false);
  tab(harness);
  CHECK(second.hasActiveFocus());
  harness.click(target != nullptr ? *target : first);
  CHECK(clicks(harness.root()) == 0);
  CHECK_FALSE(first.hasActiveFocus());
  CHECK(first.opacity() == token(harness, "disabledOpacity").toDouble());
}

/// Checklist item 12: the outline of the Rectangle `outlined` is
/// Tokens.outlineWidth wide, and wider in high contrast.
inline void check_outline_thickens(QuickHarness& harness,
                                   const QQuickItem& outlined) {
  const QObject* const border = border_of(outlined);
  const int normal = border->property("width").toInt();
  CHECK(normal == token(harness, "outlineWidth").toInt());
  set_token_input(harness, "highContrast", true);
  const int high = border->property("width").toInt();
  CHECK(high == token(harness, "outlineWidth").toInt());
  CHECK(high > normal);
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

/// The one text item among `control`'s QObject descendants that shows
/// `text`.
inline QQuickItem* text_item(const QObject& control, const QString& text) {
  const QList<QQuickItem*> items = control.findChildren<QQuickItem*>();
  const auto shows_text = [&text](const QQuickItem* item) {
    return is_text_item(*item) and item->property("text") == text;
  };
  INFO("a text item showing " << text.toStdString());
  REQUIRE(std::ranges::count_if(items, shows_text) == 1);
  return *std::ranges::find_if(items, shows_text);
}

/// The Icon in `control` that shows Icons.<name>, outline or filled: its
/// `glyph` is the icon's codepoint (a filled Icon's text is the filled
/// glyph's, Icons.filledGlyphs).
inline QQuickItem* icon_of(QuickHarness& harness, const QObject& control,
                           const char* name) {
  const QString glyph = icon_glyph(harness, name);
  const QList<QQuickItem*> items = control.findChildren<QQuickItem*>();
  const auto shows_icon = [&glyph](const QQuickItem* item) {
    return is_text_item(*item) and item->property("glyph") == glyph;
  };
  INFO("an Icon showing Icons." << name);
  REQUIRE(std::ranges::count_if(items, shows_icon) == 1);
  return *std::ranges::find_if(items, shows_icon);
}

/// The hover and press feedback of a button with a StateLayer: hovered, the
/// layer
/// shows at Tokens.hoverOpacity, pressed at Tokens.pressedOpacity, and
/// not at all once the pointer leaves.
inline void check_state_layer(QuickHarness& harness, const QQuickItem& button) {
  // Not that of a control in a popup of the button's.
  const QQuickItem* const layer = item_in(button, "stateLayer");
  CHECK(layer->opacity() == 0.0);
  harness.hover(button);
  CHECK(layer->opacity() == token(harness, "hoverOpacity").toDouble());
  harness.press(button);
  CHECK(layer->opacity() == token(harness, "pressedOpacity").toDouble());
  harness.release(button);
  CHECK(layer->opacity() == token(harness, "hoverOpacity").toDouble());
  harness.hover(QPointF{-1.0, -1.0});  // outside the window
  CHECK(layer->opacity() == 0.0);
}

/// An eye that shows or hides something says which by its glyph alone, filled
/// while `shown`: there is no tile behind it.
inline void check_eye_says_it(const QQuickItem& eye, bool shown) {
  CHECK(eye.property("checked").toBool() == shown);
  CHECK(part(eye, "contentItem")->property("filled").toBool() == shown);
  CHECK(color_of(*part(eye, "background")).alpha() == 0);
}

/// Checklist item 11: at least `minimum_target` square.
inline void check_target_size(const QQuickItem& control) {
  CHECK(control.width() >= minimum_target);
  CHECK(control.height() >= minimum_target);
}

/// The `index`th item of the Container `group` (a SegmentedControl's
/// segment, a Rail's tab, a Menu's row): its itemAt().
inline QQuickItem* container_item(QObject& group, int index) {
  QQuickItem* item = nullptr;
  REQUIRE(QMetaObject::invokeMethod(
      &group, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, index)));
  INFO("item " << index);
  REQUIRE(item != nullptr);
  return item;
}

/// The members of the Container `group`, in order.
inline QList<QQuickItem*> container_items(QObject& group) {
  QList<QQuickItem*> items;
  for (int i = 0; i < group.property("count").toInt(); ++i) {
    items.push_back(container_item(group, i));
  }
  return items;
}

/// What screen readers hear for `item`.
inline QString accessible_name(QQuickItem& item) {
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(&item);
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

/// What screen readers hear after `item`'s name: its accessible
/// description (the harness's tree shows names only).
inline QString accessible_description(QQuickItem& item) {
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(&item);
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Description);
}

/// Checklist items 2 and 3 for a composite of exclusive choices (a
/// SegmentedControl, a Rail): `group`, whose `members` (three at least, so
/// that `next` and `previous` lead to different members) are in reading
/// order, the first current and all enabled, and `after`, the next
/// focusable control, with nothing focusable before the group. The group
/// is one tab stop, its current member. `next` moves the focus, with its
/// ring, and the group's currentIndex to the next member, wrapping round
/// to the first; `previous` moves back, wrapping round to the last. The
/// tab stop follows the choice.
inline void check_one_tab_stop_with_arrows(QuickHarness& harness,
                                           const QObject& group,
                                           const QList<QQuickItem*>& members,
                                           const QQuickItem& after,
                                           Qt::Key next, Qt::Key previous) {
  REQUIRE(members.size() >= 3);
  const auto count = static_cast<std::size_t>(members.size());
  const auto current = [&group] {
    return group.property("currentIndex").toInt();
  };
  const auto expect_on = [&](std::size_t index) {
    INFO("member " << index);
    const QQuickItem& member = *members.at(static_cast<qsizetype>(index));
    CHECK(member.hasActiveFocus());
    CHECK(focus_ring_shown(member));
    CHECK(member.property("checked").toBool());
    CHECK(current() == static_cast<int>(index));
    for (std::size_t other = 0; other < count; ++other) {
      if (other != index) {
        INFO("other member " << other);
        const QQuickItem& unchosen = *members.at(static_cast<qsizetype>(other));
        CHECK_FALSE(focus_ring_shown(unchosen));
        CHECK_FALSE(unchosen.property("checked").toBool());
      }
    }
  };
  // One tab stop: Tab leaves the group from its current member.
  tab(harness);
  expect_on(0);
  tab(harness);
  CHECK(after.hasActiveFocus());
  backtab(harness);
  expect_on(0);
  // Forward through every member and round to the first.
  for (std::size_t step = 1; step <= count; ++step) {
    harness.press_key(next);
    expect_on(step % count);
  }
  // Back, round to the last.
  harness.press_key(previous);
  const std::size_t last = count - 1;
  expect_on(last);
  // The tab stop is the current member now.
  tab(harness);
  CHECK(after.hasActiveFocus());
  backtab(harness);
  expect_on(last);
}

/// The popup (a ModalHost, a DialogFrame, a ToolTip) named `name` among
/// the root's QObject children.
inline QObject* popup_named(const QuickHarness& harness, const char* name) {
  QObject* const popup = harness.find_object(QString::fromLatin1(name));
  INFO("popup " << name);
  REQUIRE(popup != nullptr);
  return popup;
}

/// Whether `popup` is open, its enter transition done.
inline bool is_open(const QObject& popup) {
  return popup.property("opened").toBool();
}

/// Waits until `popup` has opened, its enter transition done.
[[nodiscard]] inline bool wait_until_opened(const QObject& popup) {
  using namespace std::chrono_literals;
  return drive_until([&popup] { return is_open(popup); }, 5s);
}

/// Waits until `popup` has closed, its exit transition done.
[[nodiscard]] inline bool wait_until_closed(const QObject& popup) {
  using namespace std::chrono_literals;
  return drive_until(
      [&popup] { return not popup.property("visible").toBool(); }, 5s);
}

/// A click on `item` where the window shows it. A Row or a layout places its
/// items when the next frame is made, not when one of them is shown, hidden or
/// renamed: until then another button can be where `item` will be.
inline void click_as_shown(QuickHarness& harness, const QQuickItem& item) {
  using namespace std::chrono_literals;
  QQuickWindow& window = harness.window();
  int frames = 0;
  const auto counting = QObject::connect(&window, &QQuickWindow::afterAnimating,
                                         &window, [&frames] { ++frames; });
  // afterAnimating comes before the layout, so the second one is after it.
  const bool shown = drive_until(
      [&] {
        window.update();
        return frames > 1;
      },
      5s);
  QObject::disconnect(counting);
  REQUIRE(shown);
  harness.click(item);
}

/// Opens `popup` (its open()) and waits until it is open.
inline void open_popup(QObject& popup) {
  REQUIRE(QMetaObject::invokeMethod(&popup, "open"));
  REQUIRE(wait_until_opened(popup));
}

/// Opens `popup` from the keyboard: Tab until `opener` has the focus (at
/// most twelve times), then Space, which opens it; waits until it is open.
inline void open_from_keyboard(QuickHarness& harness, const QQuickItem& opener,
                               const QObject& popup) {
  for (int tabs = 0; tabs < 12 and not opener.hasActiveFocus(); ++tabs) {
    tab(harness);
  }
  REQUIRE(opener.hasActiveFocus());
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(wait_until_opened(popup));
}

/// A click on `opener` opens `popup`, a second closes it (not by its press
/// alone, which its release would undo), and a third opens it again.
inline void check_clicks_toggle(QuickHarness& harness, const QQuickItem& opener,
                                const QObject& popup) {
  harness.click(opener);
  REQUIRE(wait_until_opened(popup));
  harness.click(opener);
  CHECK(wait_until_closed(popup));
  harness.click(opener);
  CHECK(wait_until_opened(popup));
}

/// `popup` (open) is drawn inside the harness's window, never in a window
/// of its own: `popupType` is Popup.Item, and its content is in the
/// window, so the map's window draws it under the same scrim on every
/// platform.
inline void check_drawn_in_window(const QuickHarness& harness,
                                  const QObject& popup) {
  const QMetaObject& meta = *popup.metaObject();
  const QMetaProperty type = meta.property(meta.indexOfProperty("popupType"));
  REQUIRE(type.isValid());
  CHECK(QByteArray{type.enumerator().valueToKey(
            type.read(&popup).toULongLong())} == "Item");
  CHECK(part(popup, "contentItem")->window() == &harness.window());
}

/// The face of the raised surface (RaisedSurface) that is `control`'s
/// background: what carries its color, radius and outline.
inline QQuickItem* face_of(const QObject& control) {
  auto* const face = part(control, "background")
                         ->findChild<QQuickItem*>(QStringLiteral("face"));
  REQUIRE(face != nullptr);
  return face;
}

/// All of `popup`, open, is inside the harness's window.
inline void check_in_window(const QuickHarness& harness, const QObject& popup) {
  const QQuickItem& face = *face_of(popup);
  const QRectF box =
      face.mapRectToScene(QRectF{0, 0, face.width(), face.height()});
  const QQuickWindow& window = harness.window();
  INFO(box.left() << ", " << box.top() << " to " << box.right() << ", "
                  << box.bottom());
  CHECK(QRectF{0, 0, static_cast<double>(window.width()),
               static_cast<double>(window.height())}
            .contains(box));
}

/// `popup`, open, stands Tokens.space1 from `opener`, above, below or beside
/// it.
inline void check_popup_gap(QuickHarness& harness, const QQuickItem& opener,
                            const QObject& popup) {
  const auto box = [](const QQuickItem& item) {
    return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
  };
  const QRectF from = box(opener);
  const QRectF to = box(*face_of(popup));
  CHECK(std::max({to.left() - from.right(), from.left() - to.right(),
                  to.top() - from.bottom(), from.top() - to.bottom()}) ==
        token(harness, "space1").toDouble());
}

/// What Accessible.announce told screen readers while it lived (checklist
/// item 10), caught by QAccessible's update handler, which it replaces
/// meanwhile. One at a time.
class Announcements {
 public:
  struct Heard {
    QString message;
    QAccessible::AnnouncementPoliteness politeness;
  };

  Announcements() {
    REQUIRE(current_ == nullptr);
    current_ = this;
    previous_ = QAccessible::installUpdateHandler(&Announcements::record);
  }
  Announcements(const Announcements&) = delete;
  Announcements& operator=(const Announcements&) = delete;
  Announcements(Announcements&&) = delete;
  Announcements& operator=(Announcements&&) = delete;
  ~Announcements() {
    QAccessible::installUpdateHandler(previous_);
    current_ = nullptr;
  }

  /// The announcements in the order they were made.
  [[nodiscard]] const std::vector<Heard>& heard() const noexcept {
    return heard_;
  }

 private:
  static void record(QAccessibleEvent* event) {
    if (current_ == nullptr or event->type() != QAccessible::Announcement) {
      return;
    }
    if (const auto* const announcement =
            dynamic_cast<const QAccessibleAnnouncementEvent*>(event)) {
      current_->heard_.push_back({.message = announcement->message(),
                                  .politeness = announcement->politeness()});
    }
  }

  inline static Announcements* current_ = nullptr;
  QAccessible::UpdateHandler previous_ = nullptr;
  std::vector<Heard> heard_;
};

}  // namespace mov::test
