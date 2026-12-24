// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Saving an export (mov/app/export.hpp; docs/chart-design.md §6.4, §8): the
// snapshot of a chart, each format into a scratch directory, what is refused,
// the toasts, and a cancel and a teardown before and while the file is
// written. The pool and the netCDF queue are held where a test needs an order
// of events; it waits only through drive_until.

#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/export.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::Chart;
using mov::app::ChartContent;
using mov::app::Export;
using mov::app::NotificationListModel;
using mov::app::station_snapshot;
using mov::app::Toast;
using mov::test::entry_names;
using mov::test::GlobalPool;
using mov::test::must;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;
using mov::test::chart::content_from;
using mov::test::chart::gauge_specs;
using mov::test::chart::SeriesSpec;
using Format = Export::Format;
using Series = Export::Series;
using Range = Export::Range;
namespace app = mov::app;
namespace core = mov::core;
namespace gauge = mov::test::chart::gauge;
namespace io = mov::io;
namespace view = mov::view;

[[nodiscard]] QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}

/// Holds the netCDF queue until released, or until it goes: the tasks behind
/// it wait. It is deaf to its stop, as a read that hangs in netCDF-C is, so
/// that cancel_all cannot let them run.
class DeafRead {
 public:
  explicit DeafRead(app::NetcdfQueue& queue)
      : read_{queue.read(
            [started = started_, released = released_](
                const io::ReadContext&) -> std::expected<bool, io::Error> {
              *started = true;
              while (not *released) {
                std::this_thread::yield();
              }
              return true;
            })} {
    // Not REQUIRE: ~DeafRead must run.
    CHECK(mov::test::drive_until([this] { return started_->load(); }, 30s));
  }
  DeafRead(const DeafRead&) = delete;
  DeafRead& operator=(const DeafRead&) = delete;
  DeafRead(DeafRead&&) = delete;
  DeafRead& operator=(DeafRead&&) = delete;
  ~DeafRead() { release(); }

  void release() noexcept { *released_ = true; }

 private:
  std::shared_ptr<std::atomic<bool>> started_ =
      std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> released_ =
      std::make_shared<std::atomic<bool>>(false);
  mov::providers::Posted<app::QueuedRead<bool>> read_;
};

/// A gauge of `count` samples: three series.
[[nodiscard]] ChartContent long_gauge(std::size_t count) {
  std::vector<SeriesSpec> specs = gauge_specs();
  for (SeriesSpec& spec : specs) {
    spec.count = count;
  }
  return content_from(specs);
}

/// An Export of a chart of Pensacola's three days, with the services it uses.
struct Rig {
  explicit Rig(ChartContent content = content_from(gauge_specs())) {
    layers.install<mov::test::app::Coops>(
        mov::test::app::layer_of<mov::test::app::Coops>(
            mov::test::app::coops_stations()));
    chart.set_content(std::move(content), app::Reset{});
  }

  [[nodiscard]] Export& file() const { return *exporter; }
  /// Presses Export and accepts the save dialog with `target`.
  void save(Format format, const std::filesystem::path& target,
            Series series = Series::Shown, Range range = Range::Fetched) const {
    REQUIRE(exporter->refusal(format, series, range) == QString{});
    REQUIRE(not exporter->propose(format, series, range).isEmpty());
    exporter->saveTo(url_of(target));
  }
  void finish() {
    REQUIRE(
        mov::test::drive_until([this] { return not exporter->busy(); }, 60s));
  }

