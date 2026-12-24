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
#include "mov/io/imeds.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/export.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

// Export's enums mirror view's, enumerator by enumerator.
template <class Qml, class View>
[[nodiscard]] constexpr View as(Qml value) noexcept {
  return static_cast<View>(std::to_underlying(value));
}
static_assert(as<Export::Format, view::DataFormat>(Export::Format::Csv) ==
              view::DataFormat::csv);
static_assert(as<Export::Format, view::DataFormat>(Export::Format::Imeds) ==
              view::DataFormat::imeds);
static_assert(
    as<Export::Format, view::DataFormat>(Export::Format::StationNetcdf) ==
    view::DataFormat::station_netcdf);
static_assert(as<Export::Series, view::SeriesChoice>(Export::Series::Shown) ==
              view::SeriesChoice::shown);
static_assert(as<Export::Series, view::SeriesChoice>(Export::Series::All) ==
              view::SeriesChoice::all);
static_assert(as<Export::Range, view::RangeChoice>(Export::Range::Fetched) ==
              view::RangeChoice::fetched);
static_assert(as<Export::Range, view::RangeChoice>(Export::Range::Window) ==
              view::RangeChoice::window);

[[nodiscard]] view::DataExport request_of(Export::Format format,
                                          Export::Series series,
                                          Export::Range range) noexcept {
  return {.format = as<Export::Format, view::DataFormat>(format),
          .series = as<Export::Series, view::SeriesChoice>(series),
          .range = as<Export::Range, view::RangeChoice>(range)};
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

[[nodiscard]] core::StopToken token_of(
    const std::shared_ptr<std::atomic<bool>>& stop) {
  return core::StopToken{[stop] { return stop->load(); }};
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
    const view::DataExport& request) const {
  const std::optional<view::StationSnapshot> snapshot =
      station_snapshot(services_.chart, services_.stations);
  if (not snapshot) {
    return std::unexpected{view::ExportProblem{view::NothingToExport{
        .why = view::NothingReason::nothing_there, .skipped = {}}}};
  }
  return view::plan_export(request, *snapshot);
}

QString Export::refusal(Format format, Series series, Range range) const {
  const view::DataExport request = request_of(format, series, range);
  const auto planned = plan(request);
  return planned ? QString{} : to_message(planned.error(), request).body;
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
  // Not a QUrl of the text: a "#" or "%" in the folder's name is no syntax.
  return QUrl::fromLocalFile(
      QDir{folder_}.filePath(QString::fromStdString(proposal_->file_name())));
}

void Export::dropProposal() { proposal_.reset(); }

void Export::saveTo(const QUrl& file) {
  const std::optional<view::ExportPlan> plan =
      std::exchange(proposal_, std::nullopt);
  if (not plan) {
    return;
  }
  if (not file.isLocalFile()) {
    services_.toasts.post(
        {.kind = Toast::Kind::error,
         .message = {.title = QStringLiteral("The export failed"),
                     .body = QStringLiteral(
                         "MetOceanViewer can save only to a folder of this "
                         "computer."),
                     .details = {}},
         .origin = std::nullopt});
    return;
  }
  const QString path = file.toLocalFile();
  folder_ = QFileInfo{path}.absolutePath();
  start(*plan, std::filesystem::path{path.toStdU16String()});
}

// ---- The export under way ----

void Export::start(const view::ExportPlan& plan, std::filesystem::path file) {
  const auto stop = std::make_shared<std::atomic<bool>>(false);
  running_.emplace(
      Running{.file = file,
              .skipped = {plan.skipped().begin(), plan.skipped().end()},
              .stop = stop});
  ++generation_;
  progress_timer_->start(progress_delay);
  Q_EMIT busyChanged();
  // The pool may be done before the continuation is attached: then the export
  // ends inside this call, so nothing may follow it.
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      // propose() asks for data only, so the plan's task is a DataPlan.
      [data = std::get<view::DataPlan>(plan.task()), file = std::move(file),
       stop]() -> PoolStage { return shape_and_write(data, file, stop); },
      [](fetch::Thrown thrown) noexcept -> PoolStage {
        return std::unexpected{WriteError{thrown}};
      })
      .then(this, [this](QFuture<PoolStage> stage) {
        on_pool_stage(providers::take_finished(stage));
      });
}

Export::PoolStage Export::shape_and_write(const view::DataPlan& plan,
                                          const std::filesystem::path& file,
                                          const StopFlag& stop) {
  if (stop->load()) {
    return cancelled();
  }
  view::PreparedExport prepared = view::prepare_export(plan);
  // It cannot be stopped while it shapes, so its result may be unwanted by now.
  if (stop->load()) {
    return cancelled();
  }
  const auto wrote = [](std::vector<io::Warning> warnings) -> PoolStage {
    return warnings;
  };
  const auto failed = [](io::Error error) -> PoolStage {
    return std::unexpected{WriteError{std::move(error)}};
  };
  return std::visit(
      core::Overloaded{
          [&](const view::CsvTables& csv) -> PoolStage {
            auto written = io::write_csv(file, csv.tables, token_of(stop));
            return written ? wrote({}) : failed(std::move(written).error());
          },
          [&](const view::ImedsTable& imeds) -> PoolStage {
            auto written = io::write_imeds(file, imeds.table, "MetOceanViewer",
                                           token_of(stop));
            return written ? wrote(*std::move(written))
                           : failed(std::move(written).error());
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
  std::visit(core::Overloaded{[this](std::vector<io::Warning>& warnings) {
                                finish(std::move(warnings));
                              },
                              [this](ShapedNetcdf& table) {
                                write_netcdf(std::move(table));
                              }},
             *stage);
}

void Export::write_netcdf(ShapedNetcdf table) {
  assert(running_);
  if (running_->stop->load()) {
    finish(cancelled());  // no need to wait for the queue
    return;
  }
  // Its TaskStop is not kept: see the class comment.
  netcdf_written_.setFuture(services_.netcdf
                                .write(std::move(table), running_->file,
                                       std::chrono::floor<std::chrono::seconds>(
                                           services_.clock.now()),
                                       token_of(running_->stop))
                                .result);
}

void Export::finish(const Written& written) {
  assert(running_);
  progress_timer_->stop();
  const Running ended = *std::move(running_);
  running_.reset();
  Toast toast = export_toast(ended.file, written, ended.skipped);
  // The progress toast becomes this one; if the user closed it, this one comes
  // on its own.
  toast.origin = ToastOrigin{.source = this,
                             .generation = RequestGeneration{generation_},
                             .actions = {}};
  if (not ended.toast_shown or not services_.toasts.update(toast)) {
    services_.toasts.post(std::move(toast));
  }
  Q_EMIT busyChanged();
}

// ---- Its toast ----

void Export::show_progress() {
  assert(running_);  // finish() stops the timer
  running_->toast_shown = true;
  services_.toasts.post(
      {.kind = Toast::Kind::info,
       .message = {.title = QStringLiteral("Exporting…"),
                   .body = {},
                   .details = {}},
       .origin = ToastOrigin{.source = this,
                             .generation = RequestGeneration{generation_},
                             .actions = {ToastAction{
                                 .label = QStringLiteral("Cancel"),
                                 .id = cancel_action}}},
       // The writers do not say how far they are.
       .progress = ToastProgress{.done = 0, .total = 0}});
}

void Export::act(ActionId id, RequestGeneration generation) {
  if (id != cancel_action or generation.value != generation_ or not running_) {
    return;
  }
  running_->toast_shown = false;  // the toast is gone already
  running_->stop->store(true);
}

}  // namespace mov::app
