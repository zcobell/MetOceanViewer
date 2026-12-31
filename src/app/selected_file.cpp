// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selected_file.hpp"

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/add_data.hpp"
#include "mov/app/run_words.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool needs_options(const AddFile& file) {
  return file.status == view::AddStatus::needs_options;
}

/// It ended in a way that the user should see.
[[nodiscard]] bool needs_the_user(const AddFile& file) {
  return view::needs_dialog(
      {.status = file.status, .warnings = file.warning_count()});
}

constexpr int every_row = std::numeric_limits<int>::max();

}  // namespace

SelectedFile::SelectedFile(AddFileListModel& files, QObject* parent)
    : QObject{parent}, files_{files} {
  QObject::connect(&files_, &QAbstractItemModel::dataChanged, this,
                   [this](const QModelIndex& first, const QModelIndex& last) {
                     on_files_changed(first.row(), last.row());
                   });
  // Rows moved: its own may be another.
  QObject::connect(&files_, &QAbstractItemModel::rowsInserted, this,
                   [this] { on_files_changed(0, every_row); });
  QObject::connect(&files_, &QAbstractItemModel::rowsRemoved, this,
                   [this] { on_files_changed(0, every_row); });
}

SelectedFile::~SelectedFile() = default;

const AddFile* SelectedFile::file() const {
  return key_ ? std::as_const(files_).find(*key_) : nullptr;
}

std::optional<std::uint64_t> SelectedFile::next() const {
  const auto& files = files_.files();
  const AddFile* const now = file();
  if (now != nullptr and (until_ == Until::gone or needs_options(*now))) {
    return key_;
  }
  if (const auto asking = std::ranges::find_if(files, needs_options);
      asking != files.end()) {
    return asking->key;
  }
  if (now != nullptr and until_ == Until::options_needed) {
    return key_;
  }
  if (const auto told = std::ranges::find_if(files, needs_the_user);
      told != files.end()) {
    return told->key;
  }
  if (now != nullptr) {
    return key_;
  }
  return files.empty() ? std::nullopt : std::optional{files.front().key};
}

void SelectedFile::on_files_changed(int first, int last) {
  if (file() == nullptr) {
    until_ = Until::better_one;  // whoever chose it, it is gone
  }
  const auto to = next();
  const bool moves = std::exchange(key_, to) != to;
  const int now = row();
  if (moves or (first <= now and now <= last)) {
    Q_EMIT changed();
  }
}

void SelectedFile::choose(int row) {
  if (row < 0 or row >= files_.rowCount({})) {
    return;
  }
  key_ = files_.files()[static_cast<std::size_t>(row)].key;
  until_ = Until::gone;
  Q_EMIT changed();
}

void SelectedFile::release() {
  until_ = Until::options_needed;
  on_files_changed(0, every_row);
}

int SelectedFile::row() const {
  return key_ ? files_.row_of(*key_).value_or(-1) : -1;
}

QString SelectedFile::text(int role) const {
  return files_.data(files_.index(row()), role).toString();
}
QString SelectedFile::name() const { return text(AddFileListModel::NameRole); }
QString SelectedFile::kind() const { return text(AddFileListModel::KindRole); }
QString SelectedFile::facts() const {
  const view::AddForm* const asked = form();
  return asked == nullptr
             ? QString{}
             : std::visit(core::Overloaded{
                              [](const view::HwmForm&) { return QString{}; },
                              [](const view::RunForm& run) {
                                return run_words::facts(run);
                              }},
                          *asked);
}
QString SelectedFile::statusText() const {
  return text(AddFileListModel::StatusTextRole);
}
QString SelectedFile::message() const {
  return text(AddFileListModel::MessageRole);
}
bool SelectedFile::away() const {
  const AddFile* const now = file();
  return now != nullptr and now->away();
}
bool SelectedFile::elsewhere() const {
  const AddFile* const now = file();
  return now != nullptr and now->status == view::AddStatus::elsewhere;
}
bool SelectedFile::running() const {
  return files_.data(files_.index(row()), AddFileListModel::RunningRole)
      .toBool();
}

const view::AddForm* SelectedFile::form() const {
  const AddFile* const now = file();
  return now != nullptr and needs_options(*now) and now->form ? &*now->form
                                                              : nullptr;
}

bool SelectedFile::complete() const {
  const view::AddForm* const asked = form();
  return asked != nullptr and
         view::state_of(*asked) == view::FormState::complete;
}

void SelectedFile::change_form(view::AddForm form) {
  AddFile* const now = key_ ? files_.find(*key_) : nullptr;
  if (now == nullptr or now->form == form) {
    return;
  }
  now->form = std::move(form);
  files_.changed(now->key);
}

}  // namespace mov::app
