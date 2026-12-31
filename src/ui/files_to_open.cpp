// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/files_to_open.hpp"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QWindow>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>

#include "mov/app/add_data.hpp"
#include "mov/app/to_list.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] bool is_option(const QString& word) {
  return word.startsWith(u'-');
}

/// The command line's words without the program's name: those that may be
/// options, and those after "--", which are not.
struct Words {
  std::span<const QString> before;
  std::span<const QString> after;
};

[[nodiscard]] Words words_of(const QStringList& arguments) {
  const std::span<const QString> all{arguments};
  const auto words = all.subspan(std::min<std::size_t>(1, all.size()));
  const auto end = std::ranges::find(words, QStringLiteral("--"));
  return {.before = {words.begin(), end},
          .after = {std::ranges::next(end, 1, words.end()), words.end()}};
}

/// The one path of `file`, by whatever name of a folder it was reached; of a
/// file that is not there, the path as it was given.
[[nodiscard]] QString path_of(const QUrl& file) {
  const QString path = file.toLocalFile();
  const QString real = QFileInfo{path}.canonicalFilePath();
  return real.isEmpty() ? QDir::cleanPath(path) : real;
}

/// As Main.qml's onClosing does for its question.
void bring_up(QWindow& window) {
  if (window.visibility() == QWindow::Minimized) {
    window.showNormal();
  }
  window.raise();
  window.requestActivate();
}

}  // namespace

QList<QUrl> files_named(const QStringList& arguments, const QDir& folder) {
  const Words words = words_of(arguments);
  QStringList paths =
      app::to_list(words.before | std::views::filter(std::not_fn(is_option)));
  std::ranges::copy(words.after, std::back_inserter(paths));
  return app::to_list(
      paths | std::views::filter(std::not_fn(&QString::isEmpty)) |
      std::views::transform([&folder](const QString& path) {
        return QUrl::fromLocalFile(folder.absoluteFilePath(path));
      }));
}

QStringList options_in(const QStringList& arguments) {
  return app::to_list(words_of(arguments).before |
                      std::views::filter(is_option));
}

FilesToOpen::FilesToOpen(QGuiApplication& application,
                         const QStringList& arguments, const QDir& folder)
    : kept_{files_named(arguments, folder)},
      named_again_{app::to_list(
          kept_ | std::views::filter([&arguments](const QUrl& f) {
            return not arguments.contains(QDir::cleanPath(f.toLocalFile()));
          }) |
          std::views::transform(path_of))} {
  application.installEventFilter(this);
}

FilesToOpen::~FilesToOpen() = default;

void FilesToOpen::deliver_to(app::AddData& add_data, QWindow& window) {
  add_data_ = &add_data;
  window_ = &window;
  add_data.addFiles(std::exchange(kept_, {}));
}

bool FilesToOpen::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::FileOpen) {
    return QObject::eventFilter(watched, event);
  }
  const QUrl file = dynamic_cast<const QFileOpenEvent&>(*event).url();
  if (named_again_.removeOne(path_of(file))) {
    return true;
  }
  if (not add_data_) {
    kept_.push_back(file);
    return true;
  }
  add_data_->addFiles({file});
  if (window_) {
    bring_up(*window_);
  }
  return true;
}

}  // namespace mov::ui