  [[nodiscard]] int rows() const { return toasts.rowCount({}); }
  [[nodiscard]] QString text(int role, int row = 0) const {
    return toasts.data(toasts.index(row), role).toString();
  }
  [[nodiscard]] QString title() const {
    return text(NotificationListModel::TitleRole);
  }
  [[nodiscard]] QString body() const {
    return text(NotificationListModel::BodyRole);
  }
  [[nodiscard]] QString details() const {
    return text(NotificationListModel::DetailsRole);
  }
  [[nodiscard]] Toast::Kind kind() const {
    return toasts.data(toasts.index(0), NotificationListModel::KindRole)
        .value<Toast::Kind>();
  }
  [[nodiscard]] QStringList actions() const {
    return toasts.data(toasts.index(0), NotificationListModel::ActionsRole)
        .toStringList();
  }
  /// The tables the chart's export holds, made here.
  [[nodiscard]] view::PreparedExport tables(view::DataExport request) const {
    const auto snapshot = must(
        station_snapshot(chart, {.catalogs = layers, .projects = projects}));
    const auto plan = view::plan_export(request, snapshot);
    REQUIRE(plan.has_value());
    return view::prepare_export(std::get<view::DataPlan>(plan->task()));
  }
  [[nodiscard]] std::string csv(
      view::SeriesChoice series = view::SeriesChoice::shown,
      view::RangeChoice range = view::RangeChoice::fetched) const {
    return io::format_csv(
        std::get<view::CsvTables>(tables({.format = view::DataFormat::csv,
                                          .series = series,
                                          .range = range}))
            .tables);
  }

  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 24}}};
  app::StationLayers layers;
  app::ProjectLayerListModel projects;
  NotificationListModel toasts{time};
  app::NetcdfQueue queue;
  Chart chart{time, time};
  std::unique_ptr<Export> exporter =
      std::make_unique<Export>(app::ExportServices{
          .chart = chart,
          .stations = {.catalogs = layers, .projects = projects},
          .netcdf = queue,
          .toasts = toasts,
          .clock = time,
          .timers = time});
};

/// Whether a writer's temporary file is in `dir`: the write is under way.
[[nodiscard]] bool writing_in(const ScratchDir& dir) {
  return std::ranges::any_of(entry_names(dir.path()), [](const auto& name) {
    return name.ends_with(".tmp");
  });
}

[[nodiscard]] core::StationTable read_nc(const std::filesystem::path& file) {
  auto read = io::read_station_netcdf(file, io::AllStations{}, {});
  REQUIRE(read.has_value());
  return std::move(read->value.table);
}

}  // namespace

// ---- The snapshot -----------------------------------------------------------

TEST_CASE("a snapshot is the chart: its station, series and window",
          "[app][export]") {
  Rig rig;
  rig.chart.setVisible(gauge::predicted, false);
  rig.chart.zoomAt(0.5, 0.5);
  const auto snapshot = must(station_snapshot(
      rig.chart, {.catalogs = rig.layers, .projects = rig.projects}));
  CHECK(snapshot.station.ref() == mov::test::chart::station("8729840"));
  CHECK(snapshot.station.named().name.view() == "Pensacola");
  CHECK(snapshot.station.place().has_value());
  const auto series = rig.chart.content().series();
  REQUIRE(snapshot.series.size() == series.size());
  for (std::size_t i = 0; i < series.size(); ++i) {
    CHECK(snapshot.series[i].series == series[i].series);  // shared
  }
  CHECK(snapshot.series[gauge::observed].shown);
  CHECK_FALSE(snapshot.series[gauge::predicted].shown);
  CHECK_FALSE(snapshot.series[gauge::residual].shown);
  CHECK(snapshot.window == must(rig.chart.viewport()).window());
  CHECK(snapshot.window != rig.chart.content().span());
}

TEST_CASE("a station that its catalog does not hold is its id",
          "[app][export]") {
  // Dropped by a refresh, and no catalog at all.
  Rig rig{content_from(gauge_specs(), std::nullopt, "9999999")};
  const app::StationSources sources{.catalogs = rig.layers,
                                    .projects = rig.projects};
  const auto dropped = must(station_snapshot(rig.chart, sources));
  CHECK(dropped.station.named().id.view() == "9999999");
  CHECK(dropped.station.named().name.empty());
  CHECK_FALSE(dropped.station.place().has_value());
  rig.layers.install<mov::test::app::Coops>(nullptr);
  const auto without = must(station_snapshot(rig.chart, sources));
  CHECK(without.station == dropped.station);
  // Without a position only the CSV can be written.
  CHECK(rig.file().refusal(Format::Csv, Series::Shown, Range::Fetched) ==
        QString{});
  CHECK(rig.file()
            .refusal(Format::StationNetcdf, Series::Shown, Range::Fetched)
            .contains(QStringLiteral("9999999")));
}

