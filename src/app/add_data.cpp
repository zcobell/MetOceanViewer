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
#include <ranges>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/list_row.hpp"
#include "mov/app/marks_options.hpp"
#include "mov/app/message.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

using view::AddStatus;

[[nodiscard]] std::filesystem::path to_path(const QString& path) {
  return std::filesystem::path{path.toStdU16String()};
}

using StationsRead = std::expected<io::Read<core::StationTable>, io::Error>;
using StationReader = StationsRead (*)(const std::filesystem::path&,
                                       const io::ReadContext&);

/// What `read` gave of its file, without where it came from.
template <class File>
[[nodiscard]] StationsRead only_table(
    std::expected<io::Read<File>, io::Error> read) {
  return std::move(read).transform([](io::Read<File> file) {
    return std::move(file).transform(
        [](File value) { return std::move(value.table); });
  });
}

[[nodiscard]] StationsRead read_netcdf_stations(
    const std::filesystem::path& path, const io::ReadContext& ctx) {
  return only_table(io::read_station_netcdf(path, io::AllStations{}, ctx));
}

[[nodiscard]] StationsRead read_imeds_stations(
    const std::filesystem::path& path, const io::ReadContext& ctx) {
  return only_table(io::read_imeds(path, ctx));
}

/// The reader of a kind of file that is read with nothing asked; null for any
/// other. Where it runs is the kind's AddRoute.
[[nodiscard]] constexpr StationReader reader_of(io::FileType kind) noexcept {
  switch (kind) {
    case io::FileType::station_netcdf:
    case io::FileType::foreign_cf_netcdf:
    case io::FileType::legacy_station_netcdf:
      return &read_netcdf_stations;
    case io::FileType::imeds:
      return &read_imeds_stations;
    case io::FileType::adcirc_netcdf:
    case io::FileType::dflow_netcdf:
    case io::FileType::adcirc_ascii:
    case io::FileType::hwm_csv:
    case io::FileType::session:
    case io::FileType::legacy_session:
    case io::FileType::unrecognized_text:
    case io::FileType::unsupported_netcdf:
    case io::FileType::other_format_netcdf:
      break;
  }
  return nullptr;
}
// So read_file never meets a null one.
static_assert(std::ranges::all_of(view::file_kind_table,
                                  [](const view::FileKindInfo& kind) {
                                    return view::reads_at_once(kind.route) ==
                                           (reader_of(kind.type) != nullptr);
                                  }));

/// The status line of a file whose stage runs.
[[nodiscard]] QString running_text(const AddFile& file) {
  if (file.not_responding) {
    return QStringLiteral("Not responding");
  }
  if (file.status == AddStatus::detecting) {
    return QStringLiteral("Detecting the format…");
  }
  if (file.built) {
    return QStringLiteral("Waiting for the files before it");
  }
  return file.building ? QStringLiteral("Preparing the layer…")
                       : QStringLiteral("Reading…");
}

/// The status line of a file added with `warnings` warnings.
[[nodiscard]] QString added_text(std::size_t warnings) {
  if (warnings == 1) {
    return QStringLiteral("Added, with a warning");
  }
  return warnings > 0 ? QStringLiteral("Added, with %1 warnings").arg(warnings)
                      : QStringLiteral("Added");
}

