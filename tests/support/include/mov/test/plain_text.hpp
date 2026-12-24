// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The run-time half of decision S10 (docs/gui-design.md §3.3): every text
// item on screen shows plain text. The qml_plain_text gate reads the QML we
// write; this walks the items QML made, so it also sees the text inside a
// control we did not write (a Basic Dialog's title, a Basic Button's
// label), which Qt Quick shows as AutoText: markup it detects is rendered.
//
// Does not cover:
//   - Items not created yet. It is a snapshot: a Loader that has not
//     loaded, a delegate not instantiated, a popup's content made on first
//     open. A test of a control that makes text lazily (a popup, a menu, a
//     list) opens or fills it before the check runs.
//   - Objects only the engine holds, apart from the attached ToolTip's
//     shared instance, which it looks up by name (the qml_plain_text gate
//     also rejects the attached ToolTip). A popup is found through the
//     item it is declared in, wherever that item came from (a delegate, an
//     item made in JavaScript) and wherever the popup shows (the overlay,
//     a window of its own), so only a popup whose QObject parent is no
//     item it reaches is missed.
//   - The empty text items Qt Graphs' axis renderer makes for every
//     GraphsView, its axes hidden or not (docs/chart-design.md §2.4, P7).
//     With a text in one, it is reported like any other.
//   - Anything outside a test: QuickHarness runs it when it is destroyed,
//     and the main window's GUI test runs it once; the shipped application
//     does not.

#include <QList>
#include <QMetaEnum>
#include <QMetaObject>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <utility>