TEST_CASE("a project station is its file's", "[app][export]") {
  Rig rig;
  const view::LayerId layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("a.imeds"));
  const view::ProjectStationRef ref{.layer = layer, .station = 0};
  rig.chart.set_content(
      mov::test::chart::content_of(
          {mov::test::chart::chart_series(gauge_specs()[0], ref)}),
      app::Reset{});
  const app::StationSources sources{.catalogs = rig.layers,
                                    .projects = rig.projects};
  const auto snapshot = must(station_snapshot(rig.chart, sources));
  const core::FileStation* const in_file = rig.projects.station(ref);
  REQUIRE(in_file != nullptr);
  CHECK(snapshot.station == view::ExportStation{ref, *in_file});

  rig.projects.remove(0);
  CHECK_FALSE(station_snapshot(rig.chart, sources).has_value());
}

TEST_CASE("a chart without series exports nothing", "[app][export]") {
  const Rig rig{ChartContent{}};
  CHECK_FALSE(station_snapshot(
                  rig.chart, {.catalogs = rig.layers, .projects = rig.projects})
                  .has_value());
  CHECK_FALSE(
      rig.file().refusal(Format::Csv, Series::All, Range::Fetched).isEmpty());
  CHECK(rig.file().propose(Format::Csv, Series::All, Range::Fetched).isEmpty());
}

// ---- What is written --------------------------------------------------------

TEST_CASE("an export writes the chart's CSV", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  int changes = 0;
  QObject::connect(&rig.file(), &Export::busyChanged, [&] { ++changes; });
  rig.save(Format::Csv, dir / "a.csv");
  CHECK(rig.file().busy());
  CHECK(changes == 1);
  rig.finish();
  CHECK(changes == 2);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"a.csv"});
  const std::string shown = read_bytes(dir / "a.csv");
  CHECK(shown == rig.csv());
  CHECK(shown.contains("water_level"));

  // Every series, and the window's samples only.
  rig.chart.zoomAt(0.5, 0.5);
  rig.save(Format::Csv, dir / "b.csv", Series::All, Range::Window);
  rig.finish();
  const std::string all = read_bytes(dir / "b.csv");
  CHECK(all == rig.csv(view::SeriesChoice::all, view::RangeChoice::window));
  CHECK(all.contains("difference"));
}

TEST_CASE("an export writes IMEDS", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  rig.chart.setVisible(gauge::predicted, false);
  rig.save(Format::Imeds, dir / "a.imeds");
  rig.finish();
  const auto read = io::read_imeds(dir / "a.imeds", {});
  REQUIRE(read.has_value());
  REQUIRE(read->value.table.size() == 1);
  CHECK(read->value.table.total_samples() == 721);
  // The writer's warnings are told: IMEDS has no id.
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.details().contains(QStringLiteral("no station id")));
}

TEST_CASE("an export writes station netCDF in canonical units, and says so",
          "[app][export]") {
  const ScratchDir dir;
  std::vector<SeriesSpec> specs = gauge_specs();
  specs.resize(1);
  specs[0].unit = core::LengthUnit::foot;
  Rig rig{content_from(specs)};
  rig.save(Format::StationNetcdf, dir / "a.nc");
  rig.finish();
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.details().contains(QStringLiteral("water_level")));
  const core::StationTable table = read_nc(dir / "a.nc");
  REQUIRE(table.schema().size() == 1);
  CHECK(table.schema()[0].unit() == core::Unit{core::LengthUnit::meter});
  CHECK(table.total_samples() == 721);

  // Byte for byte io's file of the clock's time.
  const auto prepared = rig.tables({.format = view::DataFormat::station_netcdf,
                                    .series = view::SeriesChoice::shown,
                                    .range = view::RangeChoice::fetched});
  REQUIRE(io::write_station_netcdf(
              dir / "direct.nc",
              std::get<view::StationNetcdfTable>(prepared).table, {},
              std::chrono::floor<std::chrono::seconds>(rig.time.now()))
              .has_value());
  CHECK(read_bytes(dir / "a.nc") == read_bytes(dir / "direct.nc"));
}

