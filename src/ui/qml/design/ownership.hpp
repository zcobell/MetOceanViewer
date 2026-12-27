// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

namespace mov::ui {

/// What QML cannot say: whose an object is that Qt made.
class Ownership : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_SINGLETON

 public:
  using QObject::QObject;

  /// `owner` deletes `orphan` with itself. An object that has a parent keeps
  /// it.
  // Not static: QML calls it on the singleton.
  // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
  Q_INVOKABLE void adopt(QObject* orphan, QObject* owner) const {
    if (orphan != nullptr and orphan->parent() == nullptr) {
      orphan->setParent(owner);
    }
  }
};

}  // namespace mov::ui
