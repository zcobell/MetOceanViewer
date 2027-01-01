// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/file_saver.hpp"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QtCore/QtLogging>
#include <atomic>
#include <cassert>
#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <ios>
#include <memory>
#include <optional>
#include <ostream>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/export_words.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/export.hpp"

namespace mov::app {

namespace {

[[nodiscard]] FileSaver::End end_of(const Exported& written,
                                    const view::MemberNotes& notes) {
  if (not written) {
    return FileSaver::End::NotSaved;
  }
  const bool remarks = written->not_durable.has_value() or
                       not written->warnings.empty() or not notes.empty();
  return remarks ? FileSaver::End::SavedWithRemarks : FileSaver::End::Saved;
}

[[nodiscard]] std::unexpected<WriteError> cancelled() {
  return std::unexpected{WriteError{io::Error{io::Cancelled{}}}};
}

[[nodiscard]] Written written_or(
    std::expected<io::FileWritten, io::Error> written) {
  return std::move(written).transform_error(
      [](io::Error error) { return WriteError{std::move(error)}; });
}

/// Replaces `file` with what `write` writes, atomically.
[[nodiscard]] std::expected<io::FileWritten, ExportError> write_text(
    const TextWriter& write, const std::filesystem::path& file,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{export_cancelled()};
  }
  io::remove_abandoned_writes(file);
  return written_or(io::file_written(io::write_file_atomic(
      file, [&](std::ostream& out) { return write(out, stop); }, stop)));
}

/// The same of an image's bytes, which are there already.
[[nodiscard]] std::expected<io::FileWritten, ExportError> write_bytes(
    const QByteArray& bytes, const std::filesystem::path& file,
    const core::StopToken& stop) {
  return write_text(
      [&bytes](std::ostream& out,
               const core::StopToken&) -> std::expected<void, io::Error> {
        out.write(bytes.constData(),
                  static_cast<std::streamsize>(bytes.size()));
        return {};  // write_file_atomic asks the stream
      },
      file, stop);
}

}  // namespace

FileSaver::FileSaver(const FileSaverServices& services, QObject* parent)
    : ToastSource{parent},
      services_{services},
      folder_{
          QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)},
      progress_timer_{services.timers.make_timer([this] { show_progress(); })} {
  QObject::connect(
      &netcdf_written_, &QFutureWatcherBase::finished, this, [this] {
        QFuture<Written> written = netcdf_written_.future();
        finish(written.isCanceled() ? Written{cancelled()}
                                    : providers::take_finished(written));
      });
}

FileSaver::~FileSaver() {
  if (running_) {
    running_->stop->store(true);
  }
}

// ---- The proposal ----

QUrl FileSaver::propose(FileToSave file) {
  assert(not file.file_name.empty() and not file.file_name.contains('/'));
  if (not idle()) {
    return {};
  }
  // Not assigned: of the move assignment of its variant GCC warns at -O3.
  proposal_.emplace(Proposal{.content = std::move(file.content),
                             .notes = std::move(file.notes)});
  Q_EMIT pendingChanged();
  // It may be gone since, with the drive it was on.
  const QDir folder = QFileInfo{folder_}.isDir() ? QDir{folder_} : QDir::home();
  // Not a QUrl of the text: a "#" or "%" in the folder's name is no syntax.
  return QUrl::fromLocalFile(
      folder.filePath(QString::fromStdString(file.file_name)));
}

void FileSaver::dropProposal() {
  if (proposal_) {
    proposal_.reset();
    Q_EMIT pendingChanged();
  }
}

void FileSaver::saveTo(const QUrl& file) {
  std::optional<Proposal> proposal = std::exchange(proposal_, std::nullopt);
  if (not proposal) {
    qWarning("export: saveTo without a proposal; nothing was written");
    services_.toasts.post(no_proposal_toast());
    return;
  }
  // Before busy(), so that nobody sees both.
  Q_EMIT pendingChanged();
  if (not file.isLocalFile()) {
    services_.toasts.post(not_a_file_toast());
    return;
  }
  start(*std::move(proposal),
        std::filesystem::path{file.toLocalFile().toStdU16String()});
}

// ---- The save under way ----

void FileSaver::start(Proposal proposal, std::filesystem::path file) {
  const auto stop = std::make_shared<std::atomic<bool>>(false);
  core::StopToken token{[stop] { return stop->load(); }};
  if (services_.watch_stop) {
    token = services_.watch_stop(std::move(token));
  }
  running_.emplace(Running{.file = file,
                           .notes = std::move(proposal.notes),
                           .stop = stop,
                           .token = token});
  ++generation_;
  progress_timer_->start(progress_delay);
  Q_EMIT busyChanged();
  Q_EMIT savingChanged();
  QThreadPool& pool = std::holds_alternative<ImageJob>(proposal.content)
                          ? services_.image_pool
                          : *QThreadPool::globalInstance();
  run_on(pool,
         [content = std::move(proposal.content), file = std::move(file),
          token = std::move(token)]() -> PoolStage {
           return std::visit(
               core::Overloaded{[&](const view::DataPlan& data) {
                                  return shape_and_write(data, file, token);
                                },
                                [&](const TextWriter& text) -> PoolStage {
                                  return write_text(text, file, token);
                                },
                                [&](const ImageJob& image) {
                                  return lay_out_and_write(image, file, token);
                                }},
               content);
         });
}

void FileSaver::run_on(QThreadPool& pool, std::function<PoolStage()> task) {
  providers::run_guarded(pool, std::move(task),
                         [](fetch::Thrown thrown) noexcept -> PoolStage {
                           return std::unexpected{WriteError{thrown}};
                         })
      .then(this, [this](QFuture<PoolStage> stage) {
        on_pool_stage(providers::take_finished(stage));
      });
}

