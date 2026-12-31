// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QFuture>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/hwm_options.hpp"
#include "mov/app/import_report.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/place_looks.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/layer_looks.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

class NetcdfQueue;
class NotificationListModel;
class RangeField;
class ProjectLayerListModel;
class DisplaySetting;
class SettingsStore;

/// A layer made off the GUI thread. That of stations still has no color of its
/// own: it gets the next free one as it joins the others.
using BuiltLayer = std::variant<StationLayer, HwmLayer>;

/// How the look for a file's stations goes (PlaceLooks).
enum class LookState : std::uint8_t {
  /// There is none, or it waits for its turn.
  none,
  running,
  not_responding,
};

/// What a session of MetOceanViewer 4 says of a file that it names.
struct SessionEntry {
  /// The session's key in the list.
  std::uint64_t session;
  io::LegacyPath file;
  std::optional<io::LegacyPath> station_file;
  /// Where the file goes back to when it is found or opened and cannot be read.
  FilePlace place;
  view::LayerLooks looks;
  view::LegacyDrawing drawn;
  view::LegacyClaims claims;
  /// The folder that it is looked for in (AddStatus::looking).
  QString looked_in{};
};

/// A session of MetOceanViewer 4 itself.
struct ImportedSession {
  ImportReport report;
  /// The days that it showed, until the first of its layers joins: then they
  /// are the range.
  std::optional<core::TimeRange> days;
};

/// A file to add, and what is known of it from the session that names it.
struct NewFile {
  QString path;
  /// What a run is not asked. Every file of a session has one, for whether it
  /// is a run is seen later.
  std::optional<view::RunSeed> seed = std::nullopt;
  std::optional<SessionEntry> from_session = std::nullopt;
};

/// What AddData works with; each must outlive it.
struct AddDataServices {
  NetcdfQueue& queue;
  ProjectLayerListModel& projects;
  NotificationListModel& toasts;
  TimerSource& timers;
  const Clock& clock;
  /// The units a file of marks is asked for in.
  const DisplaySetting& display;
  /// The classes that a layer of marks starts with.
  const SettingsStore& settings;
  /// It is given the days that a session of MetOceanViewer 4 showed.
  RangeField& range;
};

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
  /// status. Empty for none, and for a session (imported).
  QString message;
  std::size_t warnings;
  /// It came while the dialog was closed: it belongs to the batch that is
  /// added silently, unless a file of it needs the dialog (decision 55).
  bool silent;
  /// Counts its stages (detection, inspection, read, build): a stage's result
  /// lands only while it is the current one, so a cancelled stage's is dropped.
  std::uint64_t stage;
  /// Its layer's id, reserved when it came: the layers are committed in
  /// the order their files came (rows and palette slots alike), whatever
  /// order their reads end in. A folder's goes unused: ids are never
  /// given twice, so a gap is harmless.
  view::LayerId layer;
  std::optional<view::RunSeed> seed = std::nullopt;
  std::optional<SessionEntry> from_session = std::nullopt;
  /// Of a session, whose report is what its row says.
  std::optional<ImportedSession> imported = std::nullopt;
  /// What is asked of the user (AddStatus::needs_options), with the answers;
  /// kept while the file is read, which can lead back to it. None for a kind
  /// that nothing is asked of.
  std::optional<view::AddForm> form = std::nullopt;
  /// The user was asked: a form can say all of itself.
  bool asked = false;
  /// The pane showed its form, as it is now but for answers that the user gave
  /// for the whole run.
  bool seen = false;
  /// Add all left it to the user: something in its form is to be looked at.
  bool held = false;
  LookState look = LookState::none;
  /// Its layer, built and waiting for the files before it to end.
  std::optional<BuiltLayer> built = std::nullopt;
  /// Its layer is being built (after the read): "Preparing the layer…".
  bool building = false;
  /// Its stage is on the netCDF queue: detection, the inspection of a netCDF
  /// file or its read. Waiting there, it says which file it waits for if one
  /// stopped responding.
  bool on_queue = false;
  /// Its stage has run past AddData::not_responding.
  bool not_responding = false;
  /// Stops its task on the netCDF queue.
  providers::TaskStop queued_stop = {};
  /// That task's future, to hear its end once it stops responding.
  QFuture<void> queued_future = {};
  /// Stops its task on the pool (polled by the reader).
  std::shared_ptr<std::atomic<bool>> pool_stop = nullptr;
  /// Fires when its stage has run for not_responding.
  std::unique_ptr<Timer> watchdog = nullptr;

  /// A session names it, and it is not there or nobody looked.
  [[nodiscard]] bool away() const {
    return status == view::AddStatus::missing or
           status == view::AddStatus::elsewhere;
  }
  /// What its row says under the status, and how many warnings that has.
  [[nodiscard]] QString told() const {
    return imported ? imported->report.text() : message;
  }
  [[nodiscard]] std::size_t warning_count() const {
    return imported ? imported->report.warning_count() : warnings;
  }
};
[[nodiscard]] std::filesystem::path path_of(const AddFile& file);
/// The form of a run that `file` asks; null for a file that asks none.
[[nodiscard]] const view::RunForm* run_asked(const AddFile& file);

