// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export.hpp"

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
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/export_words.hpp"
#include "mov/app/message.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/export.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

[[nodiscard]] view::DataFormat to_view(Export::Format format) noexcept {
  switch (format) {
    case Export::Format::Csv:
      return view::DataFormat::csv;
    case Export::Format::Imeds:
      return view::DataFormat::imeds;
    case Export::Format::StationNetcdf:
      break;
  }
  return view::DataFormat::station_netcdf;
}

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
    case Export::Range::Fetched:
      return view::RangeChoice::fetched;
    case Export::Range::Window:
      break;
  }
  return view::RangeChoice::window;
}

[[nodiscard]] view::ExportRequest request_of(Export::Format format,
                                             Export::Series series,
                                             Export::Range range) noexcept {
  return view::DataExport{.format = to_view(format),
                          .series = to_view(series),
                          .range = to_view(range)};
}

/// `ref` as its catalog has it, else by its id alone.
template <io::CatalogProvider P>
[[nodiscard]] view::ExportStation catalog_station(
    const StationLayers& catalogs, const view::CatalogRef<P>& ref) {
  const SharedLayer<P>& layer = catalogs.layer<P>();
  const auto* const entry = layer ? layer->catalog->find(ref.id) : nullptr;
  return entry != nullptr ? view::ExportStation{entry->station}
                          : view::ExportStation{ref};
}

/// nullopt for a project station whose layer is gone.
[[nodiscard]] std::optional<view::ExportStation> export_station(
    StationSources stations, const view::StationRef& ref) {
  using Found = std::optional<view::ExportStation>;
  return std::visit(
      core::Overloaded{
          [&]<io::CatalogProvider P>(const view::CatalogRef<P>& r) -> Found {
            return catalog_station(stations.catalogs, r);
          },
          [&](const view::ProjectStationRef& r) -> Found {
            const core::FileStation* const station =
                stations.projects.station(r);
            return station != nullptr ? Found{view::ExportStation{r, *station}}
                                      : std::nullopt;
          }},
      ref);
}

[[nodiscard]] Export::End end_of(const Written& written,
                                 std::span<const view::SkippedMember> skipped) {
  if (not written) {
    return Export::End::NotSaved;
  }
  const bool remarks = written->not_durable.has_value() or
                       not written->warnings.empty() or not skipped.empty();
  return remarks ? Export::End::SavedWithRemarks : Export::End::Saved;
}

[[nodiscard]] std::unexpected<WriteError> cancelled() {
  return std::unexpected{WriteError{io::Error{io::Cancelled{}}}};
}

}  // namespace

std::optional<view::StationSnapshot> station_snapshot(const Chart& chart,
                                                      StationSources stations) {
  // One chart, one station: every series of Details' has the same owner. Asked
  // of the content, not of the selection, which may be ahead of it.
  const std::span<const ChartSeries> series = chart.content().series();
  if (series.empty()) {
    return std::nullopt;
  }
  std::optional<view::ExportStation> station =
      export_station(stations, series.front().owner);
  if (not station) {
    return std::nullopt;
  }
  std::vector<view::ChartedSeries> charted;
  charted.reserve(series.size());
  for (std::size_t i = 0; i < series.size(); ++i) {
    charted.push_back(
        {.series = series[i].series, .shown = chart.visibility()[i]});
  }
  return view::StationSnapshot{
      .station = *std::move(station),
      .series = std::move(charted),
      .window = chart.viewport().transform(&view::Viewport::window)};
}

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
}

Export::~Export() {
  if (running_) {
    running_->stop->store(true);
  }
}

// ---- The dialog's part ----

std::expected<view::ExportPlan, view::ExportProblem> Export::plan(
    const view::ExportRequest& request) const {
  const std::optional<view::StationSnapshot> snapshot =
      station_snapshot(services_.chart, services_.stations);
  if (not snapshot) {
    return std::unexpected{view::ExportProblem{view::NothingToExport{
        .why = view::NothingReason::nothing_there, .skipped = {}}}};
  }
  return view::plan_export(request, *snapshot);
}

