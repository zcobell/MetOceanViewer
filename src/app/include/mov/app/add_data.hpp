// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "mov/app/read_error.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/add_data.hpp"

namespace mov::app {

class NetcdfQueue;
class NotificationListModel;
class ProjectLayerListModel;

/// A file of Add data's list, as AddData follows it.
struct AddFile {
  /// Names the file across changes of the list (rows come and go).
  std::uint64_t key;
  /// Its name, as the list shows it ("gauges.imeds").
  QString name;
  QString path;
  view::AddStatus status;
  /// What detection found; none before, and for a folder.
  std::optional<io::FileType> kind;
  /// Why it was not added, or its read's warnings: the line under the
  /// status. Empty for none.
  QString message;
  std::size_t warnings;
  /// It came while the dialog was closed: it belongs to the batch that is
  /// added silently, unless a file of it needs the dialog (decision 55).
  bool silent;
  /// Counts its stages (detection, read, build): a stage's result lands
  /// only while it is the current one, so a cancelled stage's is dropped.
  std::uint64_t stage;
  /// Stops its task on the netCDF queue (detection or read).
  providers::TaskStop queued_stop;
  /// Stops its IMEDS read on the pool (polled by the reader).
  std::shared_ptr<std::atomic<bool>> pool_stop;
  /// Watches the running stage's future (its start and end); none when
  /// no stage runs.
  std::unique_ptr<QObject> watcher;
};

/// The files of Add data's dialog (docs/gui-design.md §4.9), in the order
/// they came. AddData changes it; QML reads it and asks AddData. GUI
/// thread. Registered for QML by ui as the uncreatable type
/// `AddFileListModel`. Not final: QML's registration derives from it.
class AddFileListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  /// view::AddStatus, as QML names it (`AddFileListModel.Reading`).
  enum class Status : std::uint8_t {
    Queued,
    Detecting,
    Reading,
    Added,
    Later,
    Unreadable,
    Folder,
    Cancelled,
  };
  Q_ENUM(Status)

  enum Role : int {
    NameRole = Qt::UserRole + 1,
    /// The kind's label ("IMEDS"); empty before detection.
    KindRole,
    /// The Status.
    StatusRole,
    /// "Reading…", "Added · 12 stations", "Can't be read", ...
    StatusTextRole,
    /// The reason or the warnings, under the status; empty for none.
    MessageRole,
    /// Work is under way (Cancel applies).
    PendingRole,
  };

  explicit AddFileListModel(QObject* parent = nullptr);
  AddFileListModel(const AddFileListModel&) = delete;
  AddFileListModel& operator=(const AddFileListModel&) = delete;
  AddFileListModel(AddFileListModel&&) = delete;
  AddFileListModel& operator=(AddFileListModel&&) = delete;
  ~AddFileListModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  [[nodiscard]] const std::vector<AddFile>& files() const noexcept {
    return files_;
  }
  /// The file `key`, or null.
  [[nodiscard]] AddFile* find(std::uint64_t key) noexcept;
  /// The row of file `key`, or none.
  [[nodiscard]] std::optional<int> row_of(std::uint64_t key) const noexcept;

  void append(AddFile file);
  /// File `key` changed: its row is redrawn.
  void changed(std::uint64_t key);
  /// Removes the files `remove` accepts.
  template <class Pred>
  void remove_if(Pred remove) {
    for (int row = static_cast<int>(files_.size()) - 1; row >= 0; --row) {
      if (remove(files_[static_cast<std::size_t>(row)])) {
        beginRemoveRows({}, row, row);
        files_.erase(files_.begin() + row);
        endRemoveRows();
      }
    }
  }

 private:
  std::vector<AddFile> files_;
};

