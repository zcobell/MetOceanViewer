// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/quit_guard.hpp"

#include <QObject>
#include <utility>

#include "mov/app/file_saver.hpp"
#include "mov/app/session_commands.hpp"

namespace mov::app {

QuitGuard::QuitGuard(FileSaver& saver, SessionCommands& session,
                     QObject* parent)
    : QObject{parent}, saver_{saver}, session_{session} {
  connect(&saver, &FileSaver::ended, this, &QuitGuard::on_save_ended);
  connect(&saver, &FileSaver::savingChanged, this,
          &QuitGuard::exportingChanged);
  connect(&session, &SessionCommands::quitAnswered, this,
          [this] { export_may_go_ = saver_.saving(); });
  connect(&session, &SessionCommands::quitReady, this,
          &QuitGuard::on_session_settled);
}

QuitGuard::~QuitGuard() = default;

bool QuitGuard::requestQuit() {
  export_may_go_ = false;  // of a quit before, which came to nothing
  const bool session_may_go = session_.request_quit();
  set_asking(session_may_go and saver_.saving());
  if (session_may_go and not asking_) {
    return true;
  }
  Q_EMIT quitHeld();
  return false;
}

bool QuitGuard::request_log_out() {
  set_asking(false);
  if (session_.request_quit()) {
    saver_.cancel();
    return true;
  }
  export_may_go_ = saver_.saving();
  Q_EMIT quitHeld();
  return false;
}

void QuitGuard::on_session_settled() {
  if (std::exchange(export_may_go_, false)) {
    saver_.cancel();
  }
  if (requestQuit()) {  // else it asks about an export
    Q_EMIT quitAgreed();
  }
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
  export_may_go_ = false;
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
