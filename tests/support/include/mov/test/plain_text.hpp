// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The run-time half of decision S10 (docs/gui-design.md §3.3): every text
// item on screen shows plain text. The qml_plain_text gate reads the QML we
// write; this walks the items QML made, so it also sees the text inside a
// control we did not write (a Basic Dialog's title, a Basic Button's
// label), which Qt Quick shows as AutoText: markup it detects is rendered.

#include <QList>
#include <QMetaEnum>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QString>
#include <QStringList>
#include <utility>

namespace mov::test {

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

/// The name `item`'s TextFormat enum gives its textFormat, or null if it
/// has no such enum.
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
/// rich, so its plain text is asked for.
inline QString shown_text(QQuickItem& item) {
  QString text = item.property("text").toString();
  if (item.inherits("QQuickTextEdit")) {
    static_cast<void>(QMetaObject::invokeMethod(
        &item, "getText", Q_RETURN_ARG(QString, text), Q_ARG(int, 0),
        Q_ARG(int, item.property("length").toInt())));
  }
  return text;
}

}  // namespace detail

/// The text items (QQuickText, QQuickTextEdit and their subclasses: Text,
/// TextEdit, Label, TextArea, the text inside Basic controls) whose
/// textFormat is not PlainText, among `window`'s visual tree and `root`'s
/// QObject descendants (a closed popup's content is not in the visual
/// tree). One line each, in depth-first order:
///
///     <class> "<text>" <format> in <class of its parent item>
[[nodiscard]] inline QStringList non_plain_text_items(
    const QQuickWindow& window, const QObject& root) {
  QSet<QQuickItem*> seen;
  QList<QQuickItem*> items;
  // An Item root is in the window's tree; a Window root is the window.
  detail::collect_items(*window.contentItem(), seen, items);
  for (QQuickItem* const item : root.findChildren<QQuickItem*>()) {
    detail::collect_items(*item, seen, items);
  }
  QStringList found;
  for (QQuickItem* const item : std::as_const(items)) {
    if (not item->inherits("QQuickText") and
        not item->inherits("QQuickTextEdit")) {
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
                                       : detail::cpp_class_name(*parent)));
  }
  return found;
}

}  // namespace mov::test