/// The status line of a file; `blocker` names the file the queue waits
/// for, if one stopped responding.
[[nodiscard]] QString status_text(const AddFile& file, const QString& blocker) {
  switch (file.status) {
    case AddStatus::queued:
      return file.on_queue and not blocker.isEmpty()
                 ? QStringLiteral("Waiting for %1, which isn't responding")
                       .arg(blocker)
                 : QStringLiteral("Waiting");
    case AddStatus::detecting:
    case AddStatus::reading:
      return running_text(file);
    case AddStatus::needs_options:
      return QStringLiteral("Needs options");
    case AddStatus::added:
      return added_text(file.warnings);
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
  QStringList parts{message.title, message.body};
  parts.removeAll(QString{});
  return parts.join(QLatin1Char(' '));
}

/// The warnings as a line each.
[[nodiscard]] QString warnings_text(const std::vector<io::Warning>& warnings) {
  const QStringList lines =
      to_list(warnings | std::views::transform([](const io::Warning& warning) {
                return to_qstring(fetch::describe(warning));
              }));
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

/// The success toast of a batch that added the files `added` (D55).
[[nodiscard]] Toast added_toast(const QStringList& added) {
  return Toast{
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
      .origin = std::nullopt};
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
  if (not is_row_of(*this, index)) {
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
      return status_text(file, queue_blocker_);
    case MessageRole:
      return file.message;
    case PendingRole:
      return view::pending(file.status);
    case RunningRole:
      return file.status == AddStatus::detecting or
             file.status == AddStatus::reading;
    default:
      return {};
  }
}

QHash<int, QByteArray> AddFileListModel::roleNames() const {
  return {{NameRole, "name"},       {KindRole, "kind"},
          {StatusRole, "status"},   {StatusTextRole, "statusText"},
          {MessageRole, "message"}, {PendingRole, "pending"},
          {RunningRole, "running"}};
}

AddFile* AddFileListModel::find(std::uint64_t key) noexcept {
  const auto found = std::ranges::find(files_, key, &AddFile::key);
  return found == files_.end() ? nullptr : &*found;
}

const AddFile* AddFileListModel::find(std::uint64_t key) const noexcept {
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

void AddFileListModel::redraw_all() {
  if (not files_.empty()) {
    Q_EMIT dataChanged(index(0), index(static_cast<int>(files_.size()) - 1));
  }
}

void AddFileListModel::set_queue_blocker(QString name) {
  if (name == queue_blocker_) {
    return;
  }
  queue_blocker_ = std::move(name);
  redraw_all();
}

// ---- AddData ----

// The model's Status mirrors view::AddStatus, enumerator by enumerator.
template <AddFileListModel::Status S, AddStatus A>
constexpr bool mirrors = std::to_underlying(S) == std::to_underlying(A);
static_assert(mirrors<AddFileListModel::Status::Queued, AddStatus::queued>);
static_assert(
    mirrors<AddFileListModel::Status::Detecting, AddStatus::detecting>);
static_assert(mirrors<AddFileListModel::Status::Reading, AddStatus::reading>);
static_assert(
    mirrors<AddFileListModel::Status::NeedsOptions, AddStatus::needs_options>);
static_assert(mirrors<AddFileListModel::Status::Added, AddStatus::added>);
static_assert(mirrors<AddFileListModel::Status::Later, AddStatus::later>);
static_assert(
    mirrors<AddFileListModel::Status::Unreadable, AddStatus::unreadable>);
static_assert(mirrors<AddFileListModel::Status::Folder, AddStatus::folder>);
static_assert(
    mirrors<AddFileListModel::Status::Cancelled, AddStatus::cancelled>);

std::size_t AddData::text_read_limit() noexcept {
  const int threads = QThreadPool::globalInstance()->maxThreadCount();
  return std::max<std::size_t>(2, static_cast<std::size_t>(threads) / 2);
}

AddData::AddData(NetcdfQueue& queue, ProjectLayerListModel& projects,
                 NotificationListModel& toasts, TimerSource& timers,
                 const SettingsStore& settings, QObject* parent)
    : ToastSource{parent},
      queue_{queue},
      projects_{projects},
      toasts_{toasts},
      timers_{timers},
      settings_{settings},
      selected_{files_},
      marks_{selected_, settings},
      progress_timer_{timers.make_timer([this] {
        if (pendingCount() > 0 and not dialog_open_) {
          progress_shown_ = true;
          toasts_.post(progress_toast());
        }
      })} {
  // An entry in the pane can make a file ready to be added.
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &AddData::filesChanged);
}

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

QStringList AddData::nameFilters() {
  return to_list(view::add_name_filters() | std::views::transform(to_qstring));
}

void AddData::addFiles(const QList<QUrl>& urls) {
  std::vector<std::uint64_t> to_detect;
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
        // Reserved now: the layers join in the order the files came.
        .layer = projects_.reserve_id(),
    });
    if (not folder) {
      to_detect.push_back(key);
    }
  }
  if (not any) {
    return;
  }
  for (const std::uint64_t key : to_detect) {
    detect(key);
  }
  if (not dialog_open_ and not to_detect.empty()) {
    start_batch();
  }
  Q_EMIT filesChanged();
  settle_batch();
}