TEST_CASE("an export replaces the file the dialog named", "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "a.csv", "old");
  Rig rig;
  rig.save(Format::Csv, dir / "a.csv");
  rig.finish();
  CHECK(read_bytes(dir / "a.csv") == rig.csv());
}

TEST_CASE("an export is of the chart at the press of Export", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const std::string at_press = rig.csv();
  REQUIRE(not rig.file()
                  .propose(Format::Csv, Series::Shown, Range::Fetched)
                  .isEmpty());
  // While the save dialog is open, another station's data come.
  rig.chart.set_content(content_from(gauge_specs(), std::nullopt, "8729108"),
                        app::Reset{});
  rig.file().saveTo(url_of(dir / "a.csv"));
  // While the file is written, the chart goes.
  rig.chart.set_content(ChartContent{}, app::Reset{});
  rig.finish();
  CHECK(read_bytes(dir / "a.csv") == at_press);
}

// ---- The dialog's part ------------------------------------------------------

TEST_CASE("a format that cannot hold the chart says why", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const auto refusal = [&](Format format) {
    return rig.file().refusal(format, Series::Shown, Range::Fetched);
  };
  CHECK(refusal(Format::Csv) == QString{});
  CHECK(refusal(Format::StationNetcdf) == QString{});
  CHECK(refusal(Format::Imeds).contains(QStringLiteral("one series")));
  CHECK(rig.file()
            .propose(Format::Imeds, Series::Shown, Range::Fetched)
            .isEmpty());
  // Nothing was taken, so nothing is written.
  rig.file().saveTo(url_of(dir / "a.imeds"));
  CHECK_FALSE(rig.file().busy());
  CHECK(entry_names(dir.path()).empty());

  // It follows the chart.
  rig.chart.setVisible(gauge::predicted, false);
  CHECK(refusal(Format::Imeds) == QString{});
  rig.chart.setVisible(gauge::observed, false);
  CHECK(refusal(Format::Csv).contains(QStringLiteral("hidden")));
}

TEST_CASE("the proposed file is a URL in the last export's folder",
          "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const auto propose = [&] {
    return rig.file().propose(Format::Csv, Series::Shown, Range::Fetched);
  };
  const QUrl first = propose();
  CHECK(first.isLocalFile());
  CHECK(first.fileName() ==
        QStringLiteral("noaa_coops-8729840-20261219-20261222.csv"));
  rig.file().saveTo(url_of(dir / "a.csv"));
  rig.finish();
  CHECK(propose() == url_of(dir / "noaa_coops-8729840-20261219-20261222.csv"));
}

TEST_CASE("a dismissed save dialog writes nothing", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  REQUIRE(not rig.file()
                  .propose(Format::Csv, Series::Shown, Range::Fetched)
                  .isEmpty());
  const std::weak_ptr<const view::ShownSeries> series =
      rig.chart.content().series()[0].series;
  rig.chart.set_content(ChartContent{}, app::Reset{});
  CHECK_FALSE(series.expired());  // the proposal has it
  rig.file().dropProposal();
  CHECK(series.expired());
  rig.file().saveTo(url_of(dir / "a.csv"));
  CHECK_FALSE(rig.file().busy());
  CHECK(entry_names(dir.path()).empty());
  CHECK(rig.rows() == 0);
}

