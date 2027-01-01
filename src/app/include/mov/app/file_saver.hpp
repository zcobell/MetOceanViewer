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
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/export.hpp"

class QThreadPool;

namespace mov::app {

class NetcdfQueue;
class NotificationListModel;

/// Writes a text to the stream, whose bytes are the file's: the encoding and
/// the ends of the lines are the writer's. It asks the token every some 10 KB
/// and answers a stop with io::Cancelled; a stream that fails is the caller's
/// to see.
///
/// Called once, on a pool thread: it owns or shares what it needs. What it
/// throws ends the save in an error toast.
using TextWriter = std::function<std::expected<void, io::Error>(
    std::ostream&, const core::StopToken&)>;

/// A file to save, as whoever knows what is in it makes it ready.
struct FileToSave {
  /// To propose in the save dialog: a legal name on every system, without a
  /// folder. Not empty.
  std::string file_name;
  std::variant<view::DataPlan, TextWriter, ImageJob> content;
  /// What the toast at the end says of it.
  view::MemberNotes notes{};
};

/// What FileSaver uses. Each must outlive it.
struct FileSaverServices {
  NetcdfQueue& netcdf;
  /// Where images are laid out, painted and written. Not the global pool: they
  /// use fonts, which are gone before that one is joined at quit. It goes after
  /// FileSaver, whose destructor tells the task to stop, and before the
  /// application.
  QThreadPool& image_pool;
  NotificationListModel& toasts;
  const Clock& clock;
  TimerSource& timers;
  /// For tests: takes the token that a save's tasks would poll and returns the
  /// one they poll instead, on the pool and on the netCDF queue. So a test can
  /// meet a task at any of its polls.
  std::function<core::StopToken(core::StopToken)> watch_stop = {};
};

/// Saves one file at a time, whatever it is of, from the save dialog to the
/// toast that says how it ended:
///
///   propose(file)    takes the file to save, and gives where to propose it
///   saveTo(url)      the save dialog was accepted, or
///   dropProposal()   it was dismissed
///
/// Between propose() and one of the other two, pending(): the save dialog is
/// open. While pending() or busy() another propose() is refused, so what the
/// dialog that is open names is what is written.
///
/// - The save dialog has asked before it named an existing file, so saveTo
///   replaces it (what a symbolic link names, not the link). The writers write
///   beside it and rename, so until then, and after a cancel or an error, it is
///   as it was. The price of the rename: the file is a new one, so a hard link
///   keeps the old content, a colleague's file becomes the user's own (its
///   permission bits are kept), and a FIFO becomes a regular file.
/// - What a crash left of an earlier save in that folder is removed after a day
///   (io::remove_abandoned_writes).
/// - Samples are shaped on the global pool, and a text, CSV and IMEDS are
///   written there in the same task; a station netCDF file is then written on
///   the netCDF queue, behind the reads already there.
/// - An image is laid out on its own pool. A PNG is painted and written in the
///   same task. A PDF is painted on the GUI thread, in one go, and written on
///   the pool.
/// - A save still under way after progress_delay shows a toast with Cancel,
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
/// GUI thread. Registered for QML by ui as the uncreatable type `FileSaver`.
/// Not final: QML's registration derives from it.
class FileSaver : public ToastSource {
  Q_OBJECT
  /// A proposal waits for saveTo() or dropProposal().
  Q_PROPERTY(bool pending READ pending NOTIFY pendingChanged FINAL)
  /// A file is being written.
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
  /// Busy, and not told to stop. Busy without it, the save is being cancelled.
  Q_PROPERTY(bool saving READ saving NOTIFY savingChanged FINAL)

 public:
  /// How a save ended: the file was written with nothing to add; written, and
  /// its toast has a remark (a warning of the writer's, a station left out, a
  /// disk that did not confirm); or not written, after a cancel or an error.
  enum class End : quint8 { Saved, SavedWithRemarks, NotSaved };

  /// How long a save runs before its progress toast shows.
  static constexpr std::chrono::milliseconds progress_delay{1000};
  /// The progress toast's action.
  static constexpr ActionId cancel_action{1};

  explicit FileSaver(const FileSaverServices& services,
                     QObject* parent = nullptr);
  FileSaver(const FileSaver&) = delete;
  FileSaver& operator=(const FileSaver&) = delete;
  FileSaver(FileSaver&&) = delete;
  FileSaver& operator=(FileSaver&&) = delete;
  ~FileSaver() override;

  [[nodiscard]] bool pending() const noexcept { return proposal_.has_value(); }
  [[nodiscard]] bool busy() const noexcept { return running_.has_value(); }
  [[nodiscard]] bool saving() const noexcept;
  /// Neither pending nor busy: propose() takes a file.
  [[nodiscard]] bool idle() const noexcept {
    return not pending() and not busy();
  }

  /// Takes `file` for saveTo and gives where to propose it: a local URL in the
  /// folder of the last file saved in this session, first the user's documents
  /// folder. Empty, with nothing taken, unless idle().
  [[nodiscard]] QUrl propose(FileToSave file);
  /// Writes the proposal to `file`. Only a local file: any other URL ends in an
  /// error toast, and so does a call without a proposal, which is a bug of the
  /// caller's. The proposal is gone either way.
  Q_INVOKABLE void saveTo(const QUrl& file);
  /// Lets go of the proposal and what it shares; nothing without one.
  Q_INVOKABLE void dropProposal();
  /// Stops the save under way (see the class comment); nothing without one, and
  /// nothing the second time. A toast says so until it has ended.
  Q_INVOKABLE void cancel();

  /// The progress toast's Cancel: cancel().
  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  void pendingChanged();
  void busyChanged();
  void savingChanged();
  /// A save has ended: busy() is false, and its toast is shown.
  void ended(mov::app::FileSaver::End end);

 private:
  /// Read by the task, raised by Cancel and the destructor.
  using StopFlag = std::shared_ptr<std::atomic<bool>>;
  using Content = decltype(FileToSave::content);
  /// What propose() took.
  struct Proposal {
    Content content;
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

  /// The save under way.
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
  [[nodiscard]] static PoolStage lay_out_and_write(
      const ImageJob& image, const std::filesystem::path& file,
      const core::StopToken& stop);
  void start(Proposal proposal, std::filesystem::path file);
  /// Runs `task` on `pool`, then on_pool_stage. The pool may be done
  /// before the continuation is attached: then the save goes on, and may end,
  /// inside this call, so nothing may follow it.
  void run_on(QThreadPool& pool, std::function<PoolStage()> task);
  void show_progress();
  /// Shows `toast` as the save's, in place of the one it has.
  void show(Toast toast, std::vector<ToastAction> actions);
  void on_pool_stage(PoolStage stage);
  void write_netcdf(ShapedNetcdf shaped);
  void paint_pdf(const LaidOutPdf& pdf);
  /// The one end of a save, however it ends: releases it, shows its toast.
  void finish(const Exported& written);

  FileSaverServices services_;
  /// None while busy.
  std::optional<Proposal> proposal_;
  /// Of the last file written; where propose() puts its file.
  QString folder_;
  std::optional<Running> running_;
  /// Counts the saves: the toasts' request.
  std::uint64_t generation_ = 0;
  std::unique_ptr<Timer> progress_timer_;
  /// Of the netCDF queue's task. A watcher rather than a continuation: it
  /// also hears the end of a task that the queue cancelled, so busy() cannot
  /// stick.
  QFutureWatcher<Written> netcdf_written_;
};

}  // namespace mov::app