void AddData::add(int row) {
  if (row < 0 or row >= files_.rowCount({})) {
    return;
  }
  const AddFile& file = files_.files()[static_cast<std::size_t>(row)];
  if (file.status != AddStatus::needs_options or not file.form) {
    return;
  }
  const std::uint64_t key = file.key;
  if (const auto plan = view::complete(*file.form)) {
    // Before the read, whose first change moves the pane on.
    if (row == selected_.row()) {
      selected_.release();
    }
    read(key, *plan);
  }
}

void AddData::addAll() {
  // By key: a signal of one's start can change the list.
  const auto asking = core::to_vector(
      files_.files() | std::views::filter([](const AddFile& file) {
        return file.status == AddStatus::needs_options;
      }) |
      std::views::transform(&AddFile::key));
  std::ranges::for_each(asking, [this](std::uint64_t key) {
    if (const auto row = files_.row_of(key)) {
      add(*row);
    }
  });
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
  // Back to the options the user gave, while there is a pane to show them.
  finish(file.key,
         file.form and dialog_open_ ? AddStatus::needs_options
                                    : AddStatus::cancelled,
         QString{});
}

void AddData::act(ActionId id, RequestGeneration generation) {
  if (id != cancel_batch or generation.value != batch_) {
    return;
  }
  progress_shown_ = false;  // the toast is gone already
  const auto batch = core::to_vector(
      files_.files() | std::views::filter([](const AddFile& file) {
        return file.silent and view::pending(file.status);
      }) |
      std::views::transform(&AddFile::key));
  for (const std::uint64_t key : batch) {
    if (const auto row = files_.row_of(key)) {
      cancel(*row);
    }
  }
}

void AddData::closeDialog() {
  if (not dialog_open_) {
    return;
  }
  // The files that ended go; those under way go on, as a batch.
  files_.remove_if(
      [](const AddFile& file) { return not view::pending(file.status); });
  files_.update_each([](AddFile& file) { file.silent = true; });
  set_dialog_open(false);
  if (pendingCount() > 0) {
    start_batch();
  }
  Q_EMIT filesChanged();
}

int AddData::pendingCount() const {
  return static_cast<int>(std::ranges::count_if(
      files_.files(),
      [](const AddFile& file) { return view::pending(file.status); }));
}

int AddData::askingCount() const {
  return static_cast<int>(std::ranges::count(
      files_.files(), AddStatus::needs_options, &AddFile::status));
}

int AddData::readyCount() const {
  return static_cast<int>(
      std::ranges::count_if(files_.files(), [](const AddFile& file) {
        return file.status == AddStatus::needs_options and file.form and
               view::complete(*file.form).has_value();
      }));
}

int AddData::addedCount() const {
  return static_cast<int>(
      std::ranges::count(files_.files(), AddStatus::added, &AddFile::status));
}

int AddData::problemCount() const {
  return static_cast<int>(
      std::ranges::count_if(files_.files(), [](const AddFile& file) {
        return file.status != AddStatus::needs_options and
               view::needs_dialog(
                   {.status = file.status, .warnings = file.warnings});
      }));
}

// ---- The stages ----
//
// A stage changes its file through files_.find() and redraws it last
// (set_status, finish): a signal can change the list, so no AddFile* is
// held across one.

void AddData::detect(std::uint64_t key) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  const providers::Posted<QueuedRead<io::FileDetection>> posted =
      queue_.detect(to_path(file->path));
  file->queued_stop = posted.stop;
  file->queued_future = posted.result;
  file->on_queue = true;
  file->watcher = watch(
      *this, posted.result,
      [this, key, stage] {
        started_on_queue(key, stage, AddStatus::detecting);
      },
      [this, key, stage](QFuture<QueuedRead<io::FileDetection>> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;  // cancelled, or the list let it go
        }
        retire(*this, f->watcher);
        ended_on_queue(*f);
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
  files_.find(key)->kind = kind;
  const view::Preferences& preferences = settings_.current().preferences;
  const view::FileKindInfo& info = view::file_kind(kind);
  switch (info.route) {
    case view::AddRoute::read_netcdf:
    case view::AddRoute::read_text:
      read(key, view::AsDetected{kind});
      return;
    case view::AddRoute::read_marks:
      ask(key, view::marks_form(preferences.display.units,
                                preferences.mark_classes));
      return;
    case view::AddRoute::later:
      finish(key, AddStatus::later, to_qstring(info.reason));
      return;
    case view::AddRoute::unreadable:
      break;
  }
  finish(key, AddStatus::unreadable, to_qstring(info.reason));
}

