// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/export.hpp"

namespace mov::app {

/// Whether the application may quit (decision 129): while an export is being
/// saved it asks first. The main window calls requestQuit() each time it is to
/// close, which every way to quit goes through; the Shell's dialog shows the
/// question while asking().
///
/// An agreed quit goes round once more: quitAgreed, Shell.quitRequested,
/// Qt.quit(), which closes the window, which calls requestQuit() again; by then
/// nothing is left to ask about.
///
/// - An export told to stop has nothing left to save: no question. So a quit
///   that was agreed to needs no state of its own, and neither does the end of
///   the session, where ui cancels the export (mov/ui/session_end.hpp).
/// - An export that ends while the question is open answers it. If the file was
///   saved with nothing to add, the application goes on to quit, as the user
///   asked. If it was not saved, or was saved with a remark (Export::End), the
///   application stays open, for the export's toast to be read.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `QuitGuard`.
/// Not final: QML's registration derives from it.
class QuitGuard : public QObject {
  Q_OBJECT
  /// The question is open.
  Q_PROPERTY(bool asking READ asking NOTIFY askingChanged FINAL)

 public:
  /// `exporter` must outlive it.
  explicit QuitGuard(Export& exporter, QObject* parent = nullptr);

  [[nodiscard]] bool asking() const noexcept { return asking_; }

  /// The application is about to quit: whether it may. If not, this has opened
  /// the question.
  [[nodiscard]] Q_INVOKABLE bool requestQuit();
  /// The answers. Without a question they do nothing, so a dialog may give
  /// keepSaving() however it closes.
  Q_INVOKABLE void keepSaving();
  /// Cancels the export: the file it was to replace stays as it was.
  Q_INVOKABLE void quitAnyway();

 Q_SIGNALS:
  void askingChanged();
  /// Quit now: requestQuit() is true.
  void quitAgreed();

 private:
  void set_asking(bool asking);
  void on_export_ended(Export::End end);

  Export& exporter_;
  bool asking_ = false;
};

}  // namespace mov::app
