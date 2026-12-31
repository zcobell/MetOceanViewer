// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export.hpp"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QtCore/QtLogging>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/export_words.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/message.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/filter_map.hpp"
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
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

[[nodiscard]] view::SeriesChoice to_view(Export::Series series) noexcept {
  switch (series) {
    case Export::Series::Shown:
      return view::SeriesChoice::shown;
    case Export::Series::All:
      break;
  }
  return view::SeriesChoice::all;
}

[[nodiscard]] view::RangeChoice to_view(Export::Range range) noexcept {
  switch (range) {
    case Export::Range::Whole:
      return view::RangeChoice::whole;
    case Export::Range::Window:
      break;
  }
  return view::RangeChoice::window;
}

[[nodiscard]] view::ExportRequest request_of(Export::Format format,
                                             Export::Series series,
                                             Export::Range range) noexcept {
  const auto data = [&](view::DataFormat of) -> view::ExportRequest {
    return view::DataExport{
        .format = of, .series = to_view(series), .range = to_view(range)};
  };
  switch (format) {
    case Export::Format::Csv:
      return data(view::DataFormat::csv);
    case Export::Format::Imeds:
      return data(view::DataFormat::imeds);
    case Export::Format::StationNetcdf:
      return data(view::DataFormat::station_netcdf);
    case Export::Format::Png:
      return view::ImageExport{.format = view::ImageFormat::png};
    case Export::Format::Pdf:
      break;
  }
  return view::ImageExport{.format = view::ImageFormat::pdf};
}

[[nodiscard]] std::vector<view::NamedStation> stations_in(
    const view::ExportSnapshot& snapshot) {
  const auto named = [](const view::CompareMember& member) {
    return std::visit(
        core::Overloaded{
            [](const view::WaitingMember& m) { return m.station; },
            [](const view::ReadyMember& m) { return m.station.named(); }},
        member.state);
  };
  return std::visit(
      core::Overloaded{
          [](const view::DetailsSnapshot& s) {
            return core::to_vector(
                view::stations_of(s) |
                std::views::transform(
                    [](const view::ExportStation& e) { return e.named(); }));
          },
          [&named](const view::CompareSnapshot& s) {
            return core::filter_map(s.members, [&named](const auto& member) {
              return member.transform(named);
            });
          }},
      snapshot);
}

[[nodiscard]] Export::End end_of(const Exported& written,
                                 const view::MemberNotes& notes) {
  if (not written) {
    return Export::End::NotSaved;
  }
  const bool remarks = written->not_durable.has_value() or
                       not written->warnings.empty() or not notes.empty();
  return remarks ? Export::End::SavedWithRemarks : Export::End::Saved;
}

[[nodiscard]] std::unexpected<WriteError> cancelled() {
  return std::unexpected{WriteError{io::Error{io::Cancelled{}}}};
}

[[nodiscard]] Written written_or(
    std::expected<io::FileWritten, io::Error> written) {
  return std::move(written).transform_error(
      [](io::Error error) { return WriteError{std::move(error)}; });
}

[[nodiscard]] std::string_view text_of(const QByteArray& bytes) {
  return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

/// Replaces `file` with `bytes`, atomically.
[[nodiscard]] Written write_bytes(const std::filesystem::path& file,
                                  std::string_view bytes,
                                  const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  io::remove_abandoned_writes(file);
  return written_or(io::file_written(io::write_file_atomic(
      file,
      [bytes](std::ostream& out) -> std::expected<void, io::FileError> {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return {};  // write_file_atomic asks the stream
      },
      stop)));
}

}  // namespace

Export::Export(const ExportServices& services, QObject* parent)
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
  for (const Scope scope : {Scope::Station, Scope::Compare}) {
    source(scope).on_change(this,
                            [this, scope] { Q_EMIT sourceChanged(scope); });
  }
}

Export::~Export() {
  if (running_) {
    running_->stop->store(true);
  }
}

// ---- The dialog's part ----