std::expected<AddData::FileRead, io::Error> AddData::read_file(
    const view::LayerPlan& plan, const std::filesystem::path& path,
    const io::ReadContext& ctx) {
  return std::visit(
      core::Overloaded{
          [&](const view::AsDetected& as) {
            return reader_of(as.kind)(path, ctx).transform(
                [](io::Read<core::StationTable> read) {
                  return FileRead{
                      .content = std::make_shared<const core::StationTable>(
                          std::move(read.value)),
                      .warnings = std::move(read.warnings)};
                });
          },
          [&](const view::MarksPlan& marks) {
            return io::read_hwm_csv(path, core::length_unit(marks.unit), ctx)
                .transform([](io::Read<std::vector<core::HighWaterMark>> read) {
                  return FileRead{.content = std::move(read.value),
                                  .warnings = std::move(read.warnings)};
                });
          }},
      plan);
}

void AddData::ask(std::uint64_t key, view::AddForm form) {
  files_.find(key)->form = form;
  finish(key, AddStatus::needs_options, QString{});
}

void AddData::read(std::uint64_t key, const view::LayerPlan& plan) {
  if (view::reads_netcdf(plan)) {
    read_on_queue(key, plan);
  } else {
    read_on_pool(key, plan);
  }
}

void AddData::read_on_queue(std::uint64_t key, const view::LayerPlan& plan) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  const auto posted = queue_.read(
      [path = to_path(file->path), plan](const io::ReadContext& ctx) {
        return read_file(plan, path, ctx);
      });
  file->queued_stop = posted.stop;
  file->queued_future = posted.result;
  file->on_queue = true;
  file->watcher = watch(
      *this, posted.result,
      [this, key, stage] { started_on_queue(key, stage, AddStatus::reading); },
      [this, key, stage, plan](QFuture<QueuedRead<FileRead>> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;
        }
        retire(*this, f->watcher);
        ended_on_queue(*f);
        if (future.isCanceled()) {
          finish(key, AddStatus::cancelled, QString{});
          return;
        }
        on_read(key, plan, providers::take_finished(future));
      });
  set_status(key, AddStatus::queued);
}

void AddData::read_on_pool(std::uint64_t key, const view::LayerPlan& plan) {
  if (running_reads_ >= text_read_limit()) {
    // One cancelled while it waited is here still, with its plan of then.
    std::erase_if(waiting_reads_, [key](const WaitingRead& waiting) {
      return waiting.key == key;
    });
    waiting_reads_.push_back({.key = key, .plan = plan});
    set_status(key, AddStatus::queued);
    return;
  }
  start_on_pool(key, plan);
}

void AddData::start_on_pool(std::uint64_t key, const view::LayerPlan& plan) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  ++running_reads_;
  file->holds_pool_slot = true;
  file->pool_stop = std::make_shared<std::atomic<bool>>(false);
  using Result = QueuedRead<FileRead>;
  const QFuture<Result> reading = providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = to_path(file->path), stop = file->pool_stop, plan]() -> Result {
        const io::ReadContext ctx{.limits = {}, .stop = core::StopToken{[stop] {
                                                  return stop->load();
                                                }}};
        return read_file(plan, path, ctx).transform_error([](io::Error error) {
          return ReadError{std::move(error)};
        });
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{ReadError{thrown}};
      });
  file->watcher = watch(
      *this, reading, [] {},
      [this, key, stage, plan](QFuture<Result> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;
        }
        retire(*this, f->watcher);
        on_read(key, plan, providers::take_finished(future));
      });
  // Admitted: it runs now.
  set_status(key, AddStatus::reading);
}

void AddData::on_read(std::uint64_t key, const view::LayerPlan& plan,
                      QueuedRead<FileRead> read) {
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
  file->warnings = read->warnings.size();
  file->message = warnings_text(read->warnings);
  std::visit(core::Overloaded{
                 [&](std::shared_ptr<const core::StationTable> table) {
                   build(key, [id = file->layer, kind = file->kind.value(),
                               table = std::move(table)]() mutable noexcept {
                     return build_station_content(id, kind, std::move(table));
                   });
                 },
                 [&](std::vector<core::HighWaterMark> marks) {
                   // Only a plan for marks reads marks.
                   const auto& as = std::get<view::MarksPlan>(plan);
                   build(key, [id = file->layer, classes = as.classes,
                               content = view::MarkContent{
                                   .file = file->name.toStdString(),
                                   .marks = std::move(marks),
                                   .unit = as.unit}]() mutable noexcept {
                     return MarkLayer::make(id, std::move(content), classes);
                   });
                 }},
             std::move(read->content));
}

