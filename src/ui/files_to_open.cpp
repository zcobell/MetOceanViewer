// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/files_to_open.hpp"

#include <QDir>
#include <QEvent>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <ranges>
#include <utility>

#include "mov/app/add_data.hpp"
#include "mov/app/to_list.hpp"

namespace mov::ui {

QList<QUrl> files_named(const QStringList& arguments, const QDir& folder) {
  return app::to_list(arguments | std::views::drop(1) |
                      std::views::filter([](const QString& word) {
                        return not word.isEmpty() and not word.startsWith(u'-');
                      }) |
                      std::views::transform([&folder](const QString& path) {
                        return QUrl::fromLocalFile(
                            folder.absoluteFilePath(path));
                      }));
}

FilesToOpen::FilesToOpen(QGuiApplication& application,
                         QList<QUrl> named_at_start)
    : kept_{std::move(named_at_start)} {
  application.installEventFilter(this);
}

FilesToOpen::~FilesToOpen() = default;

void FilesToOpen::deliver_to(app::AddData& add_data) {
  add_data_ = &add_data;
  add_data.addFiles(std::exchange(kept_, {}));
}

bool FilesToOpen::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::FileOpen) {
    return QObject::eventFilter(watched, event);
  }
  const QUrl file = dynamic_cast<const QFileOpenEvent&>(*event).url();
  if (add_data_) {
    add_data_->addFiles({file});
  } else {
    kept_.push_back(file);
  }
  return true;
}

}  // namespace mov::ui