TEST_CASE("one export at a time", "[app][export]") {
  const ScratchDir dir;
  GlobalPool pool{1};
  Rig rig;
  pool.hold(1);
  rig.save(Format::Csv, dir / "a.csv");
  CHECK(
      rig.file().propose(Format::Csv, Series::Shown, Range::Fetched).isEmpty());
  rig.file().saveTo(url_of(dir / "b.csv"));
  pool.release();
  rig.finish();
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"a.csv"});
  rig.save(Format::Csv, dir / "b.csv");
  rig.finish();
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"a.csv", "b.csv"});
}

// ---- The toasts -------------------------------------------------------------

TEST_CASE("a quick export shows only that it is done", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  rig.save(Format::Csv, dir / "a.csv");
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.body().contains(QStringLiteral("a.csv")));
  CHECK(rig.actions().isEmpty());
  rig.time.advance(Export::progress_delay);
  CHECK(rig.rows() == 1);  // no progress toast afterwards
  rig.time.advance(NotificationListModel::lifetime);
  CHECK(rig.rows() == 0);
}

TEST_CASE("a slow export shows its progress, which becomes the done toast",
          "[app][export]") {
  const ScratchDir dir;
  GlobalPool pool{1};
  Rig rig;
  pool.hold(1);
  rig.save(Format::Csv, dir / "a.csv");
  rig.time.advance(Export::progress_delay - 1ms);
  CHECK(rig.rows() == 0);
  rig.time.advance(1ms);
  REQUIRE(rig.rows() == 1);
  CHECK(rig.title() == QStringLiteral("Exporting…"));
  CHECK(rig.kind() == Toast::Kind::info);
  CHECK(rig.actions() == QStringList{QStringLiteral("Cancel")});
  // How far it is nobody knows, so no bar; and it stays.
  CHECK_FALSE(
      rig.toasts.data(rig.toasts.index(0), NotificationListModel::ProgressRole)
          .isValid());
  rig.time.advance(NotificationListModel::lifetime * 3);
  REQUIRE(rig.rows() == 1);
  pool.release();
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.actions().isEmpty());
}

TEST_CASE("a progress toast the user closed still ends in the done toast",
          "[app][export]") {
  const ScratchDir dir;
  GlobalPool pool{1};
  Rig rig;
  pool.hold(1);
  rig.save(Format::Csv, dir / "a.csv");
  rig.time.advance(Export::progress_delay);
  rig.toasts.dismiss(0);
  CHECK(rig.rows() == 0);
  pool.release();
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
}

// ---- Cancel -----------------------------------------------------------------

namespace {

/// The export was cancelled: the target is as it was, nothing is left beside
/// it, the toast says so, and the next export runs.
void check_cancelled(Rig& rig, const ScratchDir& dir) {
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.title() == QStringLiteral("Export cancelled"));
  CHECK(rig.kind() == Toast::Kind::info);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
  CHECK(read_bytes(dir / "target") == "old");
  rig.chart.set_content(content_from(gauge_specs()), app::Reset{});
  rig.save(Format::Csv, dir / "target");
  rig.finish();
  CHECK(read_bytes(dir / "target") == rig.csv());
}

}  // namespace

TEST_CASE("cancel before the pool runs the export", "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  GlobalPool pool{1};
  Rig rig;
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  pool.hold(1);
  rig.save(format, dir / "target");
  rig.time.advance(Export::progress_delay);
  REQUIRE(rig.rows() == 1);
  rig.toasts.act(0, 0);
  CHECK(rig.rows() == 0);
  CHECK(rig.file().busy());  // until the task has seen it
  pool.release();
  check_cancelled(rig, dir);
}

TEST_CASE("cancel while the file is written", "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig{long_gauge(400'000)};  // over a million rows
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  rig.save(format, dir / "target", Series::All);
  rig.time.advance(Export::progress_delay);
  REQUIRE(mov::test::drive_until([&] { return writing_in(dir); }, 60s));
  rig.toasts.act(0, 0);
  check_cancelled(rig, dir);
}

