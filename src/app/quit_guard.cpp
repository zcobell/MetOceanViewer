// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/quit_guard.hpp"

#include <QObject>

#include "mov/app/export.hpp"

namespace mov::app {

QuitGuard::QuitGuard(Export& exporter, QObject* parent)
    : QObject{parent}, exporter_{exporter} {
  connect(&exporter, &Export::ended, this, &QuitGuard::on_export_ended);
}

bool QuitGuard::requestQuit() {
  if (not exporter_.saving()) {
    return true;
  }
  set_asking(true);
  return false;
}

void QuitGuard::keepSaving() { set_asking(false); }

void QuitGuard::quitAnyway() {
  if (not asking_) {
    return;
  }
  set_asking(false);
  exporter_.cancel();
  Q_EMIT quitAgreed();
}

void QuitGuard::on_export_ended(Export::End end) {
  if (not asking_) {
    return;
  }
  set_asking(false);
  if (end == Export::End::Saved) {
    Q_EMIT quitAgreed();
  }
}

void QuitGuard::set_asking(bool asking) {
  if (asking_ != asking) {
    asking_ = asking;
    Q_EMIT askingChanged();
  }
}

}  // namespace mov::app
