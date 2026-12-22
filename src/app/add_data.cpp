// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/add_data.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/add_data.hpp"

namespace mov::app {

namespace {

using view::AddStatus;

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

[[nodiscard]] std::filesystem::path to_path(const QString& path) {
  return std::filesystem::path{path.toStdU16String()};
}

/// The status line of a file.
[[nodiscard]] QString status_text(const AddFile& file) {
  switch (file.status) {
    case AddStatus::queued:
      return QStringLiteral("Waiting");
    case AddStatus::detecting:
      return QStringLiteral("Detecting the format…");
    case AddStatus::reading:
      return QStringLiteral("Reading…");
    case AddStatus::added:
      if (file.warnings == 1) {
        return QStringLiteral("Added, with a warning");
      }
      return file.warnings > 0
                 ? QStringLiteral("Added, with %1 warnings").arg(file.warnings)
                 : QStringLiteral("Added");
    case AddStatus::later:
      return QStringLiteral("Arrives in a later version");
    case AddStatus::unreadable:
      return QStringLiteral("Can't be read");
    case AddStatus::folder:
      return QStringLiteral("Folders aren't added");
    case AddStatus::cancelled:
      break;
  }
  return QStringLiteral("Cancelled");
}

/// A message's sentences on one line.
[[nodiscard]] QString one_line(const Message& message) {
  QStringList parts;
  for (const QString& part : {message.title, message.body}) {
    if (not part.isEmpty()) {
      parts.push_back(part);
    }
  }
  return parts.join(QLatin1Char(' '));
}

/// The warnings as a line each.
[[nodiscard]] QString warnings_text(const std::vector<io::Warning>& warnings) {
  QStringList lines;
  for (const io::Warning& warning : warnings) {
    lines.push_back(QString::fromStdString(fetch::describe(warning)));
  }
  return lines.join(QLatin1Char('\n'));
}

/// "a.imeds", "a.imeds and b.nc", "a.imeds, b.nc and 3 more".
[[nodiscard]] QString names_text(const QStringList& names) {
  constexpr qsizetype shown = 2;
  if (names.size() <= shown) {
    return names.join(QStringLiteral(" and "));
  }
  return QStringLiteral("%1 and %2 more")
      .arg(names.first(shown).join(QStringLiteral(", ")))
      .arg(names.size() - shown);
}

/// `watcher`, done with, deleted once the event loop returns to it: never
/// inside its own signal.
void retire(QObject& owner, std::unique_ptr<QObject>& watcher) {
  if (watcher) {
    QObject* const done = watcher.release();
    done->setParent(&owner);
    done->deleteLater();
  }
}

/// A watcher of `future`: `on_start` when its task starts, `on_end` with
/// the future when it finishes (cancelled or not), both on `context`'s
/// thread. QFutureWatcher hears a pool future's end or cancel without a
/// continuation (§3.4 rule 3).
template <class T, class OnStart, class OnEnd>
[[nodiscard]] std::unique_ptr<QObject> watch(QObject& context,
                                             const QFuture<T>& future,
                                             OnStart on_start, OnEnd on_end) {
  auto watcher = std::make_unique<QFutureWatcher<T>>();
  QFutureWatcher<T>* const w = watcher.get();
  QObject::connect(w, &QFutureWatcherBase::started, &context,
                   std::move(on_start));
  QObject::connect(w, &QFutureWatcherBase::finished, &context,
                   [w, on_end = std::move(on_end)] { on_end(w->future()); });
  w->setFuture(future);
  return watcher;
}

}  // namespace

// ---- AddFileListModel ----

AddFileListModel::AddFileListModel(QObject* parent)
    : QAbstractListModel{parent} {}

AddFileListModel::~AddFileListModel() = default;

int AddFileListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(files_.size());
}

QVariant AddFileListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const AddFile& file = files_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case NameRole:
      return file.name;
    case KindRole:
      return file.kind ? to_qstring(view::file_kind(*file.kind).label)
                       : QString{};
    case StatusRole:
      // An int, as QML's delegates take it (AddFileListModel.Added).
      return static_cast<int>(file.status);
    case StatusTextRole:
      return status_text(file);
    case MessageRole:
      return file.message;
    case PendingRole:
      return view::pending(file.status);
    default:
      return {};
  }
}