const ExportSource& Export::source(Scope scope) const noexcept {
  switch (scope) {
    case Scope::Station:
      return services_.station;
    case Scope::Compare:
      break;
  }
  return services_.compare;
}

Export::Answer Export::ask(Scope scope,
                           const view::ExportRequest& request) const {
  const std::expected<view::ExportSnapshot, NoSnapshot> snapshot =
      source(scope).snapshot();
  if (not snapshot) {
    return {.stations = {},
            .planned = std::unexpected{Refused{snapshot.error()}}};
  }
  return {.stations = stations_in(*snapshot),
          .planned = view::plan_export(request, *snapshot)
                         .transform_error([](view::ExportProblem problem) {
                           return Refused{std::move(problem)};
                         })};
}

view::MemberNotes Export::notes_of(
    const std::expected<view::ExportPlan, Refused>& planned) {
  if (planned) {
    return planned->notes();
  }
  const auto* const problem =
      std::get_if<view::ExportProblem>(&planned.error());
  const auto* const nothing = problem != nullptr
                                  ? std::get_if<view::NothingToExport>(problem)
                                  : nullptr;
  return {.skipped = nothing != nullptr ? nothing->skipped
                                        : std::vector<view::SkippedMember>{},
          .stand_ins = {},
          .out_of_view = {},
          .computed = {},
          .altered = {}};
}

QString Export::refusal(Scope scope, Format format, Series series,
                        Range range) const {
  const view::ExportRequest request = request_of(format, series, range);
  const Answer answer = ask(scope, request);
  if (answer.planned) {
    return {};
  }
  return std::visit(
      core::Overloaded{
          [](const NoSnapshot& why) { return no_snapshot(why); },
          [&](const view::ExportProblem& problem) {
            return to_message(problem, request, answer.stations).body;
          }},
      answer.planned.error());
}

