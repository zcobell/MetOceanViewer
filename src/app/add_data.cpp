// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/add_data.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QFileInfo>
#include <QFuture>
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
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/display_setting.hpp"
#include "mov/app/hwm_options.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/message.hpp"
#include "mov/app/model_inspection.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/place_looks.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/task_watch.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/layer_looks.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

namespace {

using view::AddStatus;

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

/// An answer to what `file` asks does not go with it.
[[nodiscard]] bool is_wrong(const AddFile& file) {
  return file.status == AddStatus::needs_options and file.form and
         view::state_of(*file.form) == view::FormState::wrong;
}

[[nodiscard]] bool is_complete(const AddFile& file) {
  return file.status == AddStatus::needs_options and file.form and
         view::state_of(*file.form) == view::FormState::complete;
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

/// The layer of `data`: a run is a model. An error is why the settings do not
/// fit the file.
[[nodiscard]] std::expected<StationLayer, core::SettingsError> layer_of(
    std::shared_ptr<const StationContent> data, bool is_run,
    const core::SeriesSettings& settings, const view::LayerLooks& looks) {
  return StationLayer::make(
      std::move(data),
      is_run ? view::LayerRole::model : view::LayerRole::observations,
      looks.color.value_or(view::next_palette_slot({})), looks.line,
      settings.fields());
}

/// How the layer of `file` looks: as the session has it that names the file.
[[nodiscard]] view::LayerLooks looks_of(const AddFile& file) {
  return file.from_session ? file.from_session->looks : view::LayerLooks{};
}

/// The name of the file itself, for a layer of marks.
[[nodiscard]] std::string own_name(const AddFile& file) {
  return (file.from_session ? import_words::own_name(file.from_session->file)
                            : file.name)
      .toStdString();
}

/// A session that a file still under way is of.
[[nodiscard]] bool is_told_to(const AddFile& session,
                              const std::vector<AddFile>& files) {
  return session.status == AddStatus::imported and
         std::ranges::any_of(files, [&](const AddFile& file) {
           return file.from_session and
                  file.from_session->session == session.key and
                  view::pending(file.status);
         });
}

/// Reads the output of ADCIRC at `path`.
[[nodiscard]] StationsRead read_run(const view::RunPlan& plan,
                                    const std::filesystem::path& path,
                                    const io::ReadContext& ctx) {
  return std::visit(
      core::Overloaded{[&](const view::AsciiRead& ascii) {
                         return io::read_adcirc_ascii(path, ascii.station_file,
                                                      ascii.crs, ascii.request,
                                                      ctx, ascii.axes);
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

/// `done`, with `warnings` warnings: "Added, with a warning".
[[nodiscard]] QString warned_text(const QString& done, std::size_t warnings) {
  if (warnings == 1) {
    return QStringLiteral("%1, with a warning").arg(done);
  }
  return warnings > 0
             ? QStringLiteral("%1, with %2 warnings").arg(done).arg(warnings)
             : done;
}

/// The status line of a file that a session names and that is not here.
[[nodiscard]] QString away_text(const AddFile& file) {
  return file.status == AddStatus::elsewhere
             ? QStringLiteral("On another computer")
             : QStringLiteral("Not found");
}

/// The status line of a file that is looked for.
[[nodiscard]] QString looking_text(const AddFile& file) {
  return QStringLiteral("Looking in “%1”…")
      .arg(file.from_session ? file.from_session->looked_in : QString{});
}

/// The status line of a file that asks something.
[[nodiscard]] QString options_text(const AddFile& file) {
  return is_wrong(file) or file.held ? QStringLiteral("Check the options")
                                     : QStringLiteral("Needs options");
}

/// The status line of a file whose stage waits for its turn.
[[nodiscard]] QString waiting_text(const AddFile& file,
                                   const QString& blocker) {
  return file.on_queue and not blocker.isEmpty()
             ? QStringLiteral("Waiting for %1, which isn't responding")
                   .arg(blocker)
             : QStringLiteral("Waiting");
}

/// The status line of a file; `blocker` names the file the queue waits
/// for, if one stopped responding.
[[nodiscard]] QString status_text(const AddFile& file, const QString& blocker) {
  switch (file.status) {
    case AddStatus::queued:
      return waiting_text(file, blocker);
    case AddStatus::detecting:
    case AddStatus::reading:
      return running_text(file);
    case AddStatus::looking:
      return looking_text(file);
    case AddStatus::needs_options:
      return options_text(file);
    case AddStatus::added:
      return warned_text(QStringLiteral("Added"), file.warnings);
    case AddStatus::imported:
      return warned_text(QStringLiteral("Imported"), file.warning_count());
    case AddStatus::missing:
    case AddStatus::elsewhere:
      return away_text(file);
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

/// The success toast of a batch that added the files `added`, and `notes`, what
/// its sessions have to say.
[[nodiscard]] Toast added_toast(const QStringList& added,
                                const QStringList& notes) {
  const QString body =
      QStringLiteral("%1 %2 on the map.")
          .arg(names_text(added), added.size() == 1 ? QStringLiteral("is")
                                                    : QStringLiteral("are"));
  return Toast{
      .kind = Toast::Kind::success,
      .message = {.title =
                      added.size() == 1
                          ? QStringLiteral("Added 1 file")
                          : QStringLiteral("Added %1 files").arg(added.size()),
                  .body = (QStringList{body} + notes).join(QLatin1Char{' '}),
                  .details = {}},
      .origin = std::nullopt};
}

/// The files of `files` in `status`, by name.
[[nodiscard]] QStringList names_in(const std::vector<AddFile>& files,
                                   AddStatus status) {
  return to_list(files | std::views::filter([status](const AddFile& file) {
                   return file.status == status;
                 }) |
                 std::views::transform(&AddFile::name));
}

/// The toast of a dialog that closes over files that waited for the user;
/// nullopt when none did.
[[nodiscard]] std::optional<Toast> dropped_toast(
    const std::vector<AddFile>& files) {
  const QStringList asking = names_in(files, AddStatus::needs_options);
  const QStringList missing = names_in(files, AddStatus::missing);
  const QStringList elsewhere = names_in(files, AddStatus::elsewhere);
  const qsizetype count = asking.size() + missing.size() + elsewhere.size();
  if (count == 0) {
    return std::nullopt;
  }
  QStringList why;
  if (not asking.isEmpty()) {
    why << QStringLiteral("%1 still needed options.").arg(names_text(asking));
  }
  if (not missing.isEmpty()) {
    why << (missing.size() == 1 ? QStringLiteral("%1 was not found.")
                                : QStringLiteral("%1 were not found."))
               .arg(names_text(missing));
  }
  if (not elsewhere.isEmpty()) {
    why << (elsewhere.size() == 1
                ? QStringLiteral("%1 is on another computer.")
                : QStringLiteral("%1 are on another computer."))
               .arg(names_text(elsewhere));
  }
  return Toast{
      .kind = Toast::Kind::info,
      .message =
          {.title = count == 1
                        ? QStringLiteral("1 file was not added")
                        : QStringLiteral("%1 files were not added").arg(count),
           .body = why.join(QLatin1Char{' '}),
           .details = {}},
      .origin = std::nullopt};
}

}  // namespace

std::filesystem::path path_of(const AddFile& file) {
  return std::filesystem::path{file.path.toStdU16String()};
}

const view::RunForm* run_asked(const AddFile& file) {
  return file.status == AddStatus::needs_options and file.form
             ? std::get_if<view::RunForm>(&*file.form)
             : nullptr;
}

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
      return file.told();
    case PendingRole:
      return view::pending(file.status);
    case RunningRole:
      return file.status == AddStatus::detecting or
             file.status == AddStatus::reading or
             file.status == AddStatus::looking;
    case WrongRole:
      return is_wrong(file);
    case HasWarningsRole:
      return file.warning_count() > 0;
    default:
      return {};
  }
}

QHash<int, QByteArray> AddFileListModel::roleNames() const {
  return {{NameRole, "name"},
          {KindRole, "kind"},
          {StatusRole, "status"},
          {StatusTextRole, "statusText"},
          {MessageRole, "message"},
          {PendingRole, "pending"},
          {RunningRole, "running"},
          {WrongRole, "wrong"},
          {HasWarningsRole, "hasWarnings"}};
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

void AddFileListModel::append(std::vector<AddFile> files) {
  if (files.empty()) {
    return;
  }
  const int row = rowCount({});
  beginInsertRows({}, row, row + static_cast<int>(files.size()) - 1);
  std::ranges::move(files, std::back_inserter(files_));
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
static_assert(mirrors<AddFileListModel::Status::Looking, AddStatus::looking>);
static_assert(
    mirrors<AddFileListModel::Status::NeedsOptions, AddStatus::needs_options>);
static_assert(mirrors<AddFileListModel::Status::Added, AddStatus::added>);
static_assert(mirrors<AddFileListModel::Status::Imported, AddStatus::imported>);
static_assert(mirrors<AddFileListModel::Status::Missing, AddStatus::missing>);
static_assert(
    mirrors<AddFileListModel::Status::Elsewhere, AddStatus::elsewhere>);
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

AddData::AddData(const AddDataServices& services, QObject* parent)
    : ToastSource{parent},
      queue_{services.queue},
      projects_{services.projects},
      toasts_{services.toasts},
      timers_{services.timers},
      display_{services.display},
      settings_{services.settings},
      looks_{files_, services.queue, services.timers},
      legacy_{files_, services.range},
      selected_{files_},
      marks_{selected_, services.settings},
      run_{files_, selected_, services.clock},
      progress_timer_{services.timers.make_timer([this] {
        if (pendingCount() > 0 and not dialog_open_) {
          progress_shown_ = true;
          toasts_.post(progress_toast());
        }
      })} {
  // Whatever changes in the list can change the counts.
  QObject::connect(&files_, &QAbstractItemModel::dataChanged, this,
                   &AddData::filesChanged);
  QObject::connect(&files_, &QAbstractItemModel::rowsInserted, this,
                   &AddData::filesChanged);
  QObject::connect(&files_, &QAbstractItemModel::rowsRemoved, this,
                   &AddData::filesChanged);
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &AddData::on_pane_changed);
  QObject::connect(&looks_, &PlaceLooks::failed, this,
                   [this](quint64 key, const Message& message) {
                     finish(key, AddStatus::unreadable, one_line(message));
                   });
  QObject::connect(&looks_, &PlaceLooks::queueBlocked, this,
                   &AddData::on_queue_blocked);
  QObject::connect(&legacy_, &LegacySessions::fileFound, this,
                   &AddData::detect);
  QObject::connect(&legacy_, &LegacySessions::lookEnded, this,
                   &AddData::after_end);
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

QStringList AddData::legacySessionNameFilters() {
  return to_list(view::legacy_session_name_filters() |
                 std::views::transform(to_qstring));
}

void AddData::addFiles(const QList<QUrl>& urls) {
  add_files(core::to_vector(urls | std::views::filter(&QUrl::isLocalFile) |
                            std::views::transform([](const QUrl& url) {
                              return NewFile{.path = url.toLocalFile()};
                            })));
}

namespace {

/// How a file comes into the list.
struct Start {
  QString name;
  AddStatus status;
  QString message;
};

/// A file that a session names was looked for already, on a worker. It is not
/// looked at here: it can be on another computer.
[[nodiscard]] Start start_of(const NewFile& file) {
  if (const auto& entry = file.from_session) {
    const auto away = away_status(entry->place);
    return {.name = import_words::file_name(entry->looks.name, entry->file),
            .status = away.value_or(AddStatus::queued),
            .message = away ? import_words::not_here(entry->file) : QString{}};
  }
  const QFileInfo info{file.path};
  const bool folder = info.isDir();
  return {.name = info.fileName().isEmpty() ? file.path : info.fileName(),
          .status = folder ? AddStatus::folder : AddStatus::queued,
          .message = folder ? QStringLiteral("Add the files inside it instead.")
                            : QString{}};
}

}  // namespace

void AddData::add_files(const std::vector<NewFile>& files) {
  const auto listed = [this](const NewFile& file) {
    const Start start = start_of(file);
    return AddFile{
        .key = next_key_++,
        .name = start.name,
        .path = file.path,
        .status = start.status,
        .kind = std::nullopt,
        .message = start.message,
        .warnings = 0,
        .silent = not dialog_open_,
        .stage = 0,
        // Reserved now: the layers join in the order the files came.
        .layer = projects_.reserve_id(),
        .seed = file.seed,
        .from_session = file.from_session,
    };
  };
  std::vector<AddFile> added =
      core::to_vector(files | std::views::transform(listed));
  if (added.empty()) {
    return;
  }
  const auto to_detect =
      core::to_vector(added | std::views::filter([](const AddFile& file) {
                        return file.status == AddStatus::queued;
                      }) |
                      std::views::transform(&AddFile::key));
  files_.append(std::move(added));
  std::ranges::for_each(to_detect, [this](std::uint64_t key) { detect(key); });
  if (not dialog_open_ and not to_detect.empty()) {
    start_batch();
  }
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
  run_.added(file);
  files_.find(key)->held = false;
  // Before the read, whose first change moves the pane on.
  if (row == selected_.row()) {
    selected_.release();
  }
  read(key, *plan);
}

void AddData::addAll() {
  // By key: a signal of one's start can change the list, and what the pane
  // shows meanwhile is not seen.
  const auto keys_of = [this](auto wanted) {
    return core::to_vector(files_.files() | std::views::filter(wanted) |
                           std::views::transform(&AddFile::key));
  };
  const auto goes = [](const AddFile& file) {
    return file.seen or view::may_go_unseen(*file.form);
  };
  const auto ready = keys_of(
      [&](const AddFile& file) { return is_complete(file) and goes(file); });
  const auto held = keys_of([&](const AddFile& file) {
    return is_complete(file) and not goes(file);
  });
  std::ranges::for_each(held, [this](std::uint64_t key) {
    files_.find(key)->held = true;
    files_.changed(key);
  });
  std::ranges::for_each(ready, [this](std::uint64_t key) {
    if (const auto row = files_.row_of(key)) {
      add(*row);
    }
  });
  if (not held.empty()) {
    selected_.choose(files_.row_of(held.front()).value_or(-1));
  }
}

void AddData::openAnyway(quint64 file) {
  const AddFile* const wanted = files_.find(file);
  if (wanted == nullptr or wanted->status != AddStatus::elsewhere) {
    return;
  }
  selected_.choose(files_.row_of(file).value_or(-1));
  files_.find(file)->message.clear();
  detect(file);
}

void AddData::lookInFolder(const QUrl& folder) {
  legacy_.look_in_folder(folder);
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
  const std::optional<Toast> dropped = dropped_toast(files_.files());
  // First, so that a file that the pane moves on to is not seen.
  set_dialog_open(false);
  // The files that ended go; those under way go on, as a batch. So does the
  // session that they are of, which hears what becomes of them; what it said
  // so far was seen.
  files_.remove_if([this](const AddFile& file) {
    return not view::pending(file.status) and
           not is_told_to(file, files_.files());
  });
  files_.update_each([](AddFile& file) {
    file.silent = true;
    if (file.imported) {
      file.imported->report.seen();
    }
  });
  run_.closed();
  if (pendingCount() > 0) {
    start_batch();
  }
  if (dropped) {
    toasts_.post(*dropped);
  }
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
  return static_cast<int>(std::ranges::count_if(files_.files(), &is_complete));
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
                   {.status = file.status, .warnings = file.warning_count()});
      }));
}

// ---- The stages ----
//
// A stage changes its file through files_.find() and redraws it last
// (set_status, finish): a signal can change the list, so no AddFile* is
// held across one.

bool AddData::is_at(std::uint64_t key, std::uint64_t stage) const {
  const AddFile* const file = files_.find(key);
  return file != nullptr and file->stage == stage and
         view::pending(file->status);
}

template <class V, class OnValue>
void AddData::follow_on_queue(std::uint64_t key,
                              const providers::Posted<QueuedRead<V>>& posted,
                              AddStatus running, OnValue on_value) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->queued_stop = posted.stop;
  file->queued_future = QFuture<void>{posted.result};
  file->on_queue = true;
  watch(
      *this, posted.result,
      [this, key, stage, running] { on_running(key, stage, running); },
      [this, key, stage,
       on_value = std::move(on_value)](QFuture<QueuedRead<V>> future) {
        if (not is_at(key, stage)) {
          return;  // cancelled, or the list let it go
        }
        AddFile* const f = files_.find(key);
        f->watchdog.reset();
        f->on_queue = false;
        f->not_responding = false;
        if (future.isCanceled()) {
          finish(key, AddStatus::cancelled, QString{});
          return;
        }
        on_value(providers::take_finished(future));
      });
  set_status(key, AddStatus::queued);
}

template <class Work, class OnStart, class OnValue, class OnEnd>
void AddData::run_on_pool(std::uint64_t key, Work work, OnStart on_start,
                          OnValue on_value, OnEnd on_end) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->pool_stop = std::make_shared<std::atomic<bool>>(false);
  watch(
      *this, start_on_global_pool(std::move(work), file->pool_stop),
      [on_start = std::move(on_start), stage] { on_start(stage); },
      [this, key, stage, on_value = std::move(on_value),
       on_end = std::move(on_end)](auto future) {
        if (is_at(key, stage)) {
          AddFile* const f = files_.find(key);
          f->watchdog.reset();
          f->not_responding = false;
          on_value(providers::take_finished(future));
        }
        on_end();
      });
}

void AddData::detect(std::uint64_t key) {
  follow_on_queue(key, queue_.detect(path_of(*files_.find(key))),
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
  legacy_.told_kind(key, kind);
  const view::FileKindInfo& info = view::file_kind(kind);
  switch (info.route) {
    case view::AddRoute::read_netcdf:
    case view::AddRoute::read_text:
      read(key, view::AsDetected{kind});
      return;
    case view::AddRoute::read_marks:
      ask(key, view::hwm_form(display_.units(),
                              settings_.current().preferences.hwm_classes));
      return;
    case view::AddRoute::inspect_netcdf:
    case view::AddRoute::inspect_text:
      inspect(key, info.route);
      return;
    case view::AddRoute::import_legacy_session:
      import_legacy_session(key);
      return;
    case view::AddRoute::later:
      finish(key, AddStatus::later, to_qstring(info.reason));
      return;
    case view::AddRoute::unreadable:
      break;
  }
  finish(key, AddStatus::unreadable, to_qstring(info.reason));
}

void AddData::import_legacy_session(std::uint64_t key) {
  if (files_.find(key)->from_session) {
    // It could name itself.
    finish(key, AddStatus::unreadable,
           QStringLiteral("A session that another one names isn't imported."));
    return;
  }
  follow_on_queue(
      key,
      queue_.look(
          [path = path_of(*files_.find(key))](const io::ReadContext& ctx) {
            return LegacySessions::read(path, ctx);
          }),
      AddStatus::reading, [this, key](QueuedRead<ReadSession> read) {
        on_legacy_session(key, std::move(read));
      });
}

void AddData::on_legacy_session(std::uint64_t key,
                                QueuedRead<ReadSession> read) {
  if (not read) {
    on_failed(key, read.error());
    return;
  }
  // The files first: a session that ends with none under way ends its batch.
  add_files(legacy_.take(key, *std::move(read)));
  finish(key, AddStatus::imported, QString{});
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
          [&](const view::HwmPlan& marks) {
            return io::read_hwm_csv(path, core::length_unit(marks.unit), ctx)
                .transform(
                    [&](io::Read<std::vector<core::HighWaterMark>> read) {
                      return FileRead{
                          .content = HwmRead{.marks = std::move(read.value),
                                             .unit = marks.unit,
                                             .classes = marks.classes},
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
  file->seen = false;
  file->held = false;
  finish(key, AddStatus::needs_options, QString{});
}

// ---- An output of ADCIRC ----

void AddData::inspect(std::uint64_t key, view::AddRoute route) {
  const auto found = [this, key](QueuedRead<view::RunForm> form) {
    on_inspected(key, std::move(form));
  };
  const AddFile& file = *files_.find(key);
  const KnownOfRun known{.proposed = run_.proposed(), .seed = file.seed};
  std::filesystem::path path = path_of(file);
  if (route == view::AddRoute::inspect_netcdf) {
    follow_on_queue(key,
                    queue_.look([path = std::move(path),
                                 known](const io::ReadContext& ctx) {
                      return inspect_netcdf_run(path, known, ctx);
                    }),
                    AddStatus::detecting, found);
    return;
  }
  run_on_pool(
      key,
      [path = std::move(path), known](const io::ReadContext& ctx) {
        return inspect_ascii_run(path, known, ctx);
      },
      [this, key](std::uint64_t stage) {
        on_running(key, stage, AddStatus::detecting);
      },
      found, [] {});
  set_status(key, AddStatus::queued);
}

void AddData::on_inspected(std::uint64_t key, QueuedRead<view::RunForm> found) {
  if (not found) {
    on_failed(key, found.error());
    return;
  }
  legacy_.told_run(key, *found);
  const AddFile& file = *files_.find(key);
  if (const auto* const before =
          file.form ? std::get_if<view::RunForm>(&*file.form) : nullptr) {
    // Looked into again: the user looks again too.
    ask(key, view::answered_before(*std::move(found), *before));
    return;
  }
  const auto plan = view::plan_of(view::AddForm{*found});
  if (not plan or view::asks(*found)) {
    ask(key, run_.shared_with(*found));
    return;
  }
  files_.find(key)->form = *std::move(found);
  read(key, *plan);
}

void AddData::on_pane_changed() {
  const AddFile* const shown = selected_.file();
  if (dialog_open_ and shown != nullptr and
      shown->status == AddStatus::needs_options) {
    files_.find(shown->key)->seen = true;
  }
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
  follow_on_queue(
      key,
      queue_.read([path = path_of(*file), plan](const io::ReadContext& ctx) {
        return read_file(plan, path, ctx);
      }),
      AddStatus::reading, [this, key, plan](QueuedRead<FileRead> read) {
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
  ++running_reads_;
  run_on_pool(
      key,
      [path = path_of(*files_.find(key)), plan](const io::ReadContext& ctx) {
        return read_file(plan, path, ctx);
      },
      [](std::uint64_t /*stage*/) {},
      [this, key, plan](QueuedRead<FileRead> read) {
        on_read(key, plan, std::move(read));
      },
      [this] { free_pool_slot(); });
  // Admitted: it runs now.
  set_status(key, AddStatus::reading);
}

void AddData::free_pool_slot() {
  --running_reads_;
  admit_waiting();
}

void AddData::on_failed(std::uint64_t key, const ReadError& error) {
  if (is_stopped(error)) {
    finish(key, AddStatus::cancelled, QString{});
    return;
  }
  const AddFile& file = *files_.find(key);
  const auto* const run =
      file.form ? std::get_if<view::RunForm>(&*file.form) : nullptr;
  const auto* const of_file = std::get_if<io::Error>(&error);
  if (run != nullptr and of_file != nullptr) {
    if (const auto question = view::question_at_fault(*run, *of_file)) {
      view::RunForm again = *run;
      again.refused =
          view::RunForm::Refusal{.question = *question, .error = *of_file};
      ask(key, std::move(again));
      return;
    }
    if (file.kind and view::is_of_station_count(*of_file)) {
      // It changed since. The user sees what it is now, so this ends.
      inspect(key, view::file_kind(*file.kind).route);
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
  std::visit(
      core::Overloaded{
          [&](StationsOfKind stations) {
            build(
                key, plan,
                [id = file->layer,
                 stations = std::move(stations)]() mutable noexcept {
                  return build_station_content(id, stations.kind,
                                               std::move(stations.table));
                },
                [this, key, plan](std::shared_ptr<const StationContent> made) {
                  on_stations(key, plan, std::move(made));
                });
          },
          [&](HwmRead marks) {
            build(
                key, plan,
                [id = file->layer, name = own_name(*file),
                 marks = std::move(marks)]() mutable noexcept {
                  return HwmLayer::make(id,
                                        {.file = std::move(name),
                                         .marks = std::move(marks.marks),
                                         .unit = marks.unit},
                                        marks.classes);
                },
                [this, key](HwmLayer made) { on_built(key, std::move(made)); });
          }},
      std::move(read->content));
}

template <class Make, class OnMade>
void AddData::build(std::uint64_t key, const view::LayerPlan& plan, Make make,
                    OnMade on_made) {
  AddFile* const file = files_.find(key);
  const std::uint64_t stage = ++file->stage;
  file->building = true;
  // It keeps the place of its read.
  const bool has_slot = not view::reads_netcdf(plan);
  if (has_slot) {
    ++running_reads_;
  }
  using Made = std::invoke_result_t<Make&>;
  const QFuture<Made> build =
      QtConcurrent::run(QThreadPool::globalInstance(), std::move(make));
  watch(
      *this, build, [] {},
      [this, key, stage, has_slot,
       on_made = std::move(on_made)](QFuture<Made> future) {
        if (is_at(key, stage)) {  // else cancelled while it was built
          if (Made made = providers::take_finished(future)) {
            on_made(*std::move(made));
          } else {
            finish(key, AddStatus::unreadable,
                   one_line(to_message(ReadError{made.error()})));
          }
        }
        if (has_slot) {
          free_pool_slot();
        }
      });
  set_status(key, AddStatus::reading);
  files_.changed(key);  // "Preparing the layer…"
}

void AddData::on_stations(std::uint64_t key, const view::LayerPlan& plan,
                          std::shared_ptr<const StationContent> stations) {
  const AddFile& file = *files_.find(key);
  const std::shared_ptr<const core::StationTable> table = stations->table;
  const std::span<const core::SeriesMeta> schema = table->schema();
  const bool is_run = std::holds_alternative<view::RunPlan>(plan);
  const auto as_imported = [&](const core::SeriesSettings& settings) {
    if (not file.from_session) {
      return settings;
    }
    const view::ImportedSeries series = view::imported_series(
        schema, settings, file.from_session->drawn, is_run);
    legacy_.told_series(key, series, schema);
    return series.settings;
  };
  auto made = view::settings_of(plan, schema)
                  .transform(as_imported)
                  .and_then([&](const core::SeriesSettings& settings) {
                    return layer_of(std::move(stations), is_run, settings,
                                    looks_of(*files_.find(key)));
                  });
  if (not made) {
    finish(key, AddStatus::unreadable, layer_words::fault(made.error().fault));
    return;
  }
  on_built(key, *std::move(made));
}

void AddData::on_built(std::uint64_t key, BuiltLayer built) {
  AddFile* const file = files_.find(key);
  file->building = false;
  file->built = std::move(built);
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
    const view::LayerLooks looks = looks_of(*file);
    const QString given = import_words::layer_name(looks.name);
    QString name = given.isEmpty() ? file->name : given;
    QString message = file->message;
    const std::size_t warnings = file->warnings;
    // The file ends first: the layer's signals find it added.
    end(key, AddStatus::added, std::move(message), warnings);
    std::visit(
        core::Overloaded{[&](StationLayer stations) {
                           if (not looks.color) {
                             stations.set_color(projects_.next_color());
                           }
                           projects_.add(std::move(name), std::move(stations));
                         },
                         [&](HwmLayer marks) {
                           projects_.add(std::move(name), std::move(marks));
                         }},
        *std::move(built));
    projects_.setShown(projects_.count() - 1, looks.shown);
    legacy_.told_added(key);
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

void AddData::on_running(std::uint64_t key, std::uint64_t stage,
                         AddStatus status) {
  if (not is_at(key, stage)) {
    return;
  }
  AddFile* const file = files_.find(key);
  file->watchdog =
      timers_.make_timer([this, key, stage] { on_watchdog(key, stage); });
  file->watchdog->start(not_responding);
  set_status(key, status);
}

void AddData::on_watchdog(std::uint64_t key, std::uint64_t stage) {
  if (not is_at(key, stage)) {
    return;
  }
  AddFile* const file = files_.find(key);
  file->not_responding = true;
  const bool on_queue = file->on_queue;
  const QFuture<void> task = file->queued_future;
  files_.changed(key);
  if (on_queue) {
    on_queue_blocked(key, task);
  }
}

void AddData::on_queue_blocked(std::uint64_t key, const QFuture<void>& task) {
  const AddFile* const file = files_.find(key);
  if (file == nullptr) {
    return;
  }
  // The task may run on after the file's Cancel: the queue is free only when
  // the task ends.
  blocker_ = key;
  watch(
      *this, task, [] {},
      [this, key](const QFuture<void>& /*task*/) {
        if (blocker_ == key) {
          blocker_.reset();
          files_.set_queue_blocker({});
        }
      });
  files_.set_queue_blocker(file->name);
}

// ---- State ----

void AddData::set_status(std::uint64_t key, view::AddStatus status) {
  AddFile* const file = files_.find(key);
  if (file == nullptr or file->status == status) {
    return;
  }
  file->status = status;
  files_.changed(key);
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
  file->watchdog.reset();
  file->queued_stop = {};
  file->pool_stop.reset();
  file->built.reset();
  file->building = false;
  file->on_queue = false;
  file->not_responding = false;
  file->message = std::move(message);
  file->warnings = warnings;
  file->status = status;
  // A session's file that is not here is where it was, with the reason: the
  // user can look elsewhere, or try again. Not without the dialog, which it
  // would open against the Cancel in the toast.
  const bool not_read = status == AddStatus::unreadable or
                        (status == AddStatus::cancelled and dialog_open_);
  if (not_read) {
    LegacySessions::put_back(*file);
  }
  files_.changed(key);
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
  const auto batch = core::to_vector(
      files_.files() | std::views::filter(&AddFile::silent) |
      std::views::transform([](const AddFile& file) {
        return view::AddOutcome{.status = file.status,
                                .warnings = file.warning_count()};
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
  const QStringList notes =
      to_list(files_.files() | std::views::filter([](const AddFile& file) {
                return file.silent and file.imported;
              }) |
              std::views::transform([](const AddFile& file) {
                return file.imported->report.notes();
              }) |
              std::views::join);
  files_.remove_if([](const AddFile& file) { return file.silent; });
  progress_timer_->stop();
  const bool shown = std::exchange(progress_shown_, false);
  if (added.isEmpty()) {
    if (shown) {
      withdraw(RequestGeneration{batch_});
    }
    return;  // every file was cancelled
  }
  Toast done = added_toast(added, notes);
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
    on_pane_changed();
  }
  Q_EMIT dialogOpenChanged();
}

}  // namespace mov::app
