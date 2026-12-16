// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_store.hpp"

#include <QThread>
#include <QtCore/QtGlobal>
#include <utility>

namespace mov::app {

SettingsStore::SettingsStore(view::UserSettings initial, QObject* parent)
    : QObject{parent}, current_{std::move(initial)} {}

SettingsStore::~SettingsStore() = default;

void SettingsStore::set(view::UserSettings next) {
  if (QThread::currentThread() != thread()) {
    qFatal("SettingsStore::set: on another thread than the store's");
  }
  if (next == current_) {
    return;
  }
  current_ = std::move(next);
  Q_EMIT changed();
}

}  // namespace mov::app