QHash<int, QByteArray> AddFileListModel::roleNames() const {
  return {{NameRole, "name"},       {KindRole, "kind"},
          {StatusRole, "status"},   {StatusTextRole, "statusText"},
          {MessageRole, "message"}, {PendingRole, "pending"}};
}

AddFile* AddFileListModel::find(std::uint64_t key) noexcept {
  const auto found = std::ranges::find(files_, key, &AddFile::key);
  return found == files_.end() ? nullptr : &*found;
}

std::optional<int> AddFileListModel::row_of(std::uint64_t key) const noexcept {
  const auto found = std::ranges::find(files_, key, &AddFile::key);
  if (found == files_.end()) {
    return std::nullopt;
  }
  return static_cast<int>(found - files_.begin());
}

void AddFileListModel::append(AddFile file) {
  const int row = static_cast<int>(files_.size());
  beginInsertRows({}, row, row);
  files_.push_back(std::move(file));
  endInsertRows();
}

void AddFileListModel::changed(std::uint64_t key) {
  if (const auto row = row_of(key)) {
    const QModelIndex at = index(*row);
    Q_EMIT dataChanged(at, at);
  }
}

// ---- AddData ----

// The model's Status mirrors view::AddStatus.
static_assert(static_cast<int>(AddFileListModel::Status::Cancelled) ==
              static_cast<int>(AddStatus::cancelled));

AddData::AddData(NetcdfQueue& queue, ProjectLayerListModel& projects,
                 NotificationListModel& toasts, QObject* parent)
    : QObject{parent}, queue_{queue}, projects_{projects}, toasts_{toasts} {}

AddData::~AddData() {
  for (const AddFile& file : files_.files()) {
    file.queued_stop.cancel();
    if (file.pool_stop) {
      file.pool_stop->store(true);
    }
  }
}

bool AddData::accepts(const QList<QUrl>& urls) {
  return std::ranges::any_of(urls, &QUrl::isLocalFile);
}

void AddData::addFiles(const QList<QUrl>& urls) {
  bool any = false;
  for (const QUrl& url : urls) {
    if (not url.isLocalFile()) {
      continue;
    }
    any = true;
    const QString path = url.toLocalFile();
    const QFileInfo info{path};
    const std::uint64_t key = next_key_++;
    const bool folder = info.isDir();
    files_.append(AddFile{
        .key = key,
        .name = info.fileName().isEmpty() ? path : info.fileName(),
        .path = path,
        .status = folder ? AddStatus::folder : AddStatus::queued,
        .kind = std::nullopt,
        .message = folder ? QStringLiteral("Add the files inside it instead.")
                          : QString{},
        .warnings = 0,
        .silent = not dialog_open_,
        .stage = 0,
        .queued_stop = {},
        .pool_stop = nullptr,
        .watcher = nullptr});
    if (not folder) {
      detect(key);
    }
  }
  if (any) {
    Q_EMIT filesChanged();
    settle_batch();
  }
}

void AddData::cancel(int row) {
  if (row < 0 or row >= files_.rowCount({})) {
    return;
  }
  const AddFile& file = files_.files()[static_cast<std::size_t>(row)];
  if (not view::pending(file.status)) {
    return;
  }
  file.queued_stop.cancel();
  if (file.pool_stop) {
    file.pool_stop->store(true);
  }
  finish(file.key, AddStatus::cancelled, QString{});
}

void AddData::openDialog() { set_dialog_open(true); }

void AddData::closeDialog() {
  if (not dialog_open_) {
    return;
  }
  // The files that ended go; those under way go on, as a batch.
  files_.remove_if(
      [](const AddFile& file) { return not view::pending(file.status); });
  for (const AddFile& file : files_.files()) {
    if (AddFile* f = files_.find(file.key)) {
      f->silent = true;
    }
  }
  set_dialog_open(false);
  Q_EMIT filesChanged();
}

int AddData::pendingCount() const {
  return static_cast<int>(std::ranges::count_if(
      files_.files(),
      [](const AddFile& file) { return view::pending(file.status); }));
}