QStringList Export::leftOut(Scope scope, Format format, Series series,
                            Range range) const {
  return left_out_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QString Export::standIns(Scope scope, Format format, Series series,
                         Range range) const {
  return stand_ins_line(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QStringList Export::computed(Scope scope, Format format, Series series,
                             Range range) const {
  return computed_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QStringList Export::altered(Scope scope, Format format, Series series,
                            Range range) const {
  return altered_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QUrl Export::propose(Scope scope, Format format, Series series, Range range) {
  proposal_.reset();
  if (busy()) {
    return {};
  }
  const auto planned = ask(scope, request_of(format, series, range)).planned;
  if (not planned) {
    return {};
  }
  using Task = decltype(Proposal::task);
  return take({.task = std::visit(
                   core::Overloaded{
                       [](const view::DataPlan& data) -> Task { return data; },
                       [&](const view::ImagePlan& image) -> Task {
                         return chart_image(source(scope), image,
                                            planned->notes());
                       }},
                   planned->task()),
               .notes = planned->notes()},
              planned->file_name());
}

QUrl Export::propose(TextToSave text) {
  return take({.task = std::move(text.text), .notes = {}}, text.file_name);
}

QUrl Export::propose(ImageToSave image) {
  return take({.task = std::move(image.image), .notes = {}}, image.file_name);
}

QUrl Export::take(Proposal proposal, const std::string& file_name) {
  proposal_.reset();
  if (busy()) {
    return {};
  }
  // Not assigned: of the move assignment of its variant GCC warns at -O3.
  proposal_.emplace(std::move(proposal));
  // It may be gone since, with the drive it was on.
  const QDir folder = QFileInfo{folder_}.isDir() ? QDir{folder_} : QDir::home();
  // Not a QUrl of the text: a "#" or "%" in the folder's name is no syntax.
  return QUrl::fromLocalFile(
      folder.filePath(QString::fromStdString(file_name)));
}

ImageJob Export::chart_image(const ExportSource& of,
                             const view::ImagePlan& plan,
                             const view::MemberNotes& notes) const {
  const ImagePage page =
      services_.image_page(plan.format(), picture_panes(of.chart));
  PictureInputs inputs =
      picture_inputs(of.chart,
                     // The plan's window is the chart's, read a moment ago.
                     of.chart.viewport().value_or(
                         view::Viewport::make(plan.window(), std::nullopt)),
                     of.words(), page, services_.clock.now());
  // Whoever gets the image has neither the dialog nor the toast.
  std::ranges::transform(notes.skipped, std::back_inserter(inputs.title_lines),
                         not_shown_line);
  return chart_job(std::move(inputs), page);
}

void Export::dropProposal() { proposal_.reset(); }

void Export::saveTo(const QUrl& file) {
  std::optional<Proposal> proposal = std::exchange(proposal_, std::nullopt);
  if (not proposal) {
    qWarning("export: saveTo without a proposal; nothing was written");
    services_.toasts.post(no_proposal_toast());
    return;
  }
  if (not file.isLocalFile()) {
    services_.toasts.post(not_a_file_toast());
    return;
  }
  start(*std::move(proposal),
        std::filesystem::path{file.toLocalFile().toStdU16String()});
}

// ---- The export under way ----

void Export::start(Proposal proposal, std::filesystem::path file) {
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
  QThreadPool& pool = std::holds_alternative<ImageJob>(proposal.task)
                          ? services_.image_pool
                          : *QThreadPool::globalInstance();
  run_on(pool,
         [task = std::move(proposal.task), file = std::move(file),
          token = std::move(token)]() -> PoolStage {
           return std::visit(
               core::Overloaded{[&](const view::DataPlan& data) {
                                  return shape_and_write(data, file, token);
                                },
                                [&](const TextMaker& text) {
                                  return make_and_write(text, file, token);
                                },
                                [&](const ImageJob& image) {
                                  return lay_out_and_write(image, file, token);
                                }},
               task);
         });
}

void Export::run_on(QThreadPool& pool, std::function<PoolStage()> task) {
  providers::run_guarded(pool, std::move(task),
                         [](fetch::Thrown thrown) noexcept -> PoolStage {
                           return std::unexpected{WriteError{thrown}};
                         })
      .then(this, [this](QFuture<PoolStage> stage) {
        on_pool_stage(providers::take_finished(stage));
      });
}

Export::PoolStage Export::shape_and_write(const view::DataPlan& plan,
                                          const std::filesystem::path& file,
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

Export::PoolStage Export::make_and_write(const TextMaker& text,
                                         const std::filesystem::path& file,
                                         const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return cancelled();
  }
  return write_bytes(file, text(), stop);
}

Export::PoolStage Export::lay_out_and_write(const ImageJob& image,
                                            const std::filesystem::path& file,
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
  return write_bytes(file, text_of(*bytes), stop);
}

void Export::on_pool_stage(PoolStage stage) {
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

void Export::paint_pdf(const LaidOutPdf& pdf) {
  assert(running_);
  if (running_->stop->load()) {
    finish(cancelled());
    return;
  }
  // Without the token: a Cancel is an event of this thread, and waits.
  auto paint = [&pdf] { return pdf.paint({}); };
  // As on the pool, a throw is an end too, not an export that never ends.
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
           return write_bytes(file, text_of(bytes), token);
         });
}

void Export::write_netcdf(ShapedNetcdf shaped) {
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

void Export::finish(const Exported& written) {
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

bool Export::saving() const noexcept {
  return running_ and not running_->stop->load();
}

void Export::cancel() {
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

void Export::show(Toast toast, std::vector<ToastAction> actions) {
  toast.origin = ToastOrigin{.source = this,
                             .generation = RequestGeneration{generation_},
                             .actions = std::move(actions)};
  // Not there when none was shown, or when the user closed it.
  if (not services_.toasts.update(toast)) {
    services_.toasts.post(std::move(toast));
  }
}

void Export::show_progress() {
  assert(running_);  // finish() stops the timer
  show(exporting_toast(),
       {ToastAction{.label = QStringLiteral("Cancel"), .id = cancel_action}});
}

void Export::act(ActionId id, RequestGeneration generation) {
  if (id == cancel_action and generation.value == generation_) {
    cancel();
  }
}

}  // namespace mov::app