namespace mov::test {

/// Whether `object` is a text item that has a textFormat: a QQuickText or a
/// QQuickTextEdit, or a subclass (Text, TextEdit, Label, TextArea). Not a
/// QQuickTextInput (TextInput, TextField): it has no textFormat and shows
/// what it holds as typed.
[[nodiscard]] inline bool is_text_item(const QObject& object) {
  return object.inherits("QQuickText") or object.inherits("QQuickTextEdit");
}

namespace detail {

/// The C++ class of `object`: its own, or for a type declared in QML
/// (TextLabel_QMLTYPE_3) the first C++ class it derives from.
inline QString cpp_class_name(const QObject& object) {
  const QMetaObject* meta = object.metaObject();
  while (meta->superClass() != nullptr and
         QString::fromLatin1(meta->className()).contains(u"_QML")) {
    meta = meta->superClass();
  }
  return QString::fromLatin1(meta->className());
}

/// `item` and its visual descendants, depth first, each once.
inline void collect_items(QQuickItem& item, QSet<QQuickItem*>& seen,
                          QList<QQuickItem*>& items) {
  if (seen.contains(&item)) {
    return;
  }
  seen.insert(&item);
  items.push_back(&item);
  for (QQuickItem* const child : item.childItems()) {
    collect_items(*child, seen, items);
  }
}

/// The items of `popup` (a QQuickPopup), shown or not: its own item, which
/// holds its background and content, and its QObject descendants.
inline void collect_popup(const QObject& popup, QSet<QQuickItem*>& seen,
                          QList<QQuickItem*>& items) {
  if (auto* const content =
          popup.property("contentItem").value<QQuickItem*>()) {
    QQuickItem* const popup_item = content->parentItem();
    collect_items(popup_item != nullptr ? *popup_item : *content, seen, items);
  }
  for (QQuickItem* const item : popup.findChildren<QQuickItem*>()) {
    collect_items(*item, seen, items);
  }
}

/// The popups declared in `items` (their direct QObject children), and in
/// the items those add, until none is new. A closed popup's item is in no
/// window's tree, and one declared in a delegate is no QObject descendant
/// of the loaded component.
inline void collect_popups_of(QSet<QQuickItem*>& seen,
                              QList<QQuickItem*>& items) {
  // `items` grows as popups are collected: indexed, not iterated.
  for (qsizetype i = 0; i < items.size(); ++i) {
    for (const QObject* const child : items.at(i)->children()) {
      if (child->inherits("QQuickPopup")) {
        collect_popup(*child, seen, items);
      }
    }
  }
}

/// The items of the attached ToolTip's shared instance, which the engine
/// of `root` keeps (as the property _q_QQuickToolTip) once anything has
/// used the attached ToolTip, outside every window and object tree.
inline void collect_shared_tool_tip(const QObject& root,
                                    QSet<QQuickItem*>& seen,
                                    QList<QQuickItem*>& items) {
  const QQmlEngine* const engine = qmlEngine(&root);
  if (engine == nullptr) {
    return;
  }
  if (const QObject* const tip =
          engine->property("_q_QQuickToolTip").value<QObject*>()) {
    collect_popup(*tip, seen, items);
  }
}

/// Whether `item` is one of the texts of Qt Graphs' axis renderer (titles and
/// a pool of labels), with nothing in it, as hidden axes leave them.
inline bool is_empty_graphs_text(const QQuickItem& item) {
  const QQuickItem* const parent = item.parentItem();
  return parent != nullptr and
         qstrcmp(parent->metaObject()->className(), "AxisRenderer") == 0 and
         item.property("text").toString().isEmpty();
}

/// The name `item`'s TextFormat enum gives its textFormat, or null if it
/// has no such enum or the value is none of the enum's.
inline const char* text_format_key(const QQuickItem& item) {
  const QMetaObject& meta = *item.metaObject();
  const int index = meta.indexOfEnumerator("TextFormat");
  if (index < 0) {
    return nullptr;
  }
  return meta.enumerator(index).valueToKey(
      item.property("textFormat").toULongLong());
}

/// The characters `item` shows: a TextEdit's `text` is HTML once it is
/// rich, so its plain text is asked for, and marked if that fails.
inline QString shown_text(QQuickItem& item) {
  QString text = item.property("text").toString();
  if (item.inherits("QQuickTextEdit") and
      not QMetaObject::invokeMethod(
          &item, "getText", Q_RETURN_ARG(QString, text), Q_ARG(int, 0),
          Q_ARG(int, item.property("length").toInt()))) {
    return QStringLiteral("(getText failed) ") + text;
  }
  return text;
}

/// Where `item` comes from: its objectName if it has one, and the QML file
/// it was created in, if any. Empty when neither is known.
inline QString origin(const QQuickItem& item) {
  QStringList parts;
  if (not item.objectName().isEmpty()) {
    parts.push_back(QStringLiteral("named \"") + item.objectName() + u'"');
  }
  if (const QQmlContext* const context = qmlContext(&item)) {
    const QString file = context->baseUrl().fileName();
    if (not file.isEmpty()) {
      parts.push_back(QStringLiteral("from ") + file);
    }
  }
  return parts.isEmpty()
             ? QString{}
             : QStringLiteral(" (") + parts.join(QStringLiteral(", ")) + u')';
}

}  // namespace detail

/// The text items (is_text_item: Text, TextEdit, Label, TextArea, the text
/// inside Basic controls) whose textFormat is not PlainText, among
/// `window`'s visual tree, `root`'s QObject descendants (a closed popup's
/// content is not in the visual tree), the attached ToolTip's shared
/// instance, and the popups declared in any of their items. One line
/// each, in the order found (depth first within each of those):
///
///     <class> "<text>" <format> in <class of its parent item>[ (named
///     "<objectName>", from <QML file>)]
[[nodiscard]] inline QStringList non_plain_text_items(
    const QQuickWindow& window, const QObject& root) {
  QSet<QQuickItem*> seen;
  QList<QQuickItem*> items;
  // An Item root is in the window's tree; a Window root is the window.
  detail::collect_items(*window.contentItem(), seen, items);
  for (QQuickItem* const item : root.findChildren<QQuickItem*>()) {
    detail::collect_items(*item, seen, items);
  }
  detail::collect_shared_tool_tip(root, seen, items);
  detail::collect_popups_of(seen, items);
  QStringList found;
  for (QQuickItem* const item : std::as_const(items)) {
    if (not is_text_item(*item) or detail::is_empty_graphs_text(*item)) {
      continue;
    }
    const char* const format = detail::text_format_key(*item);
    if (format != nullptr and qstrcmp(format, "PlainText") == 0) {
      continue;
    }
    const QQuickItem* const parent = item->parentItem();
    found.push_back(detail::cpp_class_name(*item) + QStringLiteral(" \"") +
                    detail::shown_text(*item) + QStringLiteral("\" ") +
                    (format == nullptr ? QStringLiteral("?")
                                       : QString::fromLatin1(format)) +
                    QStringLiteral(" in ") +
                    (parent == nullptr ? QStringLiteral("no parent item")
                                       : detail::cpp_class_name(*parent)) +
                    detail::origin(*item));
  }
  return found;
}

}  // namespace mov::test
