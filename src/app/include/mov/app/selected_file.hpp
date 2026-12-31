// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <cstdint>
#include <optional>

#include "mov/view/add_form.hpp"

namespace mov::app {

class AddFileListModel;
struct AddFile;

/// The file that Add data's pane shows, one of AddFileListModel's
/// (docs/phase6-design.md §2.1): what it is, how it goes with it and, while it
/// needs options, its form. There is one as long as the list has a file.
///
/// The user chooses it (choose). Until then, and again once the file's options
/// are given (release), it is the first that needs options; without one, what
/// the user should see first.
///
/// The object for a kind of form (HwmOptions) reads form() and gives
/// change_form() the form with the user's entry: the file has the one copy.
///
/// Registered for QML by ui as the uncreatable type `SelectedFile`. GUI thread.
/// Not final: QML's registration derives from it.
class SelectedFile : public QObject {
  Q_OBJECT
  /// Its row of the list; -1 when the list is empty.
  Q_PROPERTY(int row READ row NOTIFY changed FINAL)
  /// Names it (AddFile::key), for what is asked of this file and no other; 0
  /// when the list is empty.
  Q_PROPERTY(quint64 fileKey READ fileKey NOTIFY changed FINAL)
  Q_PROPERTY(QString name READ name NOTIFY changed FINAL)
  /// As the list has them: AddFileListModel's roles of the same names.
  Q_PROPERTY(QString kind READ kind NOTIFY changed FINAL)
  /// What it holds, as far as its form knows: "112 stations · 337 times, 30 min
  /// apart"; empty when it does not.
  Q_PROPERTY(QString facts READ facts NOTIFY changed FINAL)
  Q_PROPERTY(QString statusText READ statusText NOTIFY changed FINAL)
  Q_PROPERTY(QString message READ message NOTIFY changed FINAL)
  Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
  /// A session names it, and it is not there or on another computer: AddData::
  /// lookInFolder and openAnyway.
  Q_PROPERTY(bool away READ away NOTIFY changed FINAL)
  Q_PROPERTY(bool elsewhere READ elsewhere NOTIFY changed FINAL)
  /// The pane shows its form, and whether AddData::add takes it.
  Q_PROPERTY(bool needsOptions READ needsOptions NOTIFY changed FINAL)
  Q_PROPERTY(bool complete READ complete NOTIFY changed FINAL)

 public:
  /// `files` must outlive the object.
  explicit SelectedFile(AddFileListModel& files, QObject* parent = nullptr);
  SelectedFile(const SelectedFile&) = delete;
  SelectedFile& operator=(const SelectedFile&) = delete;
  SelectedFile(SelectedFile&&) = delete;
  SelectedFile& operator=(SelectedFile&&) = delete;
  ~SelectedFile() override;

  /// The user chooses row `row`, which stays until its file goes.
  Q_INVOKABLE void choose(int row);
  /// Its options are given: the next file that needs some takes its place.
  void release();

  /// Names the file (AddFile::key); none when the list is empty.
  [[nodiscard]] std::optional<std::uint64_t> key() const noexcept {
    return key_;
  }
  [[nodiscard]] quint64 fileKey() const noexcept { return key_.value_or(0); }
  [[nodiscard]] int row() const;
  [[nodiscard]] QString name() const;
  [[nodiscard]] QString kind() const;
  [[nodiscard]] QString facts() const;
  [[nodiscard]] QString statusText() const;
  [[nodiscard]] QString message() const;
  [[nodiscard]] bool running() const;
  [[nodiscard]] bool away() const;
  [[nodiscard]] bool elsewhere() const;
  [[nodiscard]] bool needsOptions() const { return form() != nullptr; }
  [[nodiscard]] bool complete() const;

  /// Null when the list is empty.
  [[nodiscard]] const AddFile* file() const;
  /// What is asked of it; null when nothing is, or no longer.
  [[nodiscard]] const view::AddForm* form() const;
  /// Replaces its form, which it must have.
  void change_form(view::AddForm form);

 Q_SIGNALS:
  /// Another file, or any of the above of this one.
  void changed();

 private:
  /// What lets another file take its place.
  enum class Until : std::uint8_t {
    /// Any that the user should see before it.
    better_one,
    /// Only one that needs options.
    options_needed,
    /// None: the user chose it.
    gone,
  };

  [[nodiscard]] QString text(int role) const;
  /// The list changed: another file takes its place if one should, and
  /// changed() if anything did.
  void on_files_changed(int first, int last);
  /// The key of the file that it should be now.
  [[nodiscard]] std::optional<std::uint64_t> next() const;

  AddFileListModel& files_;
  std::optional<std::uint64_t> key_;
  Until until_ = Until::better_one;
};

}  // namespace mov::app
