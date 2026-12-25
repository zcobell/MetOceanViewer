// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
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
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/file_written.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/export.hpp"

namespace mov::app {

class Chart;
class NetcdfQueue;
class NotificationListModel;

/// The Details chart as an export takes it: its series, which of them are
/// shown, its window and its station as `stations` hold it now. A station that
/// its catalog does not hold keeps its id alone (view::ExportStation). nullopt
/// for a chart without series, and for one of a project layer that is gone.
[[nodiscard]] std::optional<view::StationSnapshot> station_snapshot(
    const Chart& chart, StationSources stations);

/// What Export reads and tells. Each must outlive it.
struct ExportServices {
  /// Details' (Details::chart).
  const Chart& chart;
  StationSources stations;
  NetcdfQueue& netcdf;
  NotificationListModel& toasts;
  const Clock& clock;
  TimerSource& timers;
  /// For tests: given the token an export's tasks poll, the one they poll
  /// instead, on the pool and on the netCDF queue. So a test can meet a task
  /// at any of its polls.
  std::function<core::StopToken(core::StopToken)> watch_stop = {};
};

/// Saves the Details chart's series as a file (docs/chart-design.md §6.4), one
/// export at a time. For its dialog, in this order:
///
///   refusal(...)     for each format: why it cannot hold the chart, or ""
///   propose(...)     at the press: takes the snapshot and the plan, and gives
///                    the file to propose in the save dialog
///   saveTo(file)     the save dialog was accepted, or
///   dropProposal()   it was dismissed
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
  /// view::DataFormat, view::SeriesChoice and view::RangeChoice for QML, each
  /// in its order.
  enum class Format : quint8 { Csv, Imeds, StationNetcdf };
  Q_ENUM(Format)
  enum class Series : quint8 { Shown, All };
  Q_ENUM(Series)
  enum class Range : quint8 { Fetched, Window };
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

  /// Why the chart as it is now cannot be exported so, in a sentence or two;
  /// empty when it can. It reads no sample. Ask again when the chart's
  /// content, visibility or window changes.
  [[nodiscard]] Q_INVOKABLE QString refusal(Format format, Series series,
                                            Range range) const;
  /// Takes the chart as it is now for saveTo, in place of an earlier
  /// proposal, and gives the file to propose: a local URL in the folder of the
  /// last export of this session, first the user's documents folder. Empty,
  /// with nothing taken, while busy and for what refusal() refuses.
  [[nodiscard]] Q_INVOKABLE QUrl propose(Format format, Series series,
                                         Range range);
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

 private:
  /// Read by the task, raised by Cancel and the destructor.
  using StopFlag = std::shared_ptr<std::atomic<bool>>;
  /// A station netCDF table on its way from the pool to the queue. Never null.
  using ShapedNetcdf = std::shared_ptr<const core::StationTable>;
  /// What the pool's task did: wrote the file, or made the queue's table.
  using PoolStage =
      std::expected<std::variant<io::FileWritten, ShapedNetcdf>, WriteError>;

  /// The export under way.
  struct Running {
    std::filesystem::path file;
    std::vector<view::SkippedMember> skipped;
    StopFlag stop;
    /// `stop` as the tasks ask it.
    core::StopToken token;
    /// Of the netCDF queue's write, once posted.
    providers::TaskStop queued = {};
  };

  [[nodiscard]] static PoolStage shape_and_write(
      const view::DataPlan& plan, const std::filesystem::path& file,
      const core::StopToken& stop);
  [[nodiscard]] std::expected<view::ExportPlan, view::ExportProblem> plan(
      const view::ExportRequest& request) const;
  void start(const view::ExportPlan& plan, std::filesystem::path file);
  void show_progress();
  /// Shows `toast` as the export's, in place of the one it has.
  void show(Toast toast, std::vector<ToastAction> actions);
  void on_pool_stage(PoolStage stage);
  void write_netcdf(ShapedNetcdf table);
  /// The one end of an export, however it ends: releases it, shows its toast.
  void finish(const Written& written);

  ExportServices services_;
  /// The plan taken at propose(); none while busy.
  std::optional<view::ExportPlan> proposal_;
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