template <class Make>
void AddData::build(std::uint64_t key, Make make) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->building = true;
  using Build = std::invoke_result_t<Make&>;
  const QFuture<Build> build =
      QtConcurrent::run(QThreadPool::globalInstance(), std::move(make));
  file->watcher = watch(
      *this, build, [] {},
      [this, key, stage](QFuture<Build> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;  // cancelled while it was built: not added
        }
        retire(*this, f->watcher);
        Build built = providers::take_finished(future);
        if (not built) {
          finish(key, AddStatus::unreadable,
                 one_line(to_message(ReadError{built.error()})));
          return;
        }
        on_built(key, *std::move(built));
      });
  set_status(key, AddStatus::reading);
  files_.changed(key);  // "Preparing the layer…"
}

void AddData::on_built(std::uint64_t key, BuiltLayer layer) {
  AddFile* const file = files_.find(key);
  file->building = false;
  file->built = std::move(layer);
  release_pool_slot(*file);
  files_.changed(key);
  after_end();
}

void AddData::commit_in_order() {
  for (;;) {
    const std::vector<AddFile>& files = files_.files();
    const auto next = std::ranges::find_if(
        files, [](const AddFile& file) { return view::pending(file.status); });
    if (next == files.end()) {
      return;
    }
    const std::uint64_t key = next->key;
    AddFile* const file = files_.find(key);
    std::optional<BuiltLayer> built = std::exchange(file->built, std::nullopt);
    if (not built) {
      return;  // the first file under way is not built yet
    }
    QString name = file->name;
    QString message = file->message;
    const std::size_t warnings = file->warnings;
    // The file ends first: the layer's signals find it added.
    end(key, AddStatus::added, std::move(message), warnings);
    std::visit(
        [&](auto layer) { projects_.add(std::move(name), std::move(layer)); },
        *std::move(built));
  }
}

void AddData::admit_waiting() {
  while (running_reads_ < text_read_limit() and not waiting_reads_.empty()) {
    const WaitingRead next = waiting_reads_.front();
    waiting_reads_.pop_front();
    const AddFile* const file = files_.find(next.key);
    if (file != nullptr and file->status == AddStatus::queued) {
      start_on_pool(next.key, next.plan);
    }
  }
}

void AddData::release_pool_slot(AddFile& file) {
  if (file.holds_pool_slot) {
    file.holds_pool_slot = false;
    --running_reads_;
  }
}

void AddData::started_on_queue(std::uint64_t key, std::uint64_t stage,
                               AddStatus status) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->stage != stage or
      file->status != AddStatus::queued) {
    return;
  }
  file->watchdog =
      timers_.make_timer([this, key, stage] { on_watchdog(key, stage); });
  file->watchdog->start(not_responding);
  set_status(key, status);
}

void AddData::ended_on_queue(AddFile& file) {
  file.watchdog.reset();
  file.on_queue = false;
  file.not_responding = false;
}

void AddData::on_watchdog(std::uint64_t key, std::uint64_t stage) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->stage != stage or not file->on_queue) {
    return;
  }
  file->not_responding = true;
  // Its task may run on after the file's Cancel: the queue is free only
  // when the task ends.
  blocker_ = key;
  auto watcher = std::make_unique<QFutureWatcher<void>>();
  QObject::connect(watcher.get(), &QFutureWatcherBase::finished, this,
                   [this, key] {
                     if (blocker_ == key) {
                       blocker_.reset();
                       retire(*this, blocker_watch_);
                       files_.set_queue_blocker({});
                     }
                   });
  watcher->setFuture(file->queued_future);
  retire(*this, blocker_watch_);
  blocker_watch_ = std::move(watcher);
  const QString name = file->name;
  files_.changed(key);
  files_.set_queue_blocker(name);
}

// ---- State ----

void AddData::set_status(std::uint64_t key, view::AddStatus status) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->status == status) {
    return;
  }
  file->status = status;
  files_.changed(key);
  Q_EMIT filesChanged();
}

void AddData::finish(std::uint64_t key, view::AddStatus status, QString message,
                     std::size_t warnings) {
  end(key, status, std::move(message), warnings);
  after_end();
}

