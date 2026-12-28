// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>
#include <QWindow>

class QDir;
class QEvent;
class QGuiApplication;

namespace mov::app {
class AddData;
}  // namespace mov::app

namespace mov::ui {

/// The files named on the command line (`arguments`, the program's name
/// first), a relative path taken from `folder`. A word that starts with '-' is
/// an option, up to the word "--", which ends the options and names nothing.
/// Whether a file is there is for Add data to say.
[[nodiscard]] QList<QUrl> files_named(const QStringList& arguments,
                                      const QDir& folder);

/// The options among `arguments`, as Qt left them. The application has none
/// but the self-test's (self_test_mode), so each is a mistake to tell of.
[[nodiscard]] QStringList options_in(const QStringList& arguments);

/// The files the system asks the application to open
/// (docs/phase6-design.md §6.6): those named at its start, as Linux and Windows
/// pass them, and those of a QFileOpenEvent, as macOS does, at the start or
/// while it runs. They are kept until there is somewhere to take them, since an
/// event may come before the window is there.
///
/// macOS also sends an event for each file named on the command line, its path
/// made absolute. Qt drops those whose path is there word for word
/// (QCocoaApplicationDelegate, application:openFiles:); of the others, one
/// event for each word is dropped here.
///
/// GUI thread.
class FilesToOpen : public QObject {
 public:
  /// Listens to `application`'s events from here on, so make it before the
  /// event loop runs. The files named at the start are those of files_named.
  FilesToOpen(QGuiApplication& application, const QStringList& arguments,
              const QDir& folder);
  FilesToOpen(const FilesToOpen&) = delete;
  FilesToOpen& operator=(const FilesToOpen&) = delete;
  FilesToOpen(FilesToOpen&&) = delete;
  FilesToOpen& operator=(FilesToOpen&&) = delete;
  ~FilesToOpen() override;

  /// Hands the kept files to `add_data`, in the order they came, and each
  /// later one as it comes, until `add_data` is destroyed. A later one also
  /// brings `window` up, which may be minimized or behind others.
  ///
  /// `window` must be loaded: its dialog opens on AddData's signal, so one
  /// that is loaded after the signal shows nothing of a refused file.
  void deliver_to(app::AddData& add_data, QWindow& window);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  QList<QUrl> kept_;
  /// The absolute paths macOS is still to name a second time.
  QStringList named_again_;
  QPointer<app::AddData> add_data_;
  QPointer<QWindow> window_;
};

}  // namespace mov::ui
