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
#include <QLocale>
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

#include "mov/app/display_setting.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/marks_options.hpp"
#include "mov/app/message.hpp"
#include "mov/app/model_inspection.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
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
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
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
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/run_form.hpp"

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

/// Stops `look`, wherever it is.
void stop(const PlaceLook& look) {
  look.queued_stop.cancel();
  if (look.pool_stop) {
    look.pool_stop->store(true);
  }
}

/// An answer to what `file` asks does not go with it.
[[nodiscard]] bool is_wrong(const AddFile& file) {
  return file.status == AddStatus::needs_options and file.form and
         view::state_of(*file.form) == view::FormState::wrong;
}

/// The status line of a file whose stage runs.
[[nodiscard]] QString running_text(const AddFile& file) {
  if (file.not_responding) {
    return QStringLiteral("Not responding");
  }
  if (file.status == AddStatus::detecting) {
    return file.kind ? QStringLiteral("Looking at its stations…")
                     : QStringLiteral("Detecting the format…");
  }
  if (file.built) {
    return QStringLiteral("Waiting for the files before it");
  }
  return file.building ? QStringLiteral("Preparing the layer…")
                       : QStringLiteral("Reading…");
}

/// The layer of a run: a model, with what the user stated.
[[nodiscard]] StationLayer model_layer(
    std::shared_ptr<const StationContent> data, const view::LayerPlan& plan,
    view::LayerColor color) {
  core::SeriesSettings::Fields series =
      view::settings_of(plan, data->table->schema()).fields();
  return StationLayer::make(std::move(data), view::LayerRole::model, color,
                            std::move(series))
      .value();
}

/// Reads the output of ADCIRC at `path`.
[[nodiscard]] StationsRead read_run(const view::RunPlan& plan,
                                    const std::filesystem::path& path,
                                    const io::ReadContext& ctx) {
  return std::visit(
      core::Overloaded{[&](const view::AsciiRead& ascii) {
                         return io::read_adcirc_ascii(path, ascii.station_file,
                                                      ascii.crs, ascii.request,
                                                      ctx);
                       },
                       [&](const io::AdcircNcRequest& netcdf) {
                         return io::read_adcirc_netcdf(path, netcdf, ctx);
                       }},
      plan.read);
}

/// Whether `error` is that the file has more than can be read.
[[nodiscard]] bool is_too_large(const io::Error& error) {
  if (const auto* const parse = std::get_if<io::ParseError>(&error)) {
    return parse->code() == io::ParseErrc::too_large;
  }
  const auto* const netcdf = std::get_if<io::NcError>(&error);
  const auto* const fault = netcdf != nullptr
                                ? std::get_if<io::WrapperFault>(&netcdf->status)
                                : nullptr;
  return fault != nullptr and *fault == io::WrapperFault::too_large;
}
/// "It has 1,200 stations and 87,600 times."
[[nodiscard]] QString size_text(const view::RunForm& run) {
  const QLocale locale;
  return QStringLiteral("It has %1 stations and %2 times.")
      .arg(
          locale.toString(static_cast<qulonglong>(view::station_count_of(run))),
          locale.toString(static_cast<qulonglong>(view::steps_of(run).count)));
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
      return is_wrong(file) ? QStringLiteral("Check the options")
                            : QStringLiteral("Needs options");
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

/// `work` (io::ReadContext -> expected<V, io::Error>) on the pool: its error or
/// throw as a ReadError. `stop` stops it.
template <class Work>
[[nodiscard]] auto start_on_global_pool(
    Work work, std::shared_ptr<std::atomic<bool>> stop) {
  using V =
      typename std::invoke_result_t<Work&, const io::ReadContext&>::value_type;
  using Result = QueuedRead<V>;
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [work = std::move(work), stop = std::move(stop)]() mutable -> Result {
        const io::ReadContext ctx{.limits = {}, .stop = core::StopToken{[stop] {
                                                  return stop->load();
                                                }}};
        return work(ctx).transform_error(
            [](io::Error error) { return ReadError{std::move(error)}; });
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{ReadError{thrown}};
      });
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
    case WrongRole:
      return is_wrong(file);
    default:
      return {};
  }
}

