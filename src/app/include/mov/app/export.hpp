// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtCore/QtTypes>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/file_written.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/export.hpp"

class QThreadPool;

namespace mov::app {

class NetcdfQueue;
class NotificationListModel;

/// What Export reads and tells. Each must outlive it.
struct ExportServices {
  /// Details' station (Export::Scope::Station), and the comparison.
  ExportSource station;
  ExportSource compare;
  NetcdfQueue& netcdf;
  /// The pages of images, and their painter.
  ImagePageSource image_page;
  /// Where images are laid out, painted and written. Not the global pool: they
  /// use fonts, which are gone before that one is joined at quit. It goes after
  /// Export, whose destructor tells the task to stop, and before the
  /// application.
  QThreadPool& image_pool;
  NotificationListModel& toasts;
  const Clock& clock;
  TimerSource& timers;
  /// For tests: takes the token that an export's tasks would poll and returns
  /// the one they poll instead, on the pool and on the netCDF queue. So a test
  /// can meet a task at any of its polls.
  std::function<core::StopToken(core::StopToken)> watch_stop = {};
};

/// A text to save as a file of its own, which has no choice of format, series
/// or range: a table of marks, or of statistics.
struct TextToSave {
  /// To propose in the save dialog: a legal name on every system, without a
  /// folder.
  std::string file_name;
  /// Makes the text on a pool thread, so it owns or shares what it needs.
  std::function<std::string()> text;
};
/// An image to save that is of none of Export's two charts.
struct ImageToSave {
  /// As TextToSave's.
  std::string file_name;
  ImageJob image;
};

/// Saves the series of the Details chart or of the comparison as a file, or
/// that chart as an image; or a text, or an image of something else, that
/// another object of `app` made ready. One export at a time, whatever it is of.
/// For the export dialog, in this order:
///
///   refusal(...)     for each format: why it cannot hold the chart, or ""
///   leftOut(...)     the compared stations that a file would not have
///   standIns(...)    those it has with predictions for observations
///   computed(...)    the computed series that a file would not have
///   propose(...)     at the press: takes the snapshot and the plan, and gives
///                    the file to propose in the save dialog
///   saveTo(file)     the save dialog was accepted, or
///   dropProposal()   it was dismissed
///
/// For a TextToSave or an ImageToSave only the last two steps: their owner
/// knows whether there is anything to save, and proposes it.
///
/// One save dialog at a time: a propose() while one is open replaces what that
/// one will write.
///
/// - What is written is the chart as it was at propose(): what the user does
///   while the save dialog is open, or while the file is written, does not
///   reach it.
/// - The file dialog has asked before it named an existing file, so saveTo
///   replaces it (what a symbolic link names, not the link). The writers write
///   beside it and rename, so until then, and after a cancel or an error, it is
///   as it was. The price of the rename: the file is a new one, so a hard link
///   keeps the old content, a colleague's file becomes the user's own (its
///   permission bits are kept), and a FIFO becomes a regular file.
/// - What a crash left of an earlier export in that folder is removed after a
///   day (io::remove_abandoned_writes).
/// - The samples are shaped on the global pool. CSV and IMEDS are written in
///   the same task; a station netCDF file is then written on the netCDF queue,
///   behind the reads already there.
/// - A chart's image is of the visible series and window, as ImagePageSource
///   gives the page at propose(). An image is laid out on its own pool. A PNG
///   is painted and written in the same task. A PDF is painted on the GUI
///   thread, in one go, and written on the pool.
/// - An export still under way after progress_delay shows a toast with Cancel,
///   which becomes the toast it ends in (export_toast). A quick one shows that
///   one only.
/// - Cancel raises a flag that the writers poll between chunks (station netCDF:
///   also between variables), and for the last time right before the rename: a
///   cancel by then leaves the target as it was. busy() lasts until the task
///   has seen the flag, and nothing interrupts an fsync. A task that runs is
///   never cancelled through its future: a stop that came after the rename
///   would then report a file that was written as cancelled. A netCDF write
///   still queued behind a read is taken out at once.
/// - The destructor raises the flag too and waits for nothing: the tasks hold
///   values and the flag, never this object.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `Export`. Not
/// final: QML's registration derives from it.
class Export : public ToastSource {
  Q_OBJECT
  /// A file is being written: propose() refuses, so disable Export.
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
  /// Busy, and not told to stop. Busy without it, the export is being
  /// cancelled.
  Q_PROPERTY(bool saving READ saving NOTIFY savingChanged FINAL)

