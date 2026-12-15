// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML test harness (docs/gui-design.md §8, decision 72): one QML
// component in a fresh engine and its own window, driven by events sent
// straight to the window. It never runs the event loop itself, apart from
// show(), which waits through drive_until; QTest's key and mouse helpers
// are not used, because they call processEvents (docs/gui-design.md §2.1).
// Qt Quick tests only (they link Qt Quick); needs a QGuiApplication, on any
// platform, offscreen included.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QList>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QObject>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>
#include <chrono>
#include <expected>
#include <memory>
#include <string>
#include <utility>

#include "mov/test/qt_drive.hpp"

namespace mov::test {

/// Loads one QML component and drives it like a user, without QTest:
///
///     QuickHarness harness;
///     REQUIRE(harness.load("MetOceanViewer", "SearchField", {...}));
///     REQUIRE(harness.show());
///     harness.click(*harness.find("clearButton"));
///     harness.press_key(Qt::Key_Escape);
///     CHECK(harness.accessibility_tree() == "...");
///
/// Each harness has its own QQmlEngine, so singletons (the design tokens)
/// start fresh in every test. Destroying it destroys the component, then
/// its window, then the engine.
class QuickHarness {
 public:
  /// Turns accessibility on first, so controls set their roles and names
  /// as a screen reader would see them.
  QuickHarness() {
    QAccessible::setActive(true);
    QObject::connect(&engine_, &QQmlEngine::warnings,
                     [this](const QList<QQmlError>& warnings) {
                       for (const QQmlError& warning : warnings) {
                         warnings_.push_back(warning.toString());
                       }
                     });
  }
  QuickHarness(const QuickHarness&) = delete;
  QuickHarness& operator=(const QuickHarness&) = delete;
  QuickHarness(QuickHarness&&) = delete;
  QuickHarness& operator=(QuickHarness&&) = delete;
  ~QuickHarness() = default;

  /// Creates `type` of the QML module `module` with `properties` as its
  /// initial (and required) properties. An Item goes into the harness's
  /// window, which takes the item's size; a Window is the window. Returns
  /// the component's errors as text if it does not compile or create (a
  /// required property left unset is such an error). Once per harness.
  [[nodiscard]] std::expected<QObject*, QString> load(
      const QString& module, const QString& type,
      const QVariantMap& properties = {}) {
    QQmlComponent component(&engine_);
    component.loadFromModule(module, type);
    return create(component, properties);
  }

  /// load() for QML source text: probes of a type's QML registration.
  [[nodiscard]] std::expected<QObject*, QString> load_data(
      const QByteArray& qml, const QVariantMap& properties = {}) {
    QQmlComponent component(&engine_);
    // A local URL scheme: with any other the component loads its imports
    // asynchronously, and would not be ready here.
    component.setData(qml, QUrl{QStringLiteral("qrc:/mov/test/probe.qml")});
    return create(component, properties);
  }

  /// Shows the window, asks for it to be the active one and waits (through
  /// drive_until) until it is exposed and active, so key events reach the
  /// item with active focus. Returns false if that took longer than
  /// `timeout`.
  [[nodiscard]] bool show(
      std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
    QQuickWindow& shown = window();
    shown.show();
    shown.requestActivate();
    return drive_until(
        [&shown] { return shown.isExposed() and shown.isActive(); }, timeout);
  }

  [[nodiscard]] QQmlEngine& engine() noexcept { return engine_; }
  /// The loaded component. Precondition: load() succeeded.
  [[nodiscard]] QObject& root() const { return *root_; }
  /// The window the component is in. Precondition: load() succeeded.
  [[nodiscard]] QQuickWindow& window() const { return *window_view_; }

  /// The first item under the root named `name` (objectName), or nullptr.
  [[nodiscard]] QQuickItem* find(const QString& name) const {
    return root_ == nullptr ? nullptr : root_->findChild<QQuickItem*>(name);
  }

  /// A key press and release, sent to the window: the item with active
  /// focus receives them. `text` is what the key types, if anything.
  void press_key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                 const QString& text = {}) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QCoreApplication::sendEvent(&window(), &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers, text);
    QCoreApplication::sendEvent(&window(), &release);
  }

  /// A press and release of `button` at `position`, in window coordinates.
  void click(QPointF position, Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const QPointF global = window().mapToGlobal(position);
    QMouseEvent press(QEvent::MouseButtonPress, position, position, global,
                      button, button, modifiers);
    QCoreApplication::sendEvent(&window(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, position, position, global,
                        button, Qt::NoButton, modifiers);
    QCoreApplication::sendEvent(&window(), &release);
  }

  /// A left click at the centre of `item`.
  void click(const QQuickItem& item) {
    click(item.mapToScene(QPointF{item.width() / 2.0, item.height() / 2.0}));
  }

  /// The accessibility tree of the window as a screen reader sees it: one
  /// line per node, `<Role> "<name>"`, indented two spaces per level.
  [[nodiscard]] QString accessibility_tree() const {
    QString out;
    append_node(out, QAccessible::queryAccessibleInterface(&window()), 0);
    return out;
  }

  /// The QML warnings the engine reported since the harness was made (a
  /// binding that fails at run time is only a warning to QML).
  [[nodiscard]] const QStringList& warnings() const noexcept {
    return warnings_;
  }

 private:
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
      window_view_ = own_window;
    } else if (auto* const item = qobject_cast<QQuickItem*>(created.get())) {
      window_ = std::make_unique<QQuickWindow>();
      window_->resize(static_cast<int>(item->width()),
                      static_cast<int>(item->height()));
      item->setParentItem(window_->contentItem());
      window_view_ = window_.get();
    } else {
      return std::unexpected{
          QStringLiteral("QuickHarness: the root is neither an Item nor a "
                         "Window")};
    }
    root_ = std::move(created);
    return root_.get();
  }

  static void append_node(QString& out, QAccessibleInterface* node, int depth) {
    if (node == nullptr or not node->isValid()) {
      return;
    }
    const QMetaEnum roles = QMetaEnum::fromType<QAccessible::Role>();
    const char* const role = roles.valueToKey(node->role());
    out += QString(depth * 2, u' ') +
           (role == nullptr ? QString::number(node->role())
                            : QString::fromLatin1(role)) +
           QStringLiteral(" \"") + node->text(QAccessible::Name) +
           QStringLiteral("\"\n");
    for (int i = 0; i < node->childCount(); ++i) {
      append_node(out, node->child(i), depth + 1);
    }
  }

  // Destroyed in reverse order: the root, the window made for an Item, the
  // engine, and last the warnings, which the engine may still report.
  QStringList warnings_;
  QQmlEngine engine_;
  std::unique_ptr<QQuickWindow> window_;
  std::unique_ptr<QObject> root_;
  QQuickWindow* window_view_ = nullptr;  // window_, or the root if a Window
};

}  // namespace mov::test