QString Export::refusal(Format format, Series series, Range range) const {
  const view::ExportRequest request = request_of(format, series, range);
  const auto planned = plan(request);
  if (planned) {
    return {};
  }
  std::vector<view::NamedStation> stations;
  if (const auto snapshot =
          station_snapshot(services_.chart, services_.stations)) {
    stations.push_back(snapshot->station.named());
  }
  return to_message(planned.error(), request, stations).body;
}

QUrl Export::propose(Format format, Series series, Range range) {
  proposal_.reset();
  if (busy()) {
    return {};
  }
  auto planned = plan(request_of(format, series, range));
  if (not planned) {
    return {};
  }
  proposal_ = *std::move(planned);
  // It may be gone since, with the drive it was on.
  const QDir folder = QFileInfo{folder_}.isDir() ? QDir{folder_} : QDir::home();
  // Not a QUrl of the text: a "#" or "%" in the folder's name is no syntax.
  return QUrl::fromLocalFile(
      folder.filePath(QString::fromStdString(proposal_->file_name())));
}

void Export::dropProposal() { proposal_.reset(); }

void Export::saveTo(const QUrl& file) {
  const std::optional<view::ExportPlan> plan =
      std::exchange(proposal_, std::nullopt);
  if (not plan) {
    qWarning("export: saveTo without a proposal; nothing was written");
    services_.toasts.post(no_proposal_toast());
    return;
  }
  if (not file.isLocalFile()) {
    services_.toasts.post(not_a_file_toast());
    return;
  }
  start(*plan, std::filesystem::path{file.toLocalFile().toStdU16String()});
}

// ---- The export under way ----

void Export::start(const view::ExportPlan& plan, std::filesystem::path file) {
  const auto stop = std::make_shared<std::atomic<bool>>(false);
  core::StopToken token{[stop] { return stop->load(); }};
  if (services_.watch_stop) {
    token = services_.watch_stop(std::move(token));
  }
  running_.emplace(
      Running{.file = file,
              .skipped = {plan.skipped().begin(), plan.skipped().end()},
              .stop = stop,
              .token = token});
  ++generation_;
  progress_timer_->start(progress_delay);
  Q_EMIT busyChanged();
  Q_EMIT savingChanged();
  // The pool may be done before the continuation is attached: then the export
  // ends inside this call, so nothing may follow it.
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      // propose() asks for data only, so the plan's task is a DataPlan.
      [data = std::get<view::DataPlan>(plan.task()), file = std::move(file),
       token = std::move(token)]() -> PoolStage {
        return shape_and_write(data, file, token);
      },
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
    if (not written) {
      return std::unexpected{WriteError{std::move(written).error()}};
    }
    return *std::move(written);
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
            return ShapedNetcdf{std::make_shared<const core::StationTable>(
                std::move(netcdf.table))};
          }},
      prepared);
}

void Export::on_pool_stage(PoolStage stage) {
  if (not stage) {
    finish(std::unexpected{std::move(stage).error()});
    return;
  }
  std::visit(
      core::Overloaded{
          [this](io::FileWritten& written) { finish(std::move(written)); },
          [this](ShapedNetcdf& table) { write_netcdf(std::move(table)); }},
      *stage);
}

void Export::write_netcdf(ShapedNetcdf table) {
  assert(running_);
  if (running_->stop->load()) {
    finish(cancelled());  // no need to wait for the queue
    return;
  }
  providers::Posted<Written> posted = services_.netcdf.write(
      std::move(table), running_->file,
      std::chrono::floor<std::chrono::seconds>(services_.clock.now()),
      running_->token);
  running_->queued = std::move(posted.stop);
  netcdf_written_.setFuture(posted.result);
}

void Export::finish(const Written& written) {
  assert(running_);
  progress_timer_->stop();
  const Running run = *std::move(running_);
  running_.reset();
  const bool was_saving = not run.stop->load();
  if (written) {
    folder_ = QString::fromStdU16String(run.file.parent_path().u16string());
  }
  show(export_toast(run.file, written, run.skipped), {});
  Q_EMIT busyChanged();
  if (was_saving) {
    Q_EMIT savingChanged();
  }
  Q_EMIT ended(end_of(written, run.skipped));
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