 public:
  /// What is exported: the Details chart's station, or the compared ones.
  enum class Scope : quint8 { Station, Compare };
  Q_ENUM(Scope)
  /// view::DataFormat and then view::ImageFormat, view::SeriesChoice and
  /// view::RangeChoice for QML, each in its order. An image has no choice of
  /// series and range: propose() and refusal() ignore them for one.
  enum class Format : quint8 { Csv, Imeds, StationNetcdf, Png, Pdf };
  Q_ENUM(Format)
  enum class Series : quint8 { Shown, All };
  Q_ENUM(Series)
  enum class Range : quint8 { Whole, Window };
  Q_ENUM(Range)
  /// How an export ended: its file was written with nothing to add; written,
  /// and its toast has a remark (a warning of the writer's, a station left out,
  /// a disk that did not confirm); or not written, after a cancel or an error.
  enum class End : quint8 { Saved, SavedWithRemarks, NotSaved };

  /// How long an export runs before its progress toast shows.
  static constexpr std::chrono::milliseconds progress_delay{1000};
  /// The progress toast's action.
  static constexpr ActionId cancel_action{1};

  explicit Export(const ExportServices& services, QObject* parent = nullptr);
  Export(const Export&) = delete;
  Export& operator=(const Export&) = delete;
  Export(Export&&) = delete;
  Export& operator=(Export&&) = delete;
  ~Export() override;

  [[nodiscard]] bool busy() const noexcept { return running_.has_value(); }
  [[nodiscard]] bool saving() const noexcept;

  /// Why the scope as it is now cannot be exported so, in a sentence or two;
  /// empty when it can. It reads no sample. Ask again when sourceChanged says
  /// so.
  [[nodiscard]] Q_INVOKABLE QString refusal(Scope scope, Format format,
                                            Series series, Range range) const;
  /// The compared stations asked for whose data such a file would not have,
  /// each with the reason: "D Shell Beach: still loading". They include those
  /// that make refusal() refuse the file. None for a station's.
  [[nodiscard]] Q_INVOKABLE QStringList leftOut(Scope scope, Format format,
                                                Series series,
                                                Range range) const;
  /// The compared stations that such a file has with predictions where
  /// observations are asked for, in one sentence, as the toast says at the end:
  /// "Predicted, not observed: A Pensacola, C Shell Beach". Empty without one,
  /// and for a station's.
  [[nodiscard]] Q_INVOKABLE QString standIns(Scope scope, Format format,
                                             Series series, Range range) const;
  /// The series asked for that such a file would not have, as the application
  /// computes them from the file's own: "Wind speed: computed from its
  /// components". None for an image, which draws them.
  [[nodiscard]] Q_INVOKABLE QStringList computed(Scope scope, Format format,
                                                 Series series,
                                                 Range range) const;
  /// The series that such a file has otherwise than they were fetched or read,
  /// and what the user did to them: "Water level: raised 0.12 m; datum MSL
  /// stated by the user"; of a comparison with the station before it. A netCDF
  /// file says it itself; CSV and IMEDS have no place for it.
  [[nodiscard]] Q_INVOKABLE QStringList altered(Scope scope, Format format,
                                                Series series,
                                                Range range) const;
  /// Takes the chart as it is now for saveTo, in place of an earlier
  /// proposal, and gives the file to propose: a local URL in the folder of the
  /// last export of this session, first the user's documents folder. Empty,
  /// with nothing taken, while busy and for what refusal() refuses.
  [[nodiscard]] Q_INVOKABLE QUrl propose(Scope scope, Format format,
                                         Series series, Range range);
  /// The same for a text or an image that is ready to be made. Empty, with
  /// nothing taken, while busy.
  [[nodiscard]] QUrl propose(TextToSave text);
  [[nodiscard]] QUrl propose(ImageToSave image);
  /// Writes the proposal to `file`. Only a local file: any other URL ends in an
  /// error toast, and so does a call without a proposal, which is a bug of the
  /// caller's.
  Q_INVOKABLE void saveTo(const QUrl& file);
  /// Lets go of the proposal and the series it shares.
  Q_INVOKABLE void dropProposal();
  /// Stops the export under way (see the class comment); nothing without one,
  /// and nothing the second time. A toast says so until the export has ended.
  Q_INVOKABLE void cancel();

  /// The progress toast's Cancel: cancel().
  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  void busyChanged();
  void savingChanged();
  /// An export has ended: busy() is false, and its toast is shown.
  void ended(mov::app::Export::End end);
  /// What refusal(), leftOut(), standIns(), computed() and altered() say of
  /// `scope` may differ (ExportSource::on_change).
  void sourceChanged(mov::app::Export::Scope scope);