QHash<int, QByteArray> AddFileListModel::roleNames() const {
  return {{NameRole, "name"},       {KindRole, "kind"},
          {StatusRole, "status"},   {StatusTextRole, "statusText"},
          {MessageRole, "message"}, {PendingRole, "pending"},
          {RunningRole, "running"}, {WrongRole, "wrong"}};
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
                 const DisplaySetting& display, QObject* parent)
    : ToastSource{parent},
      queue_{queue},
      projects_{projects},
      toasts_{toasts},
      timers_{timers},
      display_{display},
      selected_{files_},
      marks_{selected_},
      run_{files_, selected_},
      progress_timer_{timers.make_timer([this] {
        if (pendingCount() > 0 and not dialog_open_) {
          progress_shown_ = true;
          toasts_.post(progress_toast());
        }
      })} {
  // An entry in the pane can make a file ready to be added, or move its
  // stations; so can one that goes to the other files of the run.
  const auto answered = [this] {
    look_for_places();
    Q_EMIT filesChanged();
  };
  QObject::connect(&selected_, &SelectedFile::changed, this, answered);
  QObject::connect(&run_, &RunOptions::handedOver, this, answered);
}

AddData::~AddData() {
  for (const AddFile& file : files_.files()) {
    file.queued_stop.cancel();
    if (file.pool_stop) {
      file.pool_stop->store(true);
    }
    stop(file.look);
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
  const auto plan = view::plan_of(*file.form);
  if (not plan) {
    return;
  }
  if (const auto* const run = std::get_if<view::RunForm>(&*file.form)) {
    answers_ = run->run;
  }
  // Before the read, whose first change moves the pane on.
  if (row == selected_.row()) {
    run_.hand_over();
    selected_.release();
  }
  read(key, *plan);
}

void AddData::addAll() {
  run_.hand_over();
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
         file.asked and dialog_open_ ? AddStatus::needs_options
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
  std::ranges::for_each(files_.files(), &stop, &AddFile::look);
  files_.remove_if(
      [](const AddFile& file) { return not view::pending(file.status); });
  files_.update_each([](AddFile& file) { file.silent = true; });
  run_.forget();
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
               view::state_of(*file.form) == view::FormState::complete;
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

template <class V, class OnValue>
void AddData::follow_on_queue(std::uint64_t key,
                              const providers::Posted<QueuedRead<V>>& posted,
                              AddStatus running, OnValue on_value) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->queued_stop = posted.stop;
  file->queued_future = posted.result;
  file->on_queue = true;
  retire(*this, file->watcher);
  file->watcher = watch(
      *this, posted.result,
      [this, key, stage, running] { started_on_queue(key, stage, running); },
      [this, key, stage,
       on_value = std::move(on_value)](QFuture<QueuedRead<V>> future) {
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
        on_value(providers::take_finished(future));
      });
  set_status(key, AddStatus::queued);
}

template <class Work, class OnValue>
void AddData::run_on_pool(std::uint64_t key, Work work, OnValue on_value) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->pool_stop = std::make_shared<std::atomic<bool>>(false);
  const auto running = start_on_global_pool(std::move(work), file->pool_stop);
  retire(*this, file->watcher);
  file->watcher = watch(
      *this, running, [] {},
      [this, key, stage, on_value = std::move(on_value)](auto future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;
        }
        retire(*this, f->watcher);
        on_value(providers::take_finished(future));
      });
}

