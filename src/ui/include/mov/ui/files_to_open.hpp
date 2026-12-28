// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>

class QDir;
class QEvent;
class QGuiApplication;

namespace mov::app {
class AddData;
}  // namespace mov::app

namespace mov::ui {

/// The files named on the command line (`arguments`, the program's name
/// first), a relative path taken from `folder`. A word that starts with '-' is
/// an option, never a file. Whether a file is there is for Add data to say.
[[nodiscard]] QList<QUrl> files_named(const QStringList& arguments,
                                      const QDir& folder);

/// The files the system asks the application to open
/// (docs/phase6-design.md §6.6): those named at its start, as Linux and Windows
/// pass them, and those of a QFileOpenEvent, as macOS does, at the start or
/// while it runs. They are kept until there is somewhere to take them, since an
/// event may come before the window is there.
///
/// GUI thread.
class FilesToOpen : public QObject {
 public:
  /// Listens to `application`'s events from here on, so make it before the
  /// event loop runs.
  FilesToOpen(QGuiApplication& application, QList<QUrl> named_at_start);
  FilesToOpen(const FilesToOpen&) = delete;
  FilesToOpen& operator=(const FilesToOpen&) = delete;
  FilesToOpen(FilesToOpen&&) = delete;
  FilesToOpen& operator=(FilesToOpen&&) = delete;
  ~FilesToOpen() override;

  /// Hands the kept files to `add_data`, in the order they came, and each
  /// later one as it comes, until `add_data` is destroyed. Call it once the
  /// window is loaded, which shows Add data's dialog.
  void deliver_to(app::AddData& add_data);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  QList<QUrl> kept_;
  QPointer<app::AddData> add_data_;
};

}  // namespace mov::ui