/// The files of Add data's dialog (docs/gui-design.md §4.9), in the order
/// they came. AddData changes it; QML reads it and asks AddData. GUI
/// thread. Registered for QML by ui as the uncreatable type
/// `AddFileListModel`. Not final: QML's registration derives from it.
class AddFileListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  /// view::AddStatus, as QML names it (`AddFileListModel.Reading`); each
  /// enumerator is asserted against its twin in add_data.cpp.
  enum class Status : quint8 {
    Queued,
    Detecting,
    Reading,
    Looking,
    NeedsOptions,
    Added,
    Imported,
    Missing,
    Elsewhere,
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
    /// "Reading…", "Added · 12 stations", "Not responding", ...
    StatusTextRole,
    /// The reason or the warnings, under the status; empty for none.
    MessageRole,
    /// Work is under way (Cancel applies).
    PendingRole,
    /// It runs now (a running bar); a waiting file shows none.
    RunningRole,
    /// One of its options does not go with it.
    WrongRole,
    /// The message has a warning, not only what there is to know.
    HasWarningsRole,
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
  /// The file `key`, or null. Only to read, or to change before its row
  /// is redrawn (changed): a signal emitted meanwhile may change the list.
  [[nodiscard]] AddFile* find(std::uint64_t key) noexcept;
  [[nodiscard]] const AddFile* find(std::uint64_t key) const noexcept;
  /// The row of file `key`, or none.
  [[nodiscard]] std::optional<int> row_of(std::uint64_t key) const noexcept;

  /// All of them at once: a session can name thousands.
  void append(std::vector<AddFile> files);
  /// File `key` changed: its row is redrawn.
  void changed(std::uint64_t key);
  /// Applies `change` to every file, then redraws every row.
  template <class Change>
  void update_each(Change change) {
    for (AddFile& file : files_) {
      change(file);
    }
    redraw_all();
  }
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
  /// The file whose stage on the netCDF queue stopped responding, which
  /// every file waiting for the queue waits behind; empty for none.
  void set_queue_blocker(QString name);

 private:
  void redraw_all();

  std::vector<AddFile> files_;
  QString queue_blocker_;
};