int AddData::addedCount() const {
  return static_cast<int>(
      std::ranges::count(files_.files(), AddStatus::added, &AddFile::status));
}

int AddData::problemCount() const {
  return static_cast<int>(
      std::ranges::count_if(files_.files(), [](const AddFile& file) {
        return view::needs_dialog(
            {.status = file.status, .warnings = file.warnings});
      }));
}

// ---- The stages ----

void AddData::detect(std::uint64_t key) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  const providers::Posted<QueuedRead<io::FileDetection>> posted =
      queue_.detect(to_path(file->path));
  file->queued_stop = posted.stop;
  file->watcher = watch(
      *this, posted.result,
      [this, key, stage] {
        AddFile* const f = files_.find(key);
        if (f != nullptr and f->stage == stage and
            f->status == AddStatus::queued) {
          set_status(*f, AddStatus::detecting);
        }
      },
      [this, key, stage](QFuture<QueuedRead<io::FileDetection>> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;  // cancelled, or the list let it go
        }
        retire(*this, f->watcher);
        if (future.isCanceled()) {
          finish(key, AddStatus::cancelled, QString{});
          return;
        }
        on_detected(key, providers::take_finished(future));
      });
}

void AddData::on_detected(std::uint64_t key,
                          const QueuedRead<io::FileDetection>& detected) {
  if (not detected) {
    finish(key, AddStatus::unreadable, one_line(to_message(detected.error())));
    return;
  }
  const io::FileType kind = io::file_type_of(*detected);
  AddFile* const file = files_.find(key);
  file->kind = kind;
  const view::FileKindInfo& info = view::file_kind(kind);
  switch (info.route) {
    case view::AddRoute::read_netcdf:
      read_netcdf(key, kind);
      return;
    case view::AddRoute::read_text:
      read_text(key, kind);
      return;
    case view::AddRoute::later:
      finish(key, AddStatus::later, to_qstring(info.reason));
      return;
    case view::AddRoute::unreadable:
      break;
  }
  finish(key, AddStatus::unreadable, to_qstring(info.reason));
}

void AddData::read_netcdf(std::uint64_t key, io::FileType kind) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  set_status(*file, AddStatus::queued);
  const auto posted = queue_.read(
      [path = to_path(file->path), kind](
          const io::ReadContext& ctx) -> std::expected<TableRead, io::Error> {
        return io::read_station_netcdf(path, io::AllStations{}, ctx)
            .transform([kind](io::Read<io::StationFile> read) {
              return TableRead{
                  .table = std::make_shared<const core::StationTable>(
                      std::move(read.value.table)),
                  .warnings = std::move(read.warnings),
                  .kind = kind};
            });
      });
  file->queued_stop = posted.stop;
  file->watcher = watch(
      *this, posted.result,
      [this, key, stage] {
        AddFile* const f = files_.find(key);
        if (f != nullptr and f->stage == stage and
            f->status == AddStatus::queued) {
          set_status(*f, AddStatus::reading);
        }
      },
      [this, key, stage](QFuture<QueuedRead<TableRead>> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;
        }
        retire(*this, f->watcher);
        if (future.isCanceled()) {
          finish(key, AddStatus::cancelled, QString{});
          return;
        }
        on_read(key, providers::take_finished(future));
      });
}

void AddData::read_text(std::uint64_t key, io::FileType kind) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->pool_stop = std::make_shared<std::atomic<bool>>(false);
  set_status(*file, AddStatus::reading);
  using Result = QueuedRead<TableRead>;
  const QFuture<Result> read = providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = to_path(file->path), stop = file->pool_stop, kind]() -> Result {
        const io::ReadContext ctx{.limits = {}, .stop = core::StopToken{[stop] {
                                                  return stop->load();
                                                }}};
        auto parsed = io::read_imeds(path, ctx);
        if (not parsed) {
          return std::unexpected{ReadError{std::move(parsed).error()}};
        }
        return TableRead{.table = std::make_shared<const core::StationTable>(
                             std::move(parsed->value.table)),
                         .warnings = std::move(parsed->warnings),
                         .kind = kind};
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{ReadError{thrown}};
      });
  file->watcher = watch(
      *this, read, [] {},
      [this, key, stage](QFuture<Result> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;
        }
        retire(*this, f->watcher);
        on_read(key, providers::take_finished(future));
      });
}

