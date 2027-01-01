// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/file_saver.hpp"

namespace mov::app {

class SessionCommands;

/// Whether the application may quit: while the session has changes that are not
/// saved, or an export is being saved, it asks first. The main window calls
/// requestQuit() each time it is to close, which every way to quit goes
/// through.
///
/// There is one question, whatever it is about. With changes in the session it
/// is SessionCommands' own, whose dialog also says that the export will be
/// cancelled (exporting()). With an export alone it is this one's (asking()).
///
/// An agreed quit goes round once more: quitAgreed, Shell.quitRequested,
/// Qt.quit(), which closes the window, which calls requestQuit() again; by then
/// nothing is left to ask about.
///
/// - An export told to stop has nothing left to save: no question.
/// - An export that ends while its question is open answers it. If the file was
///   saved with nothing to add, the application goes on to quit, as the user
///   asked. If it was not saved, or was saved with a remark (FileSaver::End),
///   the application stays open, for the export's toast to be read.
/// - The end of the login session is not held up by a question: login_ending().
///   Only a session that is being saved is waited for.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `QuitGuard`.
/// Not final: QML's registration derives from it.
class QuitGuard : public QObject {
  Q_OBJECT
  /// The question about the export alone is open.
  Q_PROPERTY(bool asking READ asking NOTIFY askingChanged FINAL)
  /// A quit cancels an export.
  Q_PROPERTY(bool exporting READ exporting NOTIFY exportingChanged FINAL)

 public:
  /// Each must outlive this.
  QuitGuard(FileSaver& saver, SessionCommands& session,
            QObject* parent = nullptr);
  QuitGuard(const QuitGuard&) = delete;
  QuitGuard& operator=(const QuitGuard&) = delete;
  QuitGuard(QuitGuard&&) = delete;
  QuitGuard& operator=(QuitGuard&&) = delete;
  ~QuitGuard() override;

  [[nodiscard]] bool asking() const noexcept { return asking_; }
  [[nodiscard]] bool exporting() const noexcept { return saver_.saving(); }

  /// The application is about to quit: whether it may. If not, a question is
  /// open, or the session is being saved: quitAgreed() says when it may.
  [[nodiscard]] Q_INVOKABLE bool requestQuit();
  /// The answers about the export. Without a question they do nothing, so a
  /// dialog may give keepSaving() however it closes.
  Q_INVOKABLE void keepSaving();
  /// Cancels the export: the file it was to replace stays as it was.
  Q_INVOKABLE void quitAnyway();

  /// The user logs out or the computer shuts down: cancels the export, and from
  /// now on a quit is not asked about. What is not saved is lost.
  void login_ending();
  /// It did not end: another application refused, or it was only asked what
  /// there is to save. The user is here, and a quit asks again.
  void login_goes_on();
  /// Between the two. The window then does not bring itself up when it may not
  /// close.
  [[nodiscard]] Q_INVOKABLE bool loginEnding() const noexcept {
    return login_ending_;
  }

 Q_SIGNALS:
  void askingChanged();
  void exportingChanged();
  /// Quit now: requestQuit() is true.
  void quitAgreed();

 private:
  void set_asking(bool asking);
  void on_save_ended(FileSaver::End end);
  void on_session_settled();

  FileSaver& saver_;
  SessionCommands& session_;
  bool asking_ = false;
  /// The user has read that the export under way will be cancelled, and has
  /// said to quit.
  bool export_may_go_ = false;
  bool login_ending_ = false;
};

}  // namespace mov::app
