// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/quit_guard.hpp"

#include <QObject>
#include <utility>

#include "mov/app/file_saver.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

QuitGuard::QuitGuard(FileSaver& saver, SessionCommands& session,
                     TimerSource& timers, QObject* parent)
    : QObject{parent},
      saver_{saver},
      session_{session},
      login_ends_{timers.make_timer([] {})} {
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
  if (login_ends_->active()) {
    return true;
  }
  export_may_go_ = false;  // of a quit before, which came to nothing
  if (not session_.may_quit()) {
    set_asking(false);
    return false;
  }
  set_asking(saver_.saving());
  return not asking_;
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

void QuitGuard::end_login() {
  saver_.cancel();
  login_ends_->start(login_end_lasts);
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