void AddData::detect(std::uint64_t key) {
  follow_on_queue(key, queue_.detect(to_path(files_.find(key)->path)),
                  AddStatus::detecting,
                  [this, key](const QueuedRead<io::FileDetection>& detected) {
                    on_detected(key, detected);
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
  const view::FileKindInfo& info = view::file_kind(kind);
  switch (info.route) {
    case view::AddRoute::read_netcdf:
    case view::AddRoute::read_text:
      read(key, view::AsDetected{kind});
      return;
    case view::AddRoute::read_marks:
      ask(key, view::marks_form(display_.units()));
      return;
    case view::AddRoute::inspect_netcdf:
    case view::AddRoute::inspect_text:
      inspect(key, info.route);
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
  const auto stations_of = [](io::FileType kind) {
    return [kind](io::Read<core::StationTable> read) {
      return FileRead{
          .content =
              StationsOfKind{
                  .table = std::make_shared<const core::StationTable>(
                      std::move(read.value)),
                  .kind = kind},
          .warnings = std::move(read.warnings)};
    };
  };
  return std::visit(
      core::Overloaded{
          [&](const view::AsDetected& as) {
            return reader_of(as.kind)(path, ctx).transform(
                stations_of(as.kind));
          },
          [&](const view::MarksPlan& marks) {
            return io::read_hwm_csv(path, marks.unit, ctx)
                .transform(
                    [&](io::Read<std::vector<core::HighWaterMark>> read) {
                      return FileRead{
                          .content = std::make_shared<const view::MarkContent>(
                              std::move(read.value), marks.unit),
                          .warnings = std::move(read.warnings)};
                    });
          },
          [&](const view::RunPlan& run) {
            return read_run(run, path, ctx)
                .transform(stations_of(
                    std::holds_alternative<view::AsciiRead>(run.read)
                        ? io::FileType::adcirc_ascii
                        : io::FileType::adcirc_netcdf));
          }},
      plan);
}

void AddData::ask(std::uint64_t key, view::AddForm form) {
  AddFile* const file = files_.find(key);
  file->form = std::move(form);
  file->asked = true;
  finish(key, AddStatus::needs_options, QString{});
}

// ---- An output of ADCIRC ----

void AddData::inspect(std::uint64_t key, view::AddRoute route) {
  const auto found = [this, key](QueuedRead<view::RunForm> form) {
    on_inspected(key, std::move(form));
  };
  std::filesystem::path path = to_path(files_.find(key)->path);
  if (route == view::AddRoute::inspect_netcdf) {
    follow_on_queue(key,
                    queue_.read([path = std::move(path), answers = answers_](
                                    const io::ReadContext& ctx) {
                      return inspect_netcdf_run(path, answers, ctx);
                    }),
                    AddStatus::detecting, found);
    return;
  }
  run_on_pool(
      key,
      [path = std::move(path), answers = answers_](const io::ReadContext& ctx) {
        return inspect_ascii_run(path, answers, ctx);
      },
      found);
  set_status(key, AddStatus::detecting);
}

void AddData::on_inspected(std::uint64_t key, QueuedRead<view::RunForm> found) {
  if (not found) {
    on_failed(key, found.error());
    return;
  }
  const auto plan = view::plan_of(view::AddForm{*found});
  if (not plan or view::asks(*found)) {
    ask(key, run_.shared_with(*std::move(found)));
    look_for_places(key);
    return;
  }
  files_.find(key)->form = *std::move(found);
  read(key, *plan);
}

void AddData::look_for_places() {
  const auto keys =
      core::to_vector(files_.files() | std::views::transform(&AddFile::key));
  std::ranges::for_each(keys,
                        [this](std::uint64_t key) { look_for_places(key); });
}

void AddData::look_for_places(std::uint64_t key) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->status != AddStatus::needs_options or
      not file->form) {
    return;
  }
  const auto* const run = std::get_if<view::RunForm>(&*file->form);
  if (run == nullptr or view::places_of(*run) != nullptr) {
    return;
  }
  const auto question = view::question_of(*run);
  if (question == file->look.asked) {
    return;  // it is looked at, or nothing can be
  }
  stop(file->look);
  file->look = {.asked = question};
  if (question) {
    file->look.due = timers_.make_timer([this, key] { start_look(key); });
    file->look.due->start(look_delay);
  }
}

void AddData::start_look(std::uint64_t key) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or not file->look.asked) {
    return;
  }
  const view::PlaceQuestion question = *file->look.asked;
  auto work = [path = to_path(file->path),
               question](const io::ReadContext& ctx) {
    return find_places(path, question, ctx);
  };
  const auto found = [this, key,
                      question](QFuture<QueuedRead<view::PlaceAnswer>> future) {
    if (not future.isCanceled()) {
      on_places(key, question, providers::take_finished(future));
    }
  };
  PlaceLook& look = file->look;
  if (question.station_file) {
    look.pool_stop = std::make_shared<std::atomic<bool>>(false);
    look.watcher = watch(
        *this, start_on_global_pool(std::move(work), look.pool_stop), [] {},
        found);
  } else {
    const auto posted = queue_.read(std::move(work));
    look.queued_stop = posted.stop;
    look.watcher = watch(*this, posted.result, [] {}, found);
  }
}

void AddData::on_places(std::uint64_t key, const view::PlaceQuestion& question,
                        QueuedRead<view::PlaceAnswer> places) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->look.asked != question) {
    return;
  }
  retire(*this, file->look.watcher);
  auto* const run =
      file->form ? std::get_if<view::RunForm>(&*file->form) : nullptr;
  if (run == nullptr) {
    return;
  }
  if (not places) {
    // Not of the answer, for which find_places has a value: it threw.
    finish(key, AddStatus::unreadable, one_line(to_message(places.error())));
    return;
  }
  run->places = *std::move(places);
  files_.changed(key);
  Q_EMIT filesChanged();
}

void AddData::read(std::uint64_t key, const view::LayerPlan& plan) {
  if (view::reads_netcdf(plan)) {
    read_on_queue(key, plan);
  } else {
    read_on_pool(key, plan);
  }
}

void AddData::read_on_queue(std::uint64_t key, const view::LayerPlan& plan) {
  const AddFile* const file = files_.find(key);
  follow_on_queue(key,
                  queue_.read([path = to_path(file->path),
                               plan](const io::ReadContext& ctx) {
                    return read_file(plan, path, ctx);
                  }),
                  AddStatus::reading,
                  [this, key, plan](QueuedRead<FileRead> read) {
                    on_read(key, plan, std::move(read));
                  });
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
  ++running_reads_;
  file->holds_pool_slot = true;
  run_on_pool(
      key,
      [path = to_path(file->path), plan](const io::ReadContext& ctx) {
        return read_file(plan, path, ctx);
      },
      [this, key, plan](QueuedRead<FileRead> read) {
        on_read(key, plan, std::move(read));
      });
  // Admitted: it runs now.
  set_status(key, AddStatus::reading);
}