/// Add data (docs/gui-design.md §4.9; decisions 55, 74, 83, 110): the
/// files a user drops or chooses become project layers.
///
/// - addFiles() takes local files only; a folder is listed as refused (decision
///   83). Each file is detected on the netCDF queue ahead of every read
///   (io::detect_file), then routed by view::file_kind: a station netCDF file
///   is read on the queue, a file of text on the pool, at most
///   text_read_limit() at once (the others wait, so Details and the map's work
///   still get threads); the others (AddRoute::later, AddRoute::unreadable)
///   are listed with the reason. A read becomes a layer on the pool
///   (build_station_content); the layers join ProjectLayerListModel in the
///   order their files came.
/// - An output of ADCIRC is looked into before it is read (AddRoute::
///   inspect_netcdf and inspect_text; mov/app/model_inspection.hpp). One that
///   says all of itself is read at once.
/// - A file that does not say all that its layer needs (docs/phase6-design.md
///   §2) stops at AddStatus::needs_options with a view::AddForm, which the
///   pane of the dialog shows for the file that is selected (SelectedFile, and
///   an object for each kind of form: HwmOptions, RunOptions). add() reads it
///   with the plan its form makes (view::plan_of). It holds nothing up
///   meanwhile: its layer joins behind those that are added before the user
///   answers. Where an answer puts the stations of a run is looked at on a
///   worker (PlaceLooks). What a reader then refuses of an answer that the pane
///   asks for comes back to it; a file whose count of stations is another one
///   by then is looked into again.
/// - Nothing is read with an answer that nobody saw. A file goes silently only
///   when all that is asked of it is in the file (view::asks). addAll() leaves
///   a file that the pane never showed, and that has a remembered or preset
///   answer or stations in doubt (view::may_go_unseen): it says "Check the
///   options", and the first such file is selected.
/// - A session of MetOceanViewer 4 (AddRoute::import_legacy_session) is a file
///   of the list, and so is each file that it names (legacy_files.hpp), with
///   what the session says of it: the run's answers, what v4 did to its values
///   and the layer's looks. What is not taken over is said in one place, the
///   session's row. The time shift of a run is in its form, that of any other
///   file is put into the layer's settings. The days that the session showed
///   are the range once the first of its layers joins.
/// - A file that is not there says so (AddStatus::missing), and lookInFolder()
///   looks for all of these in another folder. One on another computer than the
///   session is neither opened nor looked for before openAnyway()
///   (AddStatus::elsewhere). Either goes back there, with the reason, when it
///   cannot be read or the user stops it, so that both can be tried again.
/// - Each file shows its own status: waiting, then running (detecting,
///   reading), then where it ended. cancel(row) stops it at once while it
///   waits, and at its reader's next stop poll while it is read; a file whose
///   options the user gave goes back to them. A stage
///   on the queue that runs past not_responding shows "Not responding":
///   netCDF-C cannot be interrupted, so its Cancel only stops waiting for
///   it, and the files behind it on the queue say they wait for it.
/// - Decision 55: files added while the dialog is closed form a batch.
///   When it ends with every file added without a warning (or cancelled),
///   a success toast says so and the dialog stays closed; as soon as one
///   needs the dialog (a warning, a kind not read, an error, a folder),
///   the dialog opens with the list. With the dialog open, new files join
///   its list. Closing it lets the files that ended go, and drops those that
///   still need options or are not here, which a toast tells ("2 files were not
///   added"); those under way, a look in a folder too, go on, as a batch.
/// - Decision 110: a batch still under way after progress_delay shows a
///   toast, "Reading N files…", with its progress and Cancel (the whole
///   batch); it becomes the batch's done toast.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `AddData`.
/// Not final: QML's registration derives from it.
class AddData : public ToastSource {
  Q_OBJECT
  Q_PROPERTY(mov::app::AddFileListModel* files READ files CONSTANT FINAL)
  /// The dialog shows the list: opened by a batch that needs it;
  /// closeDialog() ends it.
  Q_PROPERTY(bool dialogOpen READ dialogOpen NOTIFY dialogOpenChanged FINAL)
  /// The file the pane shows, and its form by kind.
  Q_PROPERTY(mov::app::SelectedFile* selected READ selected CONSTANT FINAL)
  Q_PROPERTY(mov::app::HwmOptions* marks READ marks CONSTANT FINAL)
  Q_PROPERTY(mov::app::RunOptions* run READ run CONSTANT FINAL)
  /// The files under way.
  Q_PROPERTY(int pendingCount READ pendingCount NOTIFY filesChanged FINAL)
  /// The files that need options, and those of them that add() takes.
  Q_PROPERTY(int askingCount READ askingCount NOTIFY filesChanged FINAL)
  Q_PROPERTY(int readyCount READ readyCount NOTIFY filesChanged FINAL)
  /// The files added, and those not added or with warnings.
  Q_PROPERTY(int addedCount READ addedCount NOTIFY filesChanged FINAL)
  Q_PROPERTY(int problemCount READ problemCount NOTIFY filesChanged FINAL)
  /// The file chooser's name filters (view::add_name_filters).
  Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT FINAL)
  /// Those for a session of MetOceanViewer 4
  /// (view::legacy_session_name_filters).
  Q_PROPERTY(QStringList legacySessionNameFilters READ legacySessionNameFilters
                 CONSTANT FINAL)

 public:
  /// How long a silent batch runs before its progress toast shows.
  static constexpr std::chrono::milliseconds progress_delay{1000};
  /// How long a stage on the netCDF queue, or an inspection, runs before its
  /// file shows "Not responding".
  static constexpr std::chrono::seconds not_responding{30};
  /// The toast's Cancel.
  static constexpr ActionId cancel_batch{1};

  /// How many reads of text (each with its layer's build) run on the pool at
  /// once: half the pool's threads, at least 2. A cancelled one counts until
  /// its task ends.
  [[nodiscard]] static std::size_t text_read_limit() noexcept;

  explicit AddData(const AddDataServices& services, QObject* parent = nullptr);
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
  void add_files(const std::vector<NewFile>& files);
  /// Reads the file of row `row` with the options its form has, if they are
  /// complete.
  Q_INVOKABLE void add(int row);
  /// The same of every file whose options are complete and seen, or may go
  /// unseen.
  Q_INVOKABLE void addAll();
  /// Opens file `file` (SelectedFile::fileKey), which is on another computer
  /// than its session. The pane stays with it: a second press must not open the
  /// next one, which the user did not read about.
  Q_INVOKABLE void openAnyway(quint64 file);
  /// Looks in `folder`, a local one, for every file that was not found or is
  /// on another computer, by name, and adds those that are there. A look that
  /// still runs ends: this one looks for its files too.
  Q_INVOKABLE void lookInFolder(const QUrl& folder);
  /// Stops row `row`'s file, if it is under way.
  Q_INVOKABLE void cancel(int row);
  /// The dialog is asked to close (Done, Esc): called at once, not after
  /// its exit transition, so a file that ends meanwhile is settled as the
  /// silent batch it now is.
  Q_INVOKABLE void closeDialog();

  [[nodiscard]] AddFileListModel* files() noexcept { return &files_; }
  [[nodiscard]] SelectedFile* selected() noexcept { return &selected_; }
  [[nodiscard]] HwmOptions* marks() noexcept { return &marks_; }
  [[nodiscard]] RunOptions* run() noexcept { return &run_; }
  [[nodiscard]] bool dialogOpen() const noexcept { return dialog_open_; }
  [[nodiscard]] int pendingCount() const;
  [[nodiscard]] int askingCount() const;
  [[nodiscard]] int readyCount() const;
  [[nodiscard]] int addedCount() const;
  [[nodiscard]] int problemCount() const;
  [[nodiscard]] static QStringList nameFilters();
  [[nodiscard]] static QStringList legacySessionNameFilters();

  /// The progress toast's Cancel: cancels the batch `generation` names.
  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  void dialogOpenChanged();
  /// A file's status changed, or files came or went.
  void filesChanged();

 private:
  /// What a read gives, whatever the reader: stations, never null, or marks,
  /// and the warnings.
  struct StationsOfKind {
    std::shared_ptr<const core::StationTable> table;
    io::FileType kind;
  };
  /// And how the user said that they are read.
  struct HwmRead {
    std::vector<core::HighWaterMark> marks;
    core::MarkUnit unit;
    core::ErrorClasses classes;
  };
  struct FileRead {
    std::variant<StationsOfKind, HwmRead> content;
    std::vector<io::Warning> warnings;
  };
  /// Reads the file at `path` as `plan` says: on the netCDF queue or on the
  /// pool, as view::reads_netcdf has it.
  [[nodiscard]] static std::expected<FileRead, io::Error> read_file(
      const view::LayerPlan& plan, const std::filesystem::path& path,
      const io::ReadContext& ctx);

  void detect(std::uint64_t key);
  void on_detected(std::uint64_t key,
                   const QueuedRead<io::FileDetection>& detected);
  /// Looks into file `key`, an output of ADCIRC.
  void inspect(std::uint64_t key, view::AddRoute route);
  void on_inspected(std::uint64_t key, QueuedRead<view::RunForm> found);
  /// Reads file `key`, a session, and adds the files that it names.
  void import_legacy_session(std::uint64_t key);
  /// The session, and what can be told of it at once.
  struct ReadSession {
    FoundLegacySession found;
    ImportReport report;
  };
  void on_legacy_session(std::uint64_t key, QueuedRead<ReadSession> read);
  /// A look in a folder ended: of each file that still waits for it, what was
  /// found, or why nothing was.
  struct LookedFor {
    std::uint64_t key;
    /// AddFile::stage as the look began.
    std::uint64_t stage;
  };
  void on_looked_in(const std::vector<LookedFor>& files,
                    const QueuedRead<std::vector<FileInFolder>>& found);
  /// `file` of a session was not read, as its message says: it is `away` again,
  /// where the session has it.
  static void put_back(AddFile& file, view::AddStatus away);
  /// Stops the look when no file waits for it any more.
  void stop_idle_look();
  /// The report of the session that names file `key`; null for a file of no
  /// session. What is told is drawn with legacy_told(key).
  [[nodiscard]] ImportReport* legacy_report(std::uint64_t key);
  void legacy_told(std::uint64_t key);
  /// Tells the session what turned out of file `key` as it was detected, as it
  /// was looked into, and as its layer was made.
  void tell_kind(std::uint64_t key, io::FileType kind);
  void tell_run(std::uint64_t key, const view::RunForm& run);
  void tell_series(std::uint64_t key, const view::ImportedSeries& series,
                   std::span<const core::SeriesMeta> schema);
  /// File `key` is a layer: the days that its session showed are the range now.
  void take_days(std::uint64_t key);
  /// The pane shows the form of its file, which the user then has seen.
  void on_pane_changed();
  /// Runs `work` (io::ReadContext -> expected<V, io::Error>) for file `key` on
  /// the pool, and gives its QueuedRead<V> to `on_value` unless the file moved
  /// on meanwhile. `on_start` hears that it runs, and `on_end`, after all of
  /// that, that the pool is rid of the task, whatever became of the file.
  template <class Work, class OnStart, class OnValue, class OnEnd>
  void run_on_pool(std::uint64_t key, Work work, OnStart on_start,
                   OnValue on_value, OnEnd on_end);
  /// Follows `posted`, a task of file `key` on the netCDF queue, in the same
  /// way: the file is `running` once it runs.
  template <class V, class OnValue>
  void follow_on_queue(std::uint64_t key,
                       const providers::Posted<QueuedRead<V>>& posted,
                       view::AddStatus running, OnValue on_value);
  /// File `key` waits for the user, who fills in `form`.
  void ask(std::uint64_t key, view::AddForm form);
  /// Reads file `key` as `plan` says, once it is its turn.
  void read(std::uint64_t key, const view::LayerPlan& plan);
  void read_on_queue(std::uint64_t key, const view::LayerPlan& plan);
  /// With a slot of the pool's; without one, admit_waiting starts it.
  void read_on_pool(std::uint64_t key, const view::LayerPlan& plan);
  void start_on_pool(std::uint64_t key, const view::LayerPlan& plan);
  /// The pool is rid of the task of a read of text: the next one can start.
  void free_pool_slot();
  void on_read(std::uint64_t key, const view::LayerPlan& plan,
               QueuedRead<FileRead> read);
  /// File `key` has no value of a stage: it ends, or, for a fault of an answer,
  /// asks again.
  void on_failed(std::uint64_t key, const ReadError& error);
  /// What file `key` holds is read as `plan` says: `make`, which returns an
  /// expected with a fetch::Thrown, makes the layer's content of it on the
  /// pool, and `on_made` takes that unless the file moved on meanwhile.
  template <class Make, class OnMade>
  void build(std::uint64_t key, const view::LayerPlan& plan, Make make,
             OnMade on_made);
  /// The stations are there: the layer is made of them.
  void on_stations(std::uint64_t key, const view::LayerPlan& plan,
                   std::shared_ptr<const StationContent> stations);
  void on_built(std::uint64_t key, BuiltLayer built);
  /// Adds the built layers whose files came before every file still under
  /// way, in the order the files came.
  void commit_in_order();
  /// Starts the waiting reads of text while there are free slots.
  void admit_waiting();
  /// Whether file `key` is still there, and at its stage `stage`.
  [[nodiscard]] bool is_at(std::uint64_t key, std::uint64_t stage) const;
  /// The stage `stage` of file `key` runs: it is `status` now, and its watchdog
  /// is set.
  void on_running(std::uint64_t key, std::uint64_t stage,
                  view::AddStatus status);
  void on_watchdog(std::uint64_t key, std::uint64_t stage);
  /// File `key` holds the netCDF queue up until `task` ends.
  void on_queue_blocked(std::uint64_t key, const QFuture<void>& task);
  /// Ends file `key` with `status`, `message` and `warnings`, then
  /// after_end().
  void finish(std::uint64_t key, view::AddStatus status, QString message,
              std::size_t warnings = 0);
  /// Ends file `key`: its work stops, its row is redrawn.
  void end(std::uint64_t key, view::AddStatus status, QString message,
           std::size_t warnings);
  /// What a file's end lets go on: the built layers behind it, the reads
  /// waiting for a slot, the batch.
  void after_end();
  void set_status(std::uint64_t key, view::AddStatus status);
  /// Opens the dialog for the batch, or ends the batch with its toast
  /// (decision 55), or moves its progress toast on (decision 110).
  void settle_batch();
  /// The silent batch ended with no file needing the dialog: its files go,
  /// and its done toast says what was added.
  void end_batch();
  void set_dialog_open(bool open);
  /// A silent file came: its batch's progress toast is due after
  /// progress_delay, unless it shows already.
  void start_batch();
  /// The progress toast for the batch as it is now.
  [[nodiscard]] Toast progress_toast();
  /// Takes the batch's progress toast back (the dialog took the batch).
  void withdraw_progress();

  NetcdfQueue& queue_;
  ProjectLayerListModel& projects_;
  NotificationListModel& toasts_;
  TimerSource& timers_;
  const DisplaySetting& display_;
  const SettingsStore& settings_;
  RangeField& range_;
  AddFileListModel files_;
  /// Before the others that follow the list (PlaceLooks).
  PlaceLooks looks_;
  SelectedFile selected_;
  HwmOptions marks_;
  RunOptions run_;
  bool dialog_open_ = false;
  std::uint64_t next_key_ = 1;
  /// The files whose read waits for a slot of the pool's, in the order they
  /// came.
  struct WaitingRead {
    std::uint64_t key;
    view::LayerPlan plan;
  };
  std::deque<WaitingRead> waiting_reads_;
  std::size_t running_reads_ = 0;
  /// The silent batch: its generation (the toast's request), whether its
  /// progress toast shows, and the timer that shows it.
  std::uint64_t batch_ = 0;
  bool progress_shown_ = false;
  std::unique_ptr<Timer> progress_timer_;
  /// Stops the last lookInFolder.
  std::shared_ptr<std::atomic<bool>> folder_stop_ = nullptr;
  /// The file whose task on the queue stopped responding; the task may outlive
  /// the file's Cancel.
  std::optional<std::uint64_t> blocker_;
};

}  // namespace mov::app
