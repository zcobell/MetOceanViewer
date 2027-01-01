// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/quit_guard.hpp"

#include <QObject>

#include "mov/app/file_saver.hpp"

namespace mov::app {

QuitGuard::QuitGuard(FileSaver& saver, QObject* parent)
    : QObject{parent}, saver_{saver} {
  connect(&saver, &FileSaver::ended, this, &QuitGuard::on_save_ended);
}

bool QuitGuard::requestQuit() {
  if (not saver_.saving()) {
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
  saver_.cancel();
  Q_EMIT quitAgreed();
}

void QuitGuard::on_save_ended(FileSaver::End end) {
  if (not asking_) {
    return;
  }
  set_asking(false);
  if (end == FileSaver::End::Saved) {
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