/// Add data (docs/gui-design.md §4.9; decisions 55, 74, 83): the files a
/// user drops or chooses become project layers.
///
/// - addFiles() takes local files only; a folder is listed as refused
///   (decision 83). Each file is detected on the netCDF queue ahead of
///   every read (io::detect_file), then routed by view::file_kind: a
///   station netCDF file is read on the queue, an IMEDS file on the pool,
///   the kinds of Phase 6 and the unreadable ones are listed with the
///   reason. A read becomes a layer on the pool (build_project_layer) and
///   joins ProjectLayerListModel.
/// - Each file shows its own status: queued, then running (detecting,
///   reading), then where it ended. cancel(row) stops it at once while it
///   waits for the queue, and at its reader's next stop poll while it is
///   read (detection reads a few attributes and is not polled: its result
///   is dropped).
/// - Decision 55: files added while the dialog is closed form a batch.
///   When it ends with every file added without a warning (or cancelled),
///   a success toast says so and the dialog stays closed; as soon as one
///   needs the dialog (a warning, a kind not read, an error, a folder),
///   the dialog opens with the list. With the dialog open, new files join
///   its list. Closing it lets the files that ended go; those under way
///   go on, as a batch.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `AddData`.
/// Not final: QML's registration derives from it.
class AddData : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::AddFileListModel* files READ files CONSTANT FINAL)
  /// The dialog shows the list: set by openDialog() and by a batch that
  /// needs it; closeDialog() ends it.
  Q_PROPERTY(bool dialogOpen READ dialogOpen NOTIFY dialogOpenChanged FINAL)
  /// The files under way.
  Q_PROPERTY(int pendingCount READ pendingCount NOTIFY filesChanged FINAL)
  /// The files added, and those that need the user (for the footer).
  Q_PROPERTY(int addedCount READ addedCount NOTIFY filesChanged FINAL)
  Q_PROPERTY(int problemCount READ problemCount NOTIFY filesChanged FINAL)

 public:
  /// Each must outlive the object.
  AddData(NetcdfQueue& queue, ProjectLayerListModel& projects,
          NotificationListModel& toasts, QObject* parent = nullptr);
  AddData(const AddData&) = delete;
  AddData& operator=(const AddData&) = delete;
  AddData(AddData&&) = delete;
  AddData& operator=(AddData&&) = delete;
  /// Stops every file's work (the queue's and the pool's); the results
  /// that still come are dropped with this object.
  ~AddData() override;

  /// Whether a drag carrying `urls` is taken: at least one local file
  /// (QUrl::isLocalFile). A drag with none is refused at drag-enter.
  [[nodiscard]] Q_INVOKABLE static bool accepts(const QList<QUrl>& urls);
  /// Adds every local file of `urls`; other URLs are ignored.
  Q_INVOKABLE void addFiles(const QList<QUrl>& urls);
  /// Stops row `row`'s file, if it is under way.
  Q_INVOKABLE void cancel(int row);
  Q_INVOKABLE void openDialog();
  Q_INVOKABLE void closeDialog();

  [[nodiscard]] AddFileListModel* files() noexcept { return &files_; }
  [[nodiscard]] bool dialogOpen() const noexcept { return dialog_open_; }
  [[nodiscard]] int pendingCount() const;
  [[nodiscard]] int addedCount() const;
  [[nodiscard]] int problemCount() const;

 Q_SIGNALS:
  void dialogOpenChanged();
  /// A file's status changed, or files came or went.
  void filesChanged();

 private:
  /// What a read gives, whatever the reader: the table and its warnings.
  struct TableRead {
    std::shared_ptr<const core::StationTable> table;
    std::vector<io::Warning> warnings;
    /// What detection found, which named the reader.
    io::FileType kind;
  };

  void detect(std::uint64_t key);
  void on_detected(std::uint64_t key,
                   const QueuedRead<io::FileDetection>& detected);
  void read_netcdf(std::uint64_t key, io::FileType kind);
  void read_text(std::uint64_t key, io::FileType kind);
  void on_read(std::uint64_t key, QueuedRead<TableRead> read);
  /// Ends file `key` with `status`, `message` and `warnings`.
  void finish(std::uint64_t key, view::AddStatus status, QString message,
              std::size_t warnings = 0);
  void set_status(AddFile& file, view::AddStatus status);
  /// Opens the dialog for the batch, or ends the batch with its toast
  /// (decision 55).
  void settle_batch();
  void set_dialog_open(bool open);

  NetcdfQueue& queue_;
  ProjectLayerListModel& projects_;
  NotificationListModel& toasts_;
  AddFileListModel files_;
  bool dialog_open_ = false;
  std::uint64_t next_key_ = 1;
};

}  // namespace mov::app