void AddData::after_end() {
  // A file that ended no longer holds back the built ones behind it, nor
  // a pool slot.
  commit_in_order();
  admit_waiting();
  settle_batch();
}

void AddData::end(std::uint64_t key, view::AddStatus status, QString message,
                  std::size_t warnings) {
  AddFile* const file = files_.find(key);
  if (file == nullptr) {
    return;
  }
  ++file->stage;  // whatever still runs for it is dropped
  retire(*this, file->watcher);
  file->watchdog.reset();
  file->queued_stop = {};
  file->pool_stop.reset();
  file->built.reset();
  file->building = false;
  file->on_queue = false;
  file->not_responding = false;
  release_pool_slot(*file);
  file->message = std::move(message);
  file->warnings = warnings;
  file->status = status;
  files_.changed(key);
  Q_EMIT filesChanged();
}

void AddData::start_batch() {
  if (progress_shown_ or progress_timer_->active()) {
    return;
  }
  ++batch_;
  progress_timer_->start(progress_delay);
}

Toast AddData::progress_toast() {
  const auto total = static_cast<std::size_t>(
      std::ranges::count_if(files_.files(), &AddFile::silent));
  const auto done = static_cast<std::size_t>(
      std::ranges::count_if(files_.files(), [](const AddFile& file) {
        return file.silent and not view::pending(file.status);
      }));
  return Toast{
      .kind = Toast::Kind::info,
      .message = {.title = total == 1
                               ? QStringLiteral("Reading 1 file…")
                               : QStringLiteral("Reading %1 files…").arg(total),
                  .body = QStringLiteral("%1 of %2 done").arg(done).arg(total),
                  .details = {}},
      .origin =
          ToastOrigin{.source = this,
                      .generation = RequestGeneration{batch_},
                      .actions = {ToastAction{.label = QStringLiteral("Cancel"),
                                              .id = cancel_batch}}},
      .work = ToastWork{.progress = total == 0
                                        ? std::nullopt
                                        : std::optional{ToastProgress{
                                              .done = done, .total = total}}}};
}

void AddData::withdraw_progress() {
  progress_timer_->stop();
  if (progress_shown_) {
    progress_shown_ = false;
    withdraw(RequestGeneration{batch_});
  }
}

void AddData::settle_batch() {
  if (dialog_open_) {
    return;
  }
  const auto batch =
      core::to_vector(files_.files() | std::views::filter(&AddFile::silent) |
                      std::views::transform([](const AddFile& file) {
                        return view::AddOutcome{.status = file.status,
                                                .warnings = file.warnings};
                      }));
  if (std::ranges::any_of(batch, view::needs_dialog)) {
    set_dialog_open(true);
    return;
  }
  if (not view::adds_silently(batch)) {
    if (progress_shown_) {
      // Still under way. Closed by the user, it stays closed.
      static_cast<void>(toasts_.update(progress_toast()));
    }
    return;
  }
  end_batch();
}

void AddData::end_batch() {
  const QStringList added =
      to_list(files_.files() | std::views::filter([](const AddFile& file) {
                return file.silent and file.status == AddStatus::added;
              }) |
              std::views::transform(&AddFile::name));
  files_.remove_if([](const AddFile& file) { return file.silent; });
  progress_timer_->stop();
  const bool shown = std::exchange(progress_shown_, false);
  Q_EMIT filesChanged();
  if (added.isEmpty()) {
    if (shown) {
      withdraw(RequestGeneration{batch_});
    }
    return;  // every file was cancelled
  }
  Toast done = added_toast(added);
  if (shown) {
    // The progress toast becomes the done toast (decision 110), or, if
    // the user closed it, the done toast comes on its own.
    done.origin = ToastOrigin{
        .source = this, .generation = RequestGeneration{batch_}, .actions = {}};
    if (toasts_.update(done)) {
      return;
    }
  }
  toasts_.post(std::move(done));
}

void AddData::set_dialog_open(bool open) {
  if (open == dialog_open_) {
    return;
  }
  dialog_open_ = open;
  if (open) {
    // On screen now: no file of the list is part of a silent batch, and
    // the batch's toast gives way to the dialog.
    files_.update_each([](AddFile& file) { file.silent = false; });
    withdraw_progress();
  }
  Q_EMIT dialogOpenChanged();
}

}  // namespace mov::app
