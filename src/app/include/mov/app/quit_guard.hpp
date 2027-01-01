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
/// - A log out or a shutdown asks the session's question as a quit does, but
///   not the export's: request_log_out(). The system has the last word: if it
///   ends the process before the answer, what is not saved is lost.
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
  /// The user logs out or the computer shuts down: whether this application
  /// lets it. As requestQuit(), but an export does not hold it up: it is
  /// cancelled, once the user has chosen to go if they are asked about the
  /// session. After Cancel the application goes on, and the export too.
  [[nodiscard]] bool request_log_out();
  /// The answers about the export. Without a question they do nothing, so a
  /// dialog may give keepSaving() however it closes.
  Q_INVOKABLE void keepSaving();
  /// Cancels the export: the file it was to replace stays as it was.
  Q_INVOKABLE void quitAnyway();

 Q_SIGNALS:
  void askingChanged();
  void exportingChanged();
  /// The answer was no. The window comes up, from wherever it is: the question
  /// is in it, or the toast of the save that is waited for.
  void quitHeld();
  /// Quit now: requestQuit() is true.
  void quitAgreed();

 private:
  void set_asking(bool asking);
  void on_save_ended(FileSaver::End end);
  void on_session_settled();

  FileSaver& saver_;
  SessionCommands& session_;
  bool asking_ = false;
  /// The quit that waits for the session cancels the export under way: the user
  /// has read so and has said to quit, or it is a log out.
  bool export_may_go_ = false;
};

}  // namespace mov::app
