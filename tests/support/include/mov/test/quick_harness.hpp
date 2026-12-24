// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML test harness (docs/gui-design.md §8, decision 72): one QML
// component in a fresh engine and its own window, driven by events sent
// straight to the window. It never runs the event loop itself, apart from
// show(), which waits through drive_until; QTest's key and mouse helpers
// are not used, because they call processEvents (docs/gui-design.md §2.1).
// Qt Quick tests only: they link Qt Quick and, for the key path that
// reaches shortcuts, Qt6::GuiPrivate. Needs a QGuiApplication, on any
// platform, offscreen included.

#include <private/qeventpoint_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointingDevice>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QStyleHints>
#include <QUrl>
#include <QVariantMap>
#include <QWheelEvent>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <exception>
#include <expected>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "mov/test/plain_text.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::test {

/// Loads one QML component and drives it like a user, without QTest:
///
///     QuickHarness harness;
///     QObject& panel = require_loaded(
///         harness.load("MetOceanViewer", "SearchField", {...}));
///     REQUIRE(harness.show());
///     harness.click(*harness.find("clearButton"));
///     harness.press_key(Qt::Key_Escape);
///     CHECK(harness.accessibility_tree() == "...");
///
/// Each harness has its own QQmlEngine, so singletons (the design tokens)
/// start fresh in every test. A QML warning fails the test case
/// (QmlWarnings); a test that expects some calls warnings().expect_warnings().
/// So does a text item that is not plain text when the harness is
/// destroyed (non_plain_text(); decision S10), wherever it came from: test
/// QML that needs a Text or a Basic control sets
/// `textFormat: Text.PlainText` or uses a Templates control, and a test
/// that expects some calls expect_non_plain_text(). The check sees only the
/// items that exist then (mov/test/plain_text.hpp, "Does not cover"): a
/// test of a control with a popup opens the popup first.
/// Every method that needs the component throws std::logic_error before a
/// successful load(). Destroying the harness destroys the component, then
/// the window it made, then the engine.
class QuickHarness {
 public:
  /// Turns accessibility on first, so controls set their roles and names
  /// as a screen reader would see them, and hover effects, which desktop
  /// platforms have and the offscreen one does not, so controls are
  /// hovered as on a desktop.
  QuickHarness() {
    QAccessible::setActive(true);
    QGuiApplication::styleHints()->setUseHoverEffects(true);
  }
  QuickHarness(const QuickHarness&) = delete;
  QuickHarness& operator=(const QuickHarness&) = delete;
  QuickHarness(QuickHarness&&) = delete;
  QuickHarness& operator=(QuickHarness&&) = delete;
  /// Fails the test case on each item non_plain_text() reports, unless a
  /// failed REQUIRE is unwinding (that failure is the one to see) or the
  /// test called expect_non_plain_text().
  ~QuickHarness() {
    if (root_ == nullptr or expecting_non_plain_text_ or
        std::uncaught_exceptions() != 0) {
      return;
    }
    for (const QString& item : non_plain_text()) {
      FAIL_CHECK("Text not plain (decision S10): " << item.toStdString());
    }
  }

  /// Creates `type` of the QML module `module` with `properties` as its
  /// initial (and required) properties. An Item goes into a window the
  /// harness makes, which takes the item's size; a Window is the window.
  /// Returns the component's errors as text if it does not compile or
  /// create (a required property left unset is such an error). Once per
  /// harness.
  [[nodiscard]] std::expected<QObject*, QString> load(
      const QString& module, const QString& type,
      const QVariantMap& properties = {}) {
    QQmlComponent component(&engine_);
    component.loadFromModule(module, type);
    return create(component, properties);
  }

  /// load() for QML source text: probes of a type's QML registration.
  [[nodiscard]] std::expected<QObject*, QString> load_source(
      const QByteArray& qml, const QVariantMap& properties = {}) {
    QQmlComponent component(&engine_);
    // A local URL scheme: with any other the component loads its imports
    // asynchronously, and would not be ready here.
    component.setData(qml, QUrl{QStringLiteral("qrc:/mov/test/probe.qml")});
    return create(component, properties);
  }

  /// Shows the window and waits until it is exposed: all that a picture needs.
  /// Not until it is active, which Xvfb without a window manager may never
  /// report. Returns false if that took longer than `timeout`.
  [[nodiscard]] bool expose(
      std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
    QQuickWindow& shown = window();
    shown.show();
    return drive_until([&shown] { return shown.isExposed(); }, timeout);
  }

