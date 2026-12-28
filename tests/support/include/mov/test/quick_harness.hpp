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

#include <qpa/qwindowsysteminterface.h>

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QObject>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QStyleHints>
#include <QUrl>
#include <QVariantMap>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <exception>
#include <expected>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "mov/test/plain_text.hpp"
#include "mov/test/pointer.hpp"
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
  ///
  /// Nothing moves unless a test turns motion on (Tokens.motion starts off), so
  /// what it does is done when it returns. A test of a motion has a clock of
  /// its own too (mov/test/manual_animation.hpp).
  QuickHarness() {
    QAccessible::setActive(true);
    QGuiApplication::styleHints()->setUseHoverEffects(true);
  }
  /// Tokens.motion. Nothing in an engine without the design system.
  void set_motion(bool on) {
    if (auto* const tokens = engine_.singletonInstance<QObject*>(
            "MetOceanViewer.Design", "Tokens")) {
      tokens->setProperty("motion", on);
    }
  }
  QuickHarness(const QuickHarness&) = delete;
  QuickHarness& operator=(const QuickHarness&) = delete;
  QuickHarness(QuickHarness&&) = delete;
  QuickHarness& operator=(QuickHarness&&) = delete;
  /// Fails the test case on each item non_plain_text() reports, unless a
  /// failed REQUIRE is unwinding (that failure is the one to see) or the
  /// test called expect_non_plain_text().
  // FAIL_CHECK records and does not throw.
  // NOLINTNEXTLINE(bugprone-exception-escape)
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
  // Not const: it changes what the harness shows.
  // NOLINTNEXTLINE(readability-make-member-function-const)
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
  // NOLINTNEXTLINE(readability-make-member-function-const): as expose()
  void press_key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                 const QString& text = {}) {
    hold_key(key, modifiers, text, 0);
  }
  /// The same with the key held down, for `repeats` more presses.
  // NOLINTNEXTLINE(readability-make-member-function-const): as expose()
  void hold_key(Qt::Key key, Qt::KeyboardModifiers modifiers,
                const QString& text, int repeats) {
    QQuickWindow& target = window();
    using Delivery = QWindowSystemInterface::SynchronousDelivery;
#if defined(Q_OS_MACOS)
    const bool shortcut = QWindowSystemInterface::handleShortcutEvent(
        &target, 0, key, modifiers, 0, 0, 0, text);
#else
    constexpr bool shortcut = false;
#endif
    if (not shortcut) {
      for (int press = 0; press <= repeats; ++press) {
        static_cast<void>(QWindowSystemInterface::handleKeyEvent<Delivery>(
            &target, QEvent::KeyPress, key, modifiers, text, press > 0));
      }
    }
    static_cast<void>(QWindowSystemInterface::handleKeyEvent<Delivery>(
        &target, QEvent::KeyRelease, key, modifiers, text));
  }

  /// The user's mouse, touchpad and touch screen over the window. The calls
  /// below are the common ones, with an item for its centre.
  [[nodiscard]] Pointer& pointer() {
    if (not pointer_) {
      throw std::logic_error{"QuickHarness::pointer: nothing is loaded"};
    }
    return *pointer_;
  }

  void hover(QPointF position) { pointer().hover(position); }
  void hover(const QQuickItem& item) { hover(centre_of(item)); }

  void click(QPointF position, Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    pointer().click(position, button, modifiers);
  }
  void click(const QQuickItem& item) { click(centre_of(item)); }
  void double_click(const QQuickItem& item) {
    pointer().double_click(centre_of(item));
  }

  /// The left button goes down, and comes up.
  void press(QPointF position) { pointer().press(position); }
  void press(const QQuickItem& item) { press(centre_of(item)); }
  void release(QPointF position) { pointer().release(position); }
  void release(const QQuickItem& item) { release(centre_of(item)); }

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
    pointer_.emplace(*window_);
    return root_.get();
  }

  [[nodiscard]] static QPointF centre_of(const QQuickItem& item) {
    return item.mapToScene(QPointF{item.width() / 2.0, item.height() / 2.0});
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
  // pointer, whose devices the window knows, the warning guard, then the
  // engine.
  QQmlEngine engine_;
  QmlWarnings warnings_{engine_};
  std::optional<Pointer> pointer_;
  std::unique_ptr<QQuickWindow> owned_window_;
  std::unique_ptr<QObject> root_;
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