 private:
  /// Read by the task, raised by Cancel and the destructor.
  using StopFlag = std::shared_ptr<std::atomic<bool>>;
  /// TextToSave::text.
  using TextMaker = std::function<std::string()>;
  /// What propose() took.
  struct Proposal {
    std::variant<view::DataPlan, TextMaker, ImageJob> task;
    view::MemberNotes notes;
  };

  /// A station netCDF table on its way from the pool to the queue. Never null.
  struct ShapedNetcdf {
    /// Never null.
    std::shared_ptr<const core::StationTable> table;
    /// view::StationNetcdfTable::comment.
    std::optional<std::string> comment;
  };
  /// A PDF's picture on its way from the pool to the GUI thread.
  struct LaidOutPdf {
    ImageJob::Paint paint;
  };
  /// What a task of the pool did: wrote the file, or made the table for the
  /// queue or the picture for the GUI thread.
  using PoolStage =
      std::expected<std::variant<io::FileWritten, ShapedNetcdf, LaidOutPdf>,
                    ExportError>;

  /// The export under way.
  struct Running {
    std::filesystem::path file;
    view::MemberNotes notes;
    StopFlag stop;
    /// `stop` as the tasks ask it.
    core::StopToken token;
    /// Of the netCDF queue's write, once posted.
    providers::TaskStop queued = {};
  };

  [[nodiscard]] static PoolStage shape_and_write(
      const view::DataPlan& plan, const std::filesystem::path& file,
      const core::StopToken& stop);
  [[nodiscard]] static PoolStage make_and_write(
      const TextMaker& text, const std::filesystem::path& file,
      const core::StopToken& stop);
  [[nodiscard]] static PoolStage lay_out_and_write(
      const ImageJob& image, const std::filesystem::path& file,
      const core::StopToken& stop);
  /// Why there is no plan: the scope has nothing now, or the request cannot be
  /// carried out.
  using Refused = std::variant<NoSnapshot, view::ExportProblem>;
  /// What view::plan_export says of a scope as it is now, and the stations
  /// there, for the words.
  struct Answer {
    std::vector<view::NamedStation> stations;
    std::expected<view::ExportPlan, Refused> planned;
  };
  [[nodiscard]] const ExportSource& source(Scope scope) const noexcept;
  [[nodiscard]] Answer ask(Scope scope,
                           const view::ExportRequest& request) const;
  /// What a file of `planned` does not show by itself; of a refused one, whom
  /// it would leave out.
  [[nodiscard]] static view::MemberNotes notes_of(
      const std::expected<view::ExportPlan, Refused>& planned);
  /// The chart of `of` as it is now, to be painted. `plan` and `notes` are of
  /// its state now.
  [[nodiscard]] ImageJob chart_image(const ExportSource& of,
                                     const view::ImagePlan& plan,
                                     const view::MemberNotes& notes) const;
  /// Takes `proposal` for saveTo; where to propose a file of this name.
  [[nodiscard]] QUrl take(Proposal proposal, const std::string& file_name);
  void start(Proposal proposal, std::filesystem::path file);
  /// Runs `task` on `pool`, then on_pool_stage. The pool may be done
  /// before the continuation is attached: then the export goes on, and may end,
  /// inside this call, so nothing may follow it.
  void run_on(QThreadPool& pool, std::function<PoolStage()> task);
  void show_progress();
  /// Shows `toast` as the export's, in place of the one it has.
  void show(Toast toast, std::vector<ToastAction> actions);
  void on_pool_stage(PoolStage stage);
  void write_netcdf(ShapedNetcdf shaped);
  void paint_pdf(const LaidOutPdf& pdf);
  /// The one end of an export, however it ends: releases it, shows its toast.
  void finish(const Exported& written);

  ExportServices services_;
  /// Taken at propose(); none while busy.
  std::optional<Proposal> proposal_;
  /// Of the last file written; where propose() puts its file.
  QString folder_;
  std::optional<Running> running_;
  /// Counts the exports: the toasts' request.
  std::uint64_t generation_ = 0;
  std::unique_ptr<Timer> progress_timer_;
  /// Of the netCDF queue's task. A watcher rather than a continuation: it
  /// also hears the end of a task that the queue cancelled, so busy() cannot
  /// stick.
  QFutureWatcher<Written> netcdf_written_;
};

}  // namespace mov::app