  /// Shows the window, asks for it to be the active one and waits (through
  /// drive_until) until it is exposed and active, so key events reach the
  /// item with active focus and window shortcuts match. Then the pointer
  /// leaves the window, so nothing is hovered until a test hovers it (the
  /// platform's cursor may stand over the window's corner). Returns false
  /// if that took longer than `timeout`.
  [[nodiscard]] bool show(
      std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
    QQuickWindow& shown = window();
    shown.show();
    shown.requestActivate();
    if (not drive_until(
            [&shown] { return shown.isExposed() and shown.isActive(); },
            timeout)) {
      return false;
    }
    hover(QPointF{-1.0, -1.0});
    return true;
  }

  [[nodiscard]] QQmlEngine& engine() noexcept { return engine_; }
  /// The guard that turns the engine's warnings into test failures.
  [[nodiscard]] QmlWarnings& warnings() noexcept { return warnings_; }
  /// The loaded component.
  [[nodiscard]] QObject& root() const {
    require_loaded_component("root");
    return *root_;
  }
  /// The window the component is in.
  [[nodiscard]] QQuickWindow& window() const {
    require_loaded_component("window");
    return *window_;
  }

  /// The item named `name` (objectName): the first in depth-first order of
  /// the window's visual tree (childItems, popups' content included), else
  /// the first among the root's QObject children. nullptr if none.
  [[nodiscard]] QQuickItem* find(const QString& name) const {
    require_loaded_component("find");
    if (QQuickItem* const found = find_visual(*window_->contentItem(), name)) {
      return found;
    }
    return root_->findChild<QQuickItem*>(name);
  }

  /// The object named `name` among the root's QObject children, for what is
  /// not an Item in the visual tree: a Popup, Dialog, Menu, Timer or
  /// Action. nullptr if none.
  [[nodiscard]] QObject* find_object(const QString& name) const {
    require_loaded_component("find_object");
    return root_->findChild<QObject*>(name);
  }