FileSaver::PoolStage FileSaver::shape_and_write(
    const view::DataPlan& plan, const std::filesystem::path& file,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  io::remove_abandoned_writes(file);
  view::PreparedExport prepared = view::prepare_export(plan);
  // It cannot be stopped while it shapes, so its result may be unwanted by now.
  if (stop.stop_requested()) {
    return cancelled();
  }
  const auto ended =
      [](std::expected<io::FileWritten, io::Error> written) -> PoolStage {
    return written_or(std::move(written));
  };
  return std::visit(
      core::Overloaded{
          [&](const view::CsvTables& csv) -> PoolStage {
            return ended(
                io::file_written(io::write_csv(file, csv.tables, stop)));
          },
          [&](const view::ImedsTable& imeds) -> PoolStage {
            return ended(
                io::write_imeds(file, imeds.table, "MetOceanViewer", stop));
          },
          [](view::StationNetcdfTable& netcdf) -> PoolStage {
            return ShapedNetcdf{
                .table = std::make_shared<const core::StationTable>(
                    std::move(netcdf.table)),
                .comment = std::move(netcdf.comment)};
          }},
      prepared);
}

FileSaver::PoolStage FileSaver::lay_out_and_write(
    const ImageJob& image, const std::filesystem::path& file,
    const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  auto paint = image.lay_out();
  if (not paint) {
    return std::unexpected{paint.error()};
  }
  if (stop.stop_requested()) {
    return cancelled();
  }
  if (image.paint_on == PaintThread::gui) {
    return LaidOutPdf{.paint = *std::move(paint)};
  }
  const ImageBytes bytes = (*paint)(stop);
  if (not bytes) {
    return std::unexpected{bytes.error()};
  }
  return write_bytes(*bytes, file, stop);
}

void FileSaver::on_pool_stage(PoolStage stage) {
  if (not stage) {
    finish(std::unexpected{std::move(stage).error()});
    return;
  }
  std::visit(
      core::Overloaded{
          [this](io::FileWritten& written) { finish(std::move(written)); },
          [this](ShapedNetcdf& shaped) { write_netcdf(std::move(shaped)); },
          [this](const LaidOutPdf& pdf) { paint_pdf(pdf); }},
      *stage);
}

void FileSaver::paint_pdf(const LaidOutPdf& pdf) {
  assert(running_);
  if (running_->stop->load()) {
    finish(cancelled());
    return;
  }
  // Without the token: a Cancel is an event of this thread, and waits.
  auto paint = [&pdf] { return pdf.paint({}); };
  // As on the pool, a throw is an end too, not a save that never ends.
  auto on_throw = [](fetch::Thrown thrown) noexcept -> ImageBytes {
    return std::unexpected{WriteError{thrown}};
  };
  auto bytes = fetch::guarded(paint, on_throw);
  if (not bytes) {
    finish(std::unexpected{std::move(bytes).error()});
    return;
  }
  run_on(services_.image_pool,
         [bytes = *std::move(bytes), file = running_->file,
          token = running_->token]() -> PoolStage {
           return write_bytes(bytes, file, token);
         });
}

void FileSaver::write_netcdf(ShapedNetcdf shaped) {
  assert(running_);
  if (running_->stop->load()) {
    finish(cancelled());  // no need to wait for the queue
    return;
  }
  providers::Posted<Written> posted = services_.netcdf.write(
      std::move(shaped.table), {.comment = std::move(shaped.comment)},
      running_->file,
      std::chrono::floor<std::chrono::seconds>(services_.clock.now()),
      running_->token);
  running_->queued = std::move(posted.stop);
  netcdf_written_.setFuture(posted.result);
}

void FileSaver::finish(const Exported& written) {
  assert(running_);
  progress_timer_->stop();
  const Running run = *std::move(running_);
  running_.reset();
  const bool was_saving = not run.stop->load();
  if (written) {
    folder_ = QString::fromStdU16String(run.file.parent_path().u16string());
  }
  show(export_toast(run.file, written, run.notes), {});
  Q_EMIT busyChanged();
  if (was_saving) {
    Q_EMIT savingChanged();
  }
  Q_EMIT ended(end_of(written, run.notes));
}

bool FileSaver::saving() const noexcept {
  return running_ and not running_->stop->load();
}

void FileSaver::cancel() {
  if (not running_ or running_->stop->load()) {
    return;
  }
  // The flag first: a queued write that starts meanwhile sees it.
  running_->stop->store(true);
  running_->queued.drop_if_queued();  // heard in a later turn
  progress_timer_->stop();
  show(cancelling_toast(), {});
  Q_EMIT savingChanged();
}

// ---- Its toast ----

void FileSaver::show(Toast toast, std::vector<ToastAction> actions) {
  toast.origin = ToastOrigin{.source = this,
                             .generation = RequestGeneration{generation_},
                             .actions = std::move(actions)};
  // Not there when none was shown, or when the user closed it.
  if (not services_.toasts.update(toast)) {
    services_.toasts.post(std::move(toast));
  }
}

void FileSaver::show_progress() {
  assert(running_);  // finish() stops the timer
  show(exporting_toast(),
       {ToastAction{.label = QStringLiteral("Cancel"), .id = cancel_action}});
}

void FileSaver::act(ActionId id, RequestGeneration generation) {
  if (id == cancel_action and generation.value == generation_) {
    cancel();
  }
}

}  // namespace mov::app