void AddData::on_failed(std::uint64_t key, const ReadError& error) {
  const auto* const of_file = std::get_if<io::Error>(&error);
  // A stop seen by the reader: the user's cancel, already shown.
  if (of_file != nullptr and std::holds_alternative<io::Cancelled>(*of_file)) {
    finish(key, AddStatus::cancelled, QString{});
    return;
  }
  AddFile* const file = files_.find(key);
  const auto* const run =
      file->form ? std::get_if<view::RunForm>(&*file->form) : nullptr;
  if (run != nullptr and of_file != nullptr) {
    if (const auto option = view::option_at_fault(*of_file)) {
      view::RunForm again = *run;
      again.refused =
          view::RunForm::Refusal{.option = *option, .error = *of_file};
      ask(key, std::move(again));
      return;
    }
  }
  QString message = one_line(to_message(error));
  if (run != nullptr and of_file != nullptr and is_too_large(*of_file)) {
    message += u' ' + size_text(*run);
  }
  finish(key, AddStatus::unreadable, std::move(message));
}

void AddData::on_read(std::uint64_t key, const view::LayerPlan& plan,
                      QueuedRead<FileRead> read) {
  if (not read) {
    on_failed(key, read.error());
    return;
  }
  AddFile* const file = files_.find(key);
  file->warnings = read->warnings.size();
  file->message = warnings_text(read->warnings);
  std::visit(core::Overloaded{
                 [&](StationsOfKind stations) {
                   build(key, plan, std::move(stations));
                 },
                 // Nothing more is made of marks.
                 [&](std::shared_ptr<const view::MarkContent> marks) {
                   on_built(key, {.layer = std::move(marks), .plan = plan});
                 }},
             std::move(read->content));
}

void AddData::build(std::uint64_t key, const view::LayerPlan& plan,
                    StationsOfKind stations) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->building = true;
  const QFuture<StationContentBuild> build = QtConcurrent::run(
      QThreadPool::globalInstance(),
      [id = file->layer, stations = std::move(stations)]() mutable noexcept {
        return build_station_content(id, stations.kind,
                                     std::move(stations.table));
      });
  file->watcher = watch(
      *this, build, [] {},
      [this, key, stage, plan](QFuture<StationContentBuild> future) {
        AddFile* const f = files_.find(key);
        if (f == nullptr or f->stage != stage or not view::pending(f->status)) {
          return;  // cancelled while it was built: not added
        }
        retire(*this, f->watcher);
        StationContentBuild built = providers::take_finished(future);
        if (not built) {
          finish(key, AddStatus::unreadable,
                 one_line(to_message(ReadError{built.error()})));
          return;
        }
        on_built(key, {.layer = *std::move(built), .plan = plan});
      });
  set_status(key, AddStatus::reading);
  files_.changed(key);  // "Preparing the layer…"
}

void AddData::on_built(std::uint64_t key, BuiltFile built) {
  AddFile* const file = files_.find(key);
  file->building = false;
  file->built = std::move(built);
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
    std::optional<BuiltFile> built = std::exchange(file->built, std::nullopt);
    if (not built) {
      return;  // the first file under way is not built yet
    }
    const view::LayerPlan plan = std::move(built->plan);
    const view::LayerId id = file->layer;
    QString name = file->name;
    QString message = file->message;
    const std::size_t warnings = file->warnings;
    // The file ends first: the layer's signals find it added.
    end(key, AddStatus::added, std::move(message), warnings);
    std::visit(
        core::Overloaded{
            [&](std::shared_ptr<const StationContent> stations) {
              if (std::holds_alternative<view::RunPlan>(plan)) {
                projects_.add(std::move(name),
                              model_layer(std::move(stations), plan,
                                          projects_.next_color()));
              } else {
                projects_.add(std::move(name), std::move(stations));
              }
            },
            [&](std::shared_ptr<const view::MarkContent> marks) {
              projects_.add(
                  id, std::move(name),
                  MarkLayer{
                      .data = std::move(marks),
                      .classes = std::get<view::MarksPlan>(plan).classes});
            }},
        std::move(built->layer));
  }
}

void AddData::admit_waiting() {
  while (running_reads_ < text_read_limit() and not waiting_reads_.empty()) {
    const WaitingRead next = std::move(waiting_reads_.front());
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