  /// A key press and release, delivered as the platform delivers keys
  /// (QWindowSystemInterface, synchronously): Qt's shortcut map sees it
  /// first, so a window Shortcut matches (the self-test proves it), then
  /// the item with active focus receives the key. `text` is what the key
  /// types, if anything.
  ///
  /// On macOS, QGuiApplication's key path skips the shortcut map: the Cocoa
  /// plugin offers each key press to it first (handleShortcutEvent), and
  /// sends the key only if no shortcut took it. The harness does the same
  /// there, as Qt's own qt_handleKeyEvent does for QTest.
  void press_key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                 const QString& text = {}) {
    QQuickWindow& target = window();
    using Delivery = QWindowSystemInterface::SynchronousDelivery;
#if defined(Q_OS_MACOS)
    const bool shortcut = QWindowSystemInterface::handleShortcutEvent(
        &target, 0, key, modifiers, 0, 0, 0, text);
#else
    constexpr bool shortcut = false;
#endif
    if (not shortcut) {
      static_cast<void>(QWindowSystemInterface::handleKeyEvent<Delivery>(
          &target, QEvent::KeyPress, key, modifiers, text));
    }
    static_cast<void>(QWindowSystemInterface::handleKeyEvent<Delivery>(
        &target, QEvent::KeyRelease, key, modifiers, text));
  }

  /// A press and release of `button` at `position`, in window coordinates.
  void click(QPointF position, Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    send_mouse(QEvent::MouseButtonPress, position, button, button, modifiers);
    send_mouse(QEvent::MouseButtonRelease, position, button, Qt::NoButton,
               modifiers);
  }

  /// A left click at the centre of `item`.
  void click(const QQuickItem& item) { click(centre_of(item)); }

  /// The pointer moves to `position`, in window coordinates, no button
  /// down: what is under it is hovered, what was under it no longer.
  void hover(QPointF position) {
    send_mouse(QEvent::MouseMove, position, Qt::NoButton, Qt::NoButton);
  }

  /// The pointer moves to the centre of `item`, no button down.
  void hover(const QQuickItem& item) { hover(centre_of(item)); }

  /// The left button goes down at the centre of `item` and stays down.
  void press(const QQuickItem& item) {
    send_mouse(QEvent::MouseButtonPress, centre_of(item), Qt::LeftButton,
               Qt::LeftButton);
  }

  /// The left button comes up at the centre of `item`.
  void release(const QQuickItem& item) {
    send_mouse(QEvent::MouseButtonRelease, centre_of(item), Qt::LeftButton,
               Qt::NoButton);
  }

  /// The left button goes down at `position`, moves there while down, and
  /// comes up there, in window coordinates: the three parts of a drag. The
  /// events carry no time, so Qt sees no speed in them.
  void press(QPointF position) {
    send_mouse(QEvent::MouseButtonPress, position, Qt::LeftButton,
               Qt::LeftButton);
  }
  void drag_to(QPointF position) {
    send_mouse(QEvent::MouseMove, position, Qt::NoButton, Qt::LeftButton);
  }
  void release(QPointF position) {
    send_mouse(QEvent::MouseButtonRelease, position, Qt::LeftButton,
               Qt::NoButton);
  }

  /// The wheel turns by `angle` at `position` (a notch is 120, up and away
  /// from the user is positive).
  void wheel(QPointF position, int angle,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QQuickWindow& target = window();
    QWheelEvent event{position,          QPointF{target.mapToGlobal(position)},
                      QPoint{},          QPoint{0, angle},
                      Qt::NoButton,      modifiers,
                      Qt::NoScrollPhase, false};
    // A Flickable drops a turn at the time of the one before.
    wheel_clock_ += 100;
    event.setTimestamp(wheel_clock_);
    QCoreApplication::sendEvent(&target, &event);
  }

  /// Two fingers on `touchpad` spread to `scale` times their distance over
  /// `position`, as macOS and Wayland report it.
  void pinch(QPointF position, double scale, const QPointingDevice& touchpad) {
    pinch(position, position, scale, touchpad);
  }
  /// The same with the fingers' middle going from `from` to `to`, which only
  /// a touch screen's does.
  void pinch(QPointF from, QPointF to, double scale,
             const QPointingDevice& touchpad) {
    QQuickWindow& target = window();
    const auto send = [&](Qt::NativeGestureType type, QPointF at,
                          double value) {
      QNativeGestureEvent event{
          type, &touchpad, 2, at, at, target.mapToGlobal(at), value, QPointF{}};
      QCoreApplication::sendEvent(&target, &event);
    };
    send(Qt::BeginNativeGesture, from, 0.0);
    send(Qt::ZoomNativeGesture, to, scale - 1.0);
    send(Qt::EndNativeGesture, to, 0.0);
  }

  /// The loaded component's text items that are not plain text, one line
  /// each (mov::test::non_plain_text_items).
  [[nodiscard]] QStringList non_plain_text() const {
    require_loaded_component("non_plain_text");
    return non_plain_text_items(*window_, *root_);
  }

  /// The test examines non_plain_text() itself: the destructor does not
  /// check it.
  void expect_non_plain_text() noexcept { expecting_non_plain_text_ = true; }

  /// The accessibility tree of the window as a screen reader sees it, one
  /// line per node, indented two spaces per level:
  ///
  ///     <Role> "<name>"[ focused][ checked][ mixed][ disabled][ expanded]
  ///         [ selected]
  ///
  /// `mixed` is a tristate check box partially checked. A node whose state
  /// is invisible (an item not visible) is left out with its subtree, as
  /// the platforms leave it out: macOS's bridge ignores it, and AT-SPI and
  /// UI Automation report it as not showing.
  ///
  /// In the name, a backslash, a double quote and a line break are written
  /// \\, \" and \n. Empty before show(): the window has no accessible
  /// tree until it is shown.
  [[nodiscard]] QString accessibility_tree() const {
    QString out;
    append_node(out, QAccessible::queryAccessibleInterface(&window()), 0);
    return out;
  }

 private:
  void require_loaded_component(const char* method) const {
    if (root_ == nullptr) {
      throw std::logic_error{std::string{"QuickHarness::"} + method +
                             " needs a successful load() first"};
    }
  }

  [[nodiscard]] std::expected<QObject*, QString> create(
      QQmlComponent& component, const QVariantMap& properties) {
    if (root_ != nullptr) {
      return std::unexpected{QStringLiteral("QuickHarness: loaded already")};
    }
    if (not component.isReady()) {
      return std::unexpected{component.isError()
                                 ? component.errorString().trimmed()
                                 : QStringLiteral("QuickHarness: the "
                                                  "component is not ready")};
    }
    std::unique_ptr<QObject> created{
        component.createWithInitialProperties(properties)};
    if (created == nullptr) {
      return std::unexpected{component.errorString().trimmed()};
    }
    if (auto* const own_window = qobject_cast<QQuickWindow*>(created.get())) {
      window_ = own_window;
    } else if (auto* const item = qobject_cast<QQuickItem*>(created.get())) {
      owned_window_ = std::make_unique<QQuickWindow>();
      owned_window_->resize(static_cast<int>(item->width()),
                            static_cast<int>(item->height()));
      item->setParentItem(owned_window_->contentItem());
      window_ = owned_window_.get();
    } else {
      return std::unexpected{
          QStringLiteral("QuickHarness: the root is neither an Item nor a "
                         "Window")};
    }
    root_ = std::move(created);
    return root_.get();
  }

  [[nodiscard]] static QPointF centre_of(const QQuickItem& item) {
    return item.mapToScene(QPointF{item.width() / 2.0, item.height() / 2.0});
  }

  void send_mouse(QEvent::Type type, QPointF position, Qt::MouseButton button,
                  Qt::MouseButtons buttons,
                  Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QQuickWindow& target = window();
    const QPointF global = target.mapToGlobal(position);
    QMouseEvent event(type, position, position, global, button, buttons,
                      modifiers);
    // The platform's events know where the press was: what a drag is
    // measured from.
    if (type == QEvent::MouseButtonPress) {
      pressed_at_ = global;
    }
    QMutableEventPoint::setGlobalPressPosition(event.point(0), pressed_at_);
    QCoreApplication::sendEvent(&target, &event);
  }

  [[nodiscard]] static QQuickItem* find_visual(const QQuickItem& item,
                                               const QString& name) {
    for (QQuickItem* const child : item.childItems()) {
      if (child->objectName() == name) {
        return child;
      }
      if (QQuickItem* const found = find_visual(*child, name)) {
        return found;
      }
    }
    return nullptr;
  }

  [[nodiscard]] static QString escaped(QString text) {
    return text.replace(u'\\', QStringLiteral("\\\\"))
        .replace(u'"', QStringLiteral("\\\""))
        .replace(u'\n', QStringLiteral("\\n"));
  }

  static void append_node(QString& out, QAccessibleInterface* node, int depth) {
    if (node == nullptr or not node->isValid() or node->state().invisible) {
      return;
    }
    const QMetaEnum roles = QMetaEnum::fromType<QAccessible::Role>();
    const char* const role = roles.valueToKey(node->role());
    out += QString(depth * 2, u' ') +
           (role == nullptr ? QString::number(node->role())
                            : QString::fromLatin1(role)) +
           QStringLiteral(" \"") + escaped(node->text(QAccessible::Name)) +
           u'"';
    const QAccessible::State state = node->state();
    const std::array<std::pair<bool, const char*>, 6> flags{{
        {state.focused, " focused"},
        {state.checked, " checked"},
        {state.checkStateMixed, " mixed"},
        {state.disabled, " disabled"},
        {state.expanded, " expanded"},
        {state.selected, " selected"},
    }};
    for (const auto& [set, flag] : flags) {
      if (set) {
        out += QString::fromLatin1(flag);
      }
    }
    out += u'\n';
    for (int i = 0; i < node->childCount(); ++i) {
      append_node(out, node->child(i), depth + 1);
    }
  }

  // Destroyed in reverse order: the root, the window made for an Item, the
  // warning guard, then the engine.
  QQmlEngine engine_;
  QmlWarnings warnings_{engine_};
  std::unique_ptr<QQuickWindow> owned_window_;
  std::unique_ptr<QObject> root_;
  QPointF pressed_at_;
  quint64 wheel_clock_ = 0;         // ms
  QQuickWindow* window_ = nullptr;  // owned_window_, or the root if a Window
  bool expecting_non_plain_text_ = false;
};

/// The loaded component of a load() or load_source() result, or the test
/// case stops with the component's errors. Takes the result by value: the
/// object lives on in the harness, not in the result.
inline QObject& require_loaded(std::expected<QObject*, QString> loaded) {
  INFO((loaded ? QString{} : loaded.error()).toStdString());
  REQUIRE(loaded.has_value());
  return **loaded;
}

}  // namespace mov::test