void AddData::on_read(std::uint64_t key, QueuedRead<TableRead> read) {
  if (not read) {
    // A stop seen by the reader: the user's cancel, already shown.
    const auto* error = std::get_if<io::Error>(&read.error());
    if (error != nullptr and std::holds_alternative<io::Cancelled>(*error)) {
      finish(key, AddStatus::cancelled, QString{});
      return;
    }
    finish(key, AddStatus::unreadable, one_line(to_message(read.error())));
    return;
  }
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  const view::LayerId id = projects_.reserve_id();
  const std::size_t warnings = read->warnings.size();
  QString message = warnings_text(read->warnings);
  const QFuture<ProjectLayerBuild> build = QtConcurrent::run(
      QThreadPool::globalInstance(),
      [id, name = file->name, path = file->path, kind = read->kind,
       table = std::move(read->table)]() mutable noexcept {
        return build_project_layer(id, std::move(name), std::move(path), kind,
                                   std::move(table));
      });
  file->watcher = watch(
      *this, build, [] {},
      [this, key, stage, id, warnings,
       message = std::move(message)](QFuture<ProjectLayerBuild> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;  // cancelled while it was built: not added
        }
        retire(*this, f->watcher);
        ProjectLayerBuild built = providers::take_finished(future);
        if (not built) {
          finish(key, AddStatus::unreadable,
                 one_line(to_message(ReadError{built.error()})));
          return;
        }
        projects_.add(id, *std::move(built));
        finish(key, AddStatus::added, message, warnings);
      });
}

// ---- State ----

void AddData::set_status(AddFile& file, view::AddStatus status) {
  if (file.status == status) {
    return;
  }
  file.status = status;
  files_.changed(file.key);
  Q_EMIT filesChanged();
}

void AddData::finish(std::uint64_t key, view::AddStatus status, QString message,
                     std::size_t warnings) {
  AddFile* const file = files_.find(key);
  if (file == nullptr) {
    return;
  }
  ++file->stage;  // whatever still runs for it is dropped
  retire(*this, file->watcher);
  file->queued_stop = {};
  file->pool_stop.reset();
  file->message = std::move(message);
  file->warnings = warnings;
  file->status = status;
  files_.changed(key);
  Q_EMIT filesChanged();
  settle_batch();
}

void AddData::settle_batch() {
  if (dialog_open_) {
    return;
  }
  std::vector<view::AddOutcome> batch;
  for (const AddFile& file : files_.files()) {
    if (file.silent) {
      batch.push_back({.status = file.status, .warnings = file.warnings});
    }
  }
  if (std::ranges::any_of(batch, view::needs_dialog)) {
    set_dialog_open(true);
    return;
  }
  if (not view::adds_silently(batch)) {
    return;  // still under way
  }
  QStringList added;
  for (const AddFile& file : files_.files()) {
    if (file.silent and file.status == AddStatus::added) {
      added.push_back(file.name);
    }
  }
  files_.remove_if([](const AddFile& file) { return file.silent; });
  Q_EMIT filesChanged();
  if (added.isEmpty()) {
    return;  // every file was cancelled
  }
  toasts_.post(Toast{
      .kind = Toast::Kind::success,
      .message = {.title =
                      added.size() == 1
                          ? QStringLiteral("Added 1 file")
                          : QStringLiteral("Added %1 files").arg(added.size()),
                  .body = QStringLiteral("%1 %2 on the map.")
                              .arg(names_text(added),
                                   added.size() == 1 ? QStringLiteral("is")
                                                     : QStringLiteral("are")),
                  .details = {}},
      .origin = std::nullopt});
}

void AddData::set_dialog_open(bool open) {
  if (open == dialog_open_) {
    return;
  }
  dialog_open_ = open;
  if (open) {
    // On screen now: no file of the list is part of a silent batch.
    for (const AddFile& file : files_.files()) {
      if (AddFile* f = files_.find(file.key)) {
        f->silent = false;
      }
    }
  }
  Q_EMIT dialogOpenChanged();
}

}  // namespace mov::app