TEST_CASE("cancel while the netCDF queue is busy with a read",
          "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  DeafRead read{rig.queue};
  rig.save(Format::StationNetcdf, dir / "target");
  // Shaped: the pool is done with it.
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  rig.time.advance(Export::progress_delay);
  REQUIRE(rig.rows() == 1);
  rig.toasts.act(0, 0);
  read.release();
  check_cancelled(rig, dir);
}

TEST_CASE("a queue that drops the write leaves nothing locked",
          "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  DeafRead read{rig.queue};
  rig.save(Format::StationNetcdf, dir / "target");
  // Dropped each time it is found there: the write is posted some turns
  // after the save.
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.queue.cancel_all();
        return not rig.file().busy();
      },
      30s));
  read.release();
  check_cancelled(rig, dir);
}

TEST_CASE("a cancel that comes too late does not hide the file",
          "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  rig.save(Format::Csv, dir / "a.csv");
  rig.time.advance(Export::progress_delay);
  REQUIRE(rig.rows() == 1);
  // Written; its continuation has not run, since no event loop has.
  const auto deadline = std::chrono::steady_clock::now() + 30s;
  while (not std::filesystem::exists(dir / "a.csv")) {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
  rig.toasts.act(0, 0);
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
}

TEST_CASE("an action of an earlier export's toast does nothing",
          "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  rig.save(Format::Csv, dir / "a.csv");
  rig.finish();
  GlobalPool pool{1};
  pool.hold(1);
  rig.save(Format::Csv, dir / "b.csv");
  rig.file().act(Export::cancel_action, {.value = 1});
  pool.release();
  rig.finish();
  CHECK(std::filesystem::exists(dir / "b.csv"));
}

// ---- Errors -----------------------------------------------------------------

TEST_CASE("an export that cannot be written says why", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);

  SECTION("a read-only target") {
    write_bytes(dir / "target", "old");
    std::filesystem::permissions(dir / "target",
                                 std::filesystem::perms::owner_read,
                                 std::filesystem::perm_options::replace);
    rig.save(format, dir / "target");
    rig.finish();
    CHECK(read_bytes(dir / "target") == "old");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
    std::filesystem::permissions(dir / "target",
                                 std::filesystem::perms::owner_all);
  }
  SECTION("a folder that is not there") {
    rig.save(format, dir.path() / "gone" / "target");
    rig.finish();
    CHECK(entry_names(dir.path()).empty());
  }
  SECTION("not a file of this computer") {
    REQUIRE(not rig.file()
                    .propose(format, Series::Shown, Range::Fetched)
                    .isEmpty());
    rig.file().saveTo(QUrl{QStringLiteral("https://example.org/a.csv")});
    CHECK_FALSE(rig.file().busy());
  }
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::error);
  CHECK_FALSE(rig.body().isEmpty());
  CHECK_FALSE(rig.file().busy());
}

// ---- Teardown ---------------------------------------------------------------

TEST_CASE("Export destroyed while its file is written", "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  {
    Rig rig{long_gauge(400'000)};
    rig.save(format, dir / "target", Series::All);
    REQUIRE(mov::test::drive_until([&] { return writing_in(dir); }, 60s));
    rig.exporter.reset();  // then the queue, with the rig
    CHECK(rig.rows() == 0);
  }
  REQUIRE(mov::test::drive_until([&] { return not writing_in(dir); }, 60s));
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
  CHECK(read_bytes(dir / "target") == "old");
}

TEST_CASE("Export destroyed before its file is written", "[app][export]") {
  const ScratchDir dir;
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  GlobalPool pool{1};
  {
    Rig rig;
    pool.hold(1);
    rig.save(format, dir / "target");
    rig.exporter.reset();
    pool.release();
    REQUIRE(mov::test::drive_until(
        [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
        30s));
  }
  mov::test::flush_deferred_deletes();
  CHECK(entry_names(dir.path()).empty());
}
