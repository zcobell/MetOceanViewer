// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Saving an export (mov/app/export.hpp; docs/chart-design.md §6.4, §8): the
// snapshot of a chart, each format into a scratch directory, what is refused,
// the toasts, and a cancel and a teardown before and while the file is
// written. The pool and the netCDF queue are held where a test needs an order
// of events; it waits only through drive_until.

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QThreadPool>
#include <QTimeZone>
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
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "chart_test_support.hpp"
#include "export_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/export.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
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
using mov::test::MessageCapture;
using mov::test::must;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;
using mov::test::app::FakePage;
using mov::test::app::url_of;
using mov::test::chart::content_from;
using mov::test::chart::gauge_specs;
using mov::test::chart::SeriesSpec;
using Scope = Export::Scope;
using Format = Export::Format;
using Series = Export::Series;
using Range = Export::Range;
namespace app = mov::app;
namespace core = mov::core;
namespace gauge = mov::test::chart::gauge;
namespace io = mov::io;
namespace view = mov::view;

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

/// Where a test meets an export's tasks: at poll `at` of their stop token, from
/// 0, the task waits for go_on(). Its polls are counted either way.
class Meeting {
 public:
  explicit Meeting(std::optional<int> at) : at_{at} {}

  /// ExportServices::watch_stop.
  [[nodiscard]] auto watch() const {
    return [state = state_, at = at_](core::StopToken real) {
      return core::StopToken{[state, at, real = std::move(real)] {
        if (state->polls++ == at) {
          state->arrived = true;
          while (not state->go_on) {
            std::this_thread::yield();
          }
        }
        return real.stop_requested();
      }};
    };
  }
  [[nodiscard]] int polls() const { return state_->polls; }
  [[nodiscard]] bool arrived() const { return state_->arrived; }
  void go_on() const { state_->go_on = true; }

 private:
  struct State {
    std::atomic<int> polls{0};
    std::atomic<bool> arrived{false};
    std::atomic<bool> go_on{false};
  };
  std::optional<int> at_;
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

/// station_snapshot of a chart that has one.
[[nodiscard]] view::DetailsSnapshot snapshot_of(
    const Chart& chart, const app::StationSources& stations) {
  auto snapshot = station_snapshot(chart, stations);
  REQUIRE(snapshot.has_value());
  return *std::move(snapshot);
}

/// An Export of a chart of Pensacola's three days, with the services it uses.
struct Rig {
  explicit Rig(ChartContent content = content_from(gauge_specs()),
               std::optional<int> meet_at = std::nullopt)
      : meeting{meet_at} {
    layers.install<mov::test::app::Coops>(
        mov::test::app::layer_of<mov::test::app::Coops>(
            mov::test::app::coops_stations()));
    chart.set_content(std::move(content), app::Reset{});
  }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;
  Rig(Rig&&) = delete;
  Rig& operator=(Rig&&) = delete;
  /// The queue waits for its task, which may wait for the test.
  ~Rig() { meeting.go_on(); }

  [[nodiscard]] Export& file() const { return *exporter; }
  /// Presses Export and accepts the save dialog with `target`.
  void save(Format format, const std::filesystem::path& target,
            Series series = Series::Shown, Range range = Range::Whole) const {
    REQUIRE(exporter->refusal(Scope::Station, format, series, range) ==
            QString{});
    REQUIRE(
        not exporter->propose(Scope::Station, format, series, range).isEmpty());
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
    const auto snapshot =
        snapshot_of(chart, {.catalogs = layers, .projects = projects});
    const auto plan = view::plan_export(request, snapshot);
    REQUIRE(plan.has_value());
    return view::prepare_export(std::get<view::DataPlan>(plan->task()));
  }
  [[nodiscard]] std::string csv(
      view::SeriesChoice series = view::SeriesChoice::shown,
      view::RangeChoice range = view::RangeChoice::whole) const {
    return io::format_csv(
        std::get<view::CsvTables>(tables({.format = view::DataFormat::csv,
                                          .series = series,
                                          .range = range}))
            .tables);
  }

  /// The chart without a Details, whose station it is.
  [[nodiscard]] app::ExportSource chart_alone() const {
    const app::StationSources stations{.catalogs = layers,
                                       .projects = projects};
    return {.chart = chart,
            .snapshot = [this, stations]() -> Snapshot {
              return station_snapshot(chart, stations);
            },
            .words =
                [this, stations] {
                  return app::station_words(app::facts_of(
                      stations, chart.content().series().front().owner));
                },
            .on_change = [](QObject*, const std::function<void()>&) {}};
  }
  [[nodiscard]] app::ExportSource nothing_selected() const {
    return {.chart = chart,
            .snapshot = []() -> Snapshot {
              return std::unexpected{app::NoSnapshot{app::NothingSelected{}}};
            },
            .words = [] { return app::PictureWords{}; },
            .on_change = [](QObject*, const std::function<void()>&) {}};
  }

  using Snapshot = std::expected<view::ExportSnapshot, app::NoSnapshot>;
  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 24}}};
  app::StationLayers layers;
  app::ProjectLayerListModel projects;
  NotificationListModel toasts{time};
  Meeting meeting;
  FakePage page;
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  Chart chart{time, time};
  std::unique_ptr<Export> exporter =
      std::make_unique<Export>(app::ExportServices{
          .station = chart_alone(),
          // Of Details and of a comparison: test_compare_export.cpp.
          .compare = nothing_selected(),
          .netcdf = queue,
          .image_page = page.source(),
          .image_pool = image_pool,
          .toasts = toasts,
          .clock = time,
          .timers = time,
          .watch_stop = meeting.watch()});
};

/// How often the tasks of an export of `format` ask their stop token.
[[nodiscard]] int polls_of(Format format) {
  const ScratchDir dir;
  Rig rig;
  rig.save(format, dir / "target");
  rig.finish();
  REQUIRE(rig.kind() == Toast::Kind::success);
  return rig.meeting.polls();
}

[[nodiscard]] bool pool_idle() {
  return QThreadPool::globalInstance()->activeThreadCount() == 0;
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
  const auto snapshot = snapshot_of(
      rig.chart, {.catalogs = rig.layers, .projects = rig.projects});
  const auto series = rig.chart.content().series();
  REQUIRE(snapshot.series.size() == series.size());
  const view::ExportStation& station = snapshot.series.front().station;
  CHECK(station.ref() == mov::test::chart::station("8729840"));
  CHECK(station.named().name.view() == "Pensacola");
  CHECK(station.place().has_value());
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
  const auto dropped = snapshot_of(rig.chart, sources);
  const view::ExportStation& station = dropped.series.front().station;
  CHECK(station.named().id.view() == "9999999");
  CHECK(station.named().name.empty());
  CHECK_FALSE(station.place().has_value());
  rig.layers.install<mov::test::app::Coops>(nullptr);
  const auto without = snapshot_of(rig.chart, sources);
  CHECK(without.series.front().station == station);
  // Without a position only the CSV can be written.
  CHECK(rig.file().refusal(Scope::Station, Format::Csv, Series::Shown,
                           Range::Whole) == QString{});
  CHECK(rig.file()
            .refusal(Scope::Station, Format::StationNetcdf, Series::Shown,
                     Range::Whole)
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
  const auto snapshot = snapshot_of(rig.chart, sources);
  const core::FileStation* const in_file = rig.projects.station(ref);
  REQUIRE(in_file != nullptr);
  CHECK(snapshot.series.front().station ==
        view::ExportStation{ref, *in_file,
                            core::StationText::make("a.imeds").value()});

  rig.projects.remove(0);
  const auto gone = station_snapshot(rig.chart, sources);
  REQUIRE_FALSE(gone.has_value());
  CHECK(gone.error() == app::NoSnapshot{app::NothingSelected{}});
}

TEST_CASE("a chart of several stations is exported with each under its own",
          "[app][export]") {
  using mov::test::chart::chart_series;
  using mov::test::chart::station;
  const ScratchDir dir;
  Rig rig{mov::test::chart::content_of(
      {chart_series(gauge_specs()[0], station("8729840")),
       chart_series(gauge_specs()[1], station("8729108"))})};
  const auto snapshot = snapshot_of(
      rig.chart, {.catalogs = rig.layers, .projects = rig.projects});
  REQUIRE(snapshot.series.size() == 2);
  CHECK(snapshot.series[0].station.ref() == station("8729840"));
  CHECK(snapshot.series[1].station.ref() == station("8729108"));
  rig.save(Format::StationNetcdf, dir / "a.nc", Series::All);
  rig.finish();
  CHECK(read_nc(dir / "a.nc").stations().size() == 2);
}

TEST_CASE("a line whose layer is gone is left out of the export",
          "[app][export]") {
  using mov::test::chart::chart_series;
  Rig rig;
  const view::LayerId layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("a.imeds"));
  rig.chart.set_content(
      mov::test::chart::content_of(
          {chart_series(gauge_specs()[0], mov::test::chart::station("8729840")),
           chart_series(
               gauge_specs()[1],
               view::ProjectStationRef{.layer = layer, .station = 0})}),
      app::Reset{});
  const app::StationSources sources{.catalogs = rig.layers,
                                    .projects = rig.projects};
  CHECK(snapshot_of(rig.chart, sources).series.size() == 2);
  rig.projects.remove(0);
  CHECK(snapshot_of(rig.chart, sources).series.size() == 1);
}

TEST_CASE("a chart without series exports nothing", "[app][export]") {
  const Rig rig{ChartContent{}};
  CHECK_FALSE(station_snapshot(
                  rig.chart, {.catalogs = rig.layers, .projects = rig.projects})
                  .has_value());
  CHECK_FALSE(
      rig.file()
          .refusal(Scope::Station, Format::Csv, Series::All, Range::Whole)
          .isEmpty());
  CHECK(rig.file()
            .propose(Scope::Station, Format::Csv, Series::All, Range::Whole)
            .isEmpty());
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
                                    .range = view::RangeChoice::whole});
  REQUIRE(io::write_station_netcdf(
              dir / "direct.nc",
              std::get<view::StationNetcdfTable>(prepared).table, {},
              std::chrono::floor<std::chrono::seconds>(rig.time.now()))
              .has_value());
  CHECK(read_bytes(dir / "a.nc") == read_bytes(dir / "direct.nc"));
}

TEST_CASE("an export says what the user did to its series", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const view::LayerId id = mov::test::app::add_table(
      rig.projects, mov::test::app::run_table(), QStringLiteral("run"));
  const app::StationLayer& layer = *app::stations_of(*rig.projects.find(id));
  auto fields = layer.set().series.fields();
  fields.later = std::chrono::hours{1};
  fields.columns[0].shift =
      core::Raise{core::Length::in(0.12, core::LengthUnit::meter)};
  fields.columns[2].stated.unit = core::SpeedUnit::knot;
  REQUIRE(rig.projects.set_series(id, fields));
  const app::Displayed shown = app::derive_display(
      {.source = app::ProjectSeries{.layer = layer.data(),
                                    .station = 0,
                                    .settings = layer.set().series,
                                    .role = view::LayerRole::observations},
       .inputs = {.units = core::UnitSystem::metric, .column = std::nullopt}},
      {.owner = view::ProjectStationRef{.layer = id, .station = 0},
       .requested = {},
       .zone = QTimeZone::utc(),
       .now = rig.time.now()});
  rig.chart.set_content(shown.chart(), app::Reset{});

  const QString raised =
      QStringLiteral("Water level: raised 0.12 m, 1 h later");
  // In every format: a CSV cannot say it itself.
  for (const Format format :
       {Format::Csv, Format::StationNetcdf, Format::Png}) {
    CAPTURE(format);
    const QStringList told = rig.exporter->altered(Scope::Station, format,
                                                   Series::All, Range::Whole);
    REQUIRE(told.size() == 3);
    CHECK(told[0] == raised);
    CHECK(told[1] == QStringLiteral("Wind speed: 1 h later"));
    CHECK(told[2].endsWith(
        QStringLiteral(": 1 h later; unit kt stated by the user")));
  }
  rig.save(Format::StationNetcdf, dir / "a.nc", Series::All);
  rig.finish();
  CHECK(rig.details().contains(raised));

  // The file says it too, whoever gets it.
  const auto prepared = rig.tables({.format = view::DataFormat::station_netcdf,
                                    .series = view::SeriesChoice::all,
                                    .range = view::RangeChoice::whole});
  const auto& netcdf = std::get<view::StationNetcdfTable>(prepared);
  const std::string comment = mov::test::must(netcdf.comment);
  CHECK(comment.starts_with(
      "Pensacola (Pensacola), Water level: raised 0.12 m, 1 h later\n"));
  REQUIRE(io::write_station_netcdf(
              dir / "direct.nc", netcdf.table, {.comment = comment},
              std::chrono::floor<std::chrono::seconds>(rig.time.now()))
              .has_value());
  CHECK(read_bytes(dir / "a.nc") == read_bytes(dir / "direct.nc"));
}

TEST_CASE("an export of a model's wind holds the file's own columns",
          "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const view::LayerId id = mov::test::app::add_table(
      rig.projects, mov::test::app::wind_table(), QStringLiteral("fort.72"));
  const auto layer = app::stations_of(*rig.projects.find(id))->data();
  const app::Displayed shown = app::derive_display(
      {.source = mov::test::app::series_as_read(layer, 0),
       .inputs = {.units = core::UnitSystem::metric, .column = std::nullopt}},
      {.owner = view::ProjectStationRef{.layer = id, .station = 0},
       .requested = {},
       .zone = QTimeZone::utc(),
       .now = rig.time.now()});
  REQUIRE(shown.chart().series().size() == 4);
  rig.chart.set_content(shown.chart(), app::Reset{});

  for (const Series series : {Series::Shown, Series::All}) {
    CAPTURE(series);
    CHECK(rig.exporter->computed(Scope::Station, Format::StationNetcdf, series,
                                 Range::Whole) ==
          QStringList{
              QStringLiteral("Wind speed: computed from its components"),
              QStringLiteral(
                  "Wind direction (from): computed from its components")});
    rig.save(Format::StationNetcdf, dir / "wind.nc", series);
    rig.finish();
    const core::StationTable table = read_nc(dir / "wind.nc");
    REQUIRE(table.schema().size() == 2);
    CHECK(table.column_of(core::Quantity::wind_u).has_value());
    CHECK(table.column_of(core::Quantity::wind_v).has_value());
  }
  CHECK(rig.exporter
            ->computed(Scope::Station, Format::Png, Series::Shown, Range::Whole)
            .isEmpty());
}

TEST_CASE("an export writes the chart as an image", "[app][export][image]") {
  const auto [format, asked, suffix, on_gui_thread] =
      GENERATE(std::tuple{Format::Png, view::ImageFormat::png, ".png", false},
               std::tuple{Format::Pdf, view::ImageFormat::pdf, ".pdf", true});
  CAPTURE(suffix);
  const ScratchDir dir;
  Rig rig;
  rig.chart.zoomAt(0.5, 1.0 / 3.0);
  const QUrl proposed =
      rig.file().propose(Scope::Station, format, Series::All, Range::Whole);
  // The days of the window, whatever range the data's choice names.
  CHECK(proposed.fileName() ==
        QStringLiteral("noaa_coops-8729840-20261220-20261221") +
            QLatin1String{suffix});
  CHECK(rig.page.asked_for == asked);
  CHECK(rig.page.asked_panes == 1);
  // It is of the chart at the press: the shown series, not all.
  rig.chart.setVisible(gauge::predicted, false);
  rig.file().saveTo(url_of(dir / "target"));
  rig.chart.set_content(ChartContent{}, app::Reset{});
  rig.finish();
  CHECK(read_bytes(dir / "target") == "an image of Pensacola with 2 series");
  CHECK(rig.page.times_painted() == 1);
  // QPdfWriter is no device for another thread.
  CHECK(rig.page.painted_on_gui_thread() == on_gui_thread);
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
}

TEST_CASE("a series in a pane of its own is told to the image's page",
          "[app][export][image]") {
  Rig rig;
  rig.chart.setVisible(gauge::residual, true);
  static_cast<void>(rig.file().propose(Scope::Station, Format::Png,
                                       Series::Shown, Range::Whole));
  CHECK(rig.page.asked_panes == 2);
}

TEST_CASE("an image waits for nothing on the global pool",
          "[app][export][image]") {
  const ScratchDir dir;
  Rig rig;
  GlobalPool pool{1};
  pool.hold(1);
  rig.save(GENERATE(Format::Png, Format::Pdf), dir / "target");
  rig.finish();
  CHECK(rig.kind() == Toast::Kind::success);
}

TEST_CASE("a station without a row has no image", "[app][export][image]") {
  // As the empty station of tests/fixtures/io/imeds/empty_station.imeds.
  SeriesSpec spec = gauge_specs().front();
  spec.count = 0;
  const Rig rig{content_from({spec})};
  REQUIRE_FALSE(rig.chart.viewport().has_value());
  const Format format = GENERATE(Format::Png, Format::Pdf);
  CHECK(rig.file()
            .refusal(Scope::Station, format, Series::Shown, Range::Whole)
            .contains(QStringLiteral("no data")));
  CHECK(rig.file()
            .propose(Scope::Station, format, Series::Shown, Range::Whole)
            .isEmpty());
  CHECK_FALSE(rig.page.asked_for.has_value());
}

TEST_CASE("an image needs a shown series", "[app][export][image]") {
  Rig rig;
  for (const int i : {gauge::observed, gauge::predicted}) {
    rig.chart.setVisible(i, false);
  }
  const Format format = GENERATE(Format::Png, Format::Pdf);
  // All is a choice of the data formats.
  CHECK(rig.file()
            .refusal(Scope::Station, format, Series::All, Range::Whole)
            .contains(QStringLiteral("hidden")));
  CHECK(rig.file()
            .propose(Scope::Station, format, Series::All, Range::Whole)
            .isEmpty());
  CHECK_FALSE(rig.page.asked_for.has_value());
}

TEST_CASE("an image that cannot be made says why and writes nothing",
          "[app][export][image]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  const Format format = GENERATE(Format::Png, Format::Pdf);
  struct Case {
    std::optional<app::ImageExportError> fails;
    bool throws = false;
    QSizeF size;
    int painted;
    QString why;
  };
  const auto c =
      GENERATE(Case{.fails = std::nullopt,
                    .size = {1000.0, 60.0},
                    .painted = 0,
                    .why = QStringLiteral("no room")},
               Case{.fails = app::ImageExportError::paint_begin_failed,
                    .size = {1000.0, 700.0},
                    .painted = 1,
                    .why = QStringLiteral("memory")},
               Case{.fails = app::ImageExportError::encode_failed,
                    .size = {1000.0, 700.0},
                    .painted = 1,
                    .why = QStringLiteral("could not be turned into a file")},
               Case{.fails = std::nullopt,
                    .throws = true,
                    .size = {1000.0, 700.0},
                    .painted = 1,
                    .why = QStringLiteral("memory")});
  INFO(c.why.toStdString());
  rig.page.fails = c.fails;
  rig.page.throws = c.throws;
  rig.page.size = c.size;
  rig.save(format, dir / "target");
  rig.finish();
  CHECK(rig.page.times_painted() == c.painted);
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::error);
  CHECK(rig.body().contains(c.why));
  CHECK(read_bytes(dir / "target") == "old");
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
  // The next one runs.
  rig.page.size = {1000.0, 700.0};
  rig.page.fails.reset();
  rig.page.throws = false;
  rig.save(format, dir / "target");
  rig.finish();
  CHECK(read_bytes(dir / "target") == "an image of Pensacola with 2 series");
}

TEST_CASE("a PDF cancelled once it is laid out is not painted",
          "[app][export][image]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  rig.save(Format::Pdf, dir / "target");
  // Laid out; its continuation has not run, since no event loop has.
  const auto deadline = std::chrono::steady_clock::now() + 30s;
  while (rig.meeting.polls() < 2 or rig.image_pool.activeThreadCount() > 0) {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
  rig.file().cancel();
  rig.finish();
  CHECK(rig.page.times_painted() == 0);
  CHECK(rig.title() == QStringLiteral("Export cancelled"));
  CHECK(read_bytes(dir / "target") == "old");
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
  REQUIRE(
      not rig.file()
              .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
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
    return rig.file().refusal(Scope::Station, format, Series::Shown,
                              Range::Whole);
  };
  CHECK(refusal(Format::Csv) == QString{});
  CHECK(refusal(Format::StationNetcdf) == QString{});
  CHECK(refusal(Format::Imeds).contains(QStringLiteral("one series")));
  CHECK(rig.file()
            .propose(Scope::Station, Format::Imeds, Series::Shown, Range::Whole)
            .isEmpty());
  // Nothing was taken, so nothing is written, and that is told.
  {
    const MessageCapture messages;
    rig.file().saveTo(url_of(dir / "a.imeds"));
    CHECK(messages.any_contains("without a proposal"));
  }
  CHECK_FALSE(rig.file().busy());
  CHECK(entry_names(dir.path()).empty());
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::error);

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
    return rig.file().propose(Scope::Station, Format::Csv, Series::Shown,
                              Range::Whole);
  };
  const QUrl first = propose();
  CHECK(first.isLocalFile());
  CHECK(first.fileName() ==
        QStringLiteral("noaa_coops-8729840-20261219-20261222.csv"));
  rig.file().saveTo(url_of(dir / "a.csv"));
  rig.finish();
  CHECK(propose() == url_of(dir / "noaa_coops-8729840-20261219-20261222.csv"));

  // A file that was not written does not move it.
  rig.file().saveTo(url_of(dir / "gone" / "a.csv"));
  rig.finish();
  CHECK(propose() == url_of(dir / "noaa_coops-8729840-20261219-20261222.csv"));
}

TEST_CASE("a folder that is gone is not proposed again", "[app][export]") {
  const ScratchDir dir;
  const std::filesystem::path folder = dir / "drive";
  std::filesystem::create_directory(folder);
  Rig rig;
  rig.save(Format::Csv, folder / "a.csv");
  rig.finish();
  std::filesystem::remove_all(folder);
  const QUrl proposed = rig.file().propose(Scope::Station, Format::Csv,
                                           Series::Shown, Range::Whole);
  CHECK(QFileInfo{proposed.toLocalFile()}.absolutePath() == QDir::homePath());
}

TEST_CASE("an export removes what a crash left of an earlier one",
          "[app][export]") {
  const ScratchDir dir;
  const std::filesystem::path left = dir / ".mov-0123456789abcdef.tmp";
  write_bytes(left, "half a file");
  std::filesystem::last_write_time(
      left, std::filesystem::file_time_type::clock::now() - 48h);
  Rig rig;
  rig.save(
      GENERATE(Format::Csv, Format::StationNetcdf, Format::Png, Format::Pdf),
      dir / "target");
  rig.finish();
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
}

TEST_CASE("a dismissed save dialog writes nothing", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  REQUIRE(
      not rig.file()
              .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
              .isEmpty());
  const std::weak_ptr<const view::ShownSeries> series =
      rig.chart.content().series()[0].series;
  rig.chart.set_content(ChartContent{}, app::Reset{});
  CHECK_FALSE(series.expired());  // the proposal has it
  rig.file().dropProposal();
  CHECK(series.expired());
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
  CHECK(rig.file()
            .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
            .isEmpty());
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
  CHECK(rig.actions().isEmpty());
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
  const Format format =
      GENERATE(Format::Csv, Format::StationNetcdf, Format::Png, Format::Pdf);
  pool.hold(1);
  rig.save(format, dir / "target");
  rig.time.advance(Export::progress_delay);
  REQUIRE(rig.rows() == 1);
  rig.toasts.act(0, 0);
  // Until the task has seen it.
  CHECK(rig.file().busy());
  const auto cancelling = [&rig] {
    return rig.rows() == 1 and rig.title() == QStringLiteral("Cancelling…") and
           rig.kind() == Toast::Kind::info and rig.actions().isEmpty();
  };
  CHECK(cancelling());
  // A second press, and a new export meanwhile, change nothing.
  rig.file().act(Export::cancel_action, {.value = 1});
  rig.file().cancel();
  CHECK(cancelling());
  CHECK(rig.file()
            .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
            .isEmpty());
  // It stays as long as that takes.
  rig.time.advance(NotificationListModel::lifetime * 2);
  CHECK(cancelling());
  pool.release();
  check_cancelled(rig, dir);
}

// What tells an export that is saved from one that is being cancelled.
TEST_CASE("saving is told as it changes", "[app][export]") {
  const ScratchDir dir;
  Rig rig{content_from(gauge_specs()), 0};
  std::vector<bool> told;
  QObject::connect(&rig.file(), &Export::savingChanged,
                   [&] { told.push_back(rig.file().saving()); });
  CHECK_FALSE(rig.file().saving());
  rig.save(Format::Csv, dir / "target");
  CHECK(told == std::vector<bool>{true});
  SECTION("saved") {
    rig.meeting.go_on();
    rig.finish();
  }
  SECTION("cancelled: told at once, not again at the end") {
    rig.file().cancel();
    CHECK(rig.file().busy());
    CHECK(told == std::vector<bool>{true, false});
    rig.meeting.go_on();
    rig.finish();
  }
  CHECK(told == std::vector<bool>{true, false});
}

TEST_CASE("cancel without the progress toast", "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  GlobalPool pool{1};
  Rig rig;
  rig.file().cancel();  // nothing to cancel
  CHECK(rig.rows() == 0);
  pool.hold(1);
  rig.save(Format::Csv, dir / "target");
  rig.file().cancel();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.title() == QStringLiteral("Cancelling…"));
  // Closed, it does not come back: only the end does.
  rig.toasts.dismiss(0);
  rig.file().cancel();
  rig.time.advance(Export::progress_delay);
  CHECK(rig.rows() == 0);
  pool.release();
  check_cancelled(rig, dir);
}

TEST_CASE("cancel at every poll of the export, the last one included",
          "[app][export]") {
  const Format format =
      GENERATE(Format::Csv, Format::Imeds, Format::StationNetcdf, Format::Png,
               Format::Pdf);
  std::vector<SeriesSpec> specs = gauge_specs();
  if (format == Format::Imeds) {
    specs.resize(1);
  }
  const int polls = [&] {
    const ScratchDir dir;
    Rig rig{content_from(specs)};
    rig.save(format, dir / "target");
    rig.finish();
    REQUIRE(rig.kind() == Toast::Kind::success);
    return rig.meeting.polls();
  }();
  // A data file: before and after shaping, its writer's first chunk and around
  // the fsync. An image: before and after the layout, in the paint of a PNG
  // (a PDF's is on the GUI thread), before the write and around the fsync.
  REQUIRE(polls >= (format == Format::Png ? 6 : 5));
  for (int at = 0; at < polls; ++at) {
    CAPTURE(polls, at);
    const ScratchDir dir;
    write_bytes(dir / "target", "old");
    Rig rig{content_from(specs), at};
    rig.save(format, dir / "target");
    REQUIRE(mov::test::drive_until([&] { return rig.meeting.arrived(); }, 30s));
    if (at == polls - 1) {
      // Written beside the target, whole: only the rename is left.
      CHECK(entry_names(dir.path()).size() == 2);
    }
    rig.file().cancel();
    rig.meeting.go_on();
    check_cancelled(rig, dir);
  }
}

TEST_CASE("cancel while the netCDF queue is busy with a read",
          "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  DeafRead read{rig.queue};
  rig.save(Format::StationNetcdf, dir / "target");
  // Shaped: the pool is done with it, and some turns later the write is queued.
  REQUIRE(mov::test::drive_until(pool_idle, 30s));
  REQUIRE(mov::test::drive_until([n = 0]() mutable { return ++n > 20; }, 30s));
  CHECK(rig.file().busy());
  rig.time.advance(Export::progress_delay);
  REQUIRE(rig.rows() == 1);
  rig.toasts.act(0, 0);
  // It does not wait for the read.
  check_cancelled(rig, dir);
  read.release();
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

// ---- A text or an image that is ready to be made ----------------------------

namespace {

[[nodiscard]] app::TextToSave marks_text(std::string text = "a,b\r\n1,2\r\n") {
  return {.file_name = "marks-Ivan.csv",
          .text = [text = std::move(text)] { return text; }};
}

/// An image of nothing in particular, painted on `thread`.
[[nodiscard]] app::ImageToSave some_image(app::PaintThread thread) {
  return {
      .file_name = "scatter-Ivan.png",
      .image = {
          .lay_out = [thread]()
              -> std::expected<app::ImageJob::Paint, app::ImageExportError> {
            return [thread](const core::StopToken& stop) -> app::ImageBytes {
              const bool on_gui = QThread::currentThread() ==
                                  QCoreApplication::instance()->thread();
              if (stop.stop_requested()) {
                return std::unexpected{app::export_cancelled()};
              }
              return on_gui == (thread == app::PaintThread::gui)
                         ? QByteArray{"an image"}
                         : QByteArray{"on the wrong thread"};
            };
          },
          .paint_on = thread}};
}

/// Proposes the text (0), or the image painted on the pool (1) or on the GUI
/// thread (2).
[[nodiscard]] QUrl propose_ready(Export& file, int kind) {
  return kind == 0   ? file.propose(marks_text())
         : kind == 1 ? file.propose(some_image(app::PaintThread::pool))
                     : file.propose(some_image(app::PaintThread::gui));
}

}  // namespace

TEST_CASE("a text or an image made elsewhere is saved as an export is",
          "[app][export]") {
  const ScratchDir dir;
  // Neither needs a chart.
  Rig rig{ChartContent{}};
  const int kind = GENERATE(0, 1, 2);
  const QUrl proposed = propose_ready(rig.file(), kind);
  CHECK(proposed.fileName() == (kind == 0
                                    ? QStringLiteral("marks-Ivan.csv")
                                    : QStringLiteral("scatter-Ivan.png")));
  rig.file().saveTo(url_of(dir / "saved"));
  CHECK(rig.file().busy());
  rig.finish();
  CHECK(read_bytes(dir / "saved") ==
        (kind == 0 ? "a,b\r\n1,2\r\n" : "an image"));
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.body().contains(QStringLiteral("saved")));
  // The next one is proposed beside it, whatever it is of.
  CHECK(rig.file().propose(marks_text()) == url_of(dir / "marks-Ivan.csv"));
}

TEST_CASE("a ready text or image is one of the exports of which there is one",
          "[app][export]") {
  const ScratchDir dir;
  GlobalPool pool{1};
  Rig rig;
  pool.hold(1);
  REQUIRE_FALSE(rig.file().propose(marks_text()).isEmpty());
  rig.file().saveTo(url_of(dir / "a.csv"));
  const int kind = GENERATE(0, 1, 2);
  CHECK(propose_ready(rig.file(), kind).isEmpty());
  CHECK(rig.file()
            .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
            .isEmpty());
  // So there is nothing to save.
  rig.file().saveTo(url_of(dir / "b.csv"));
  pool.release();
  rig.finish();
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"a.csv"});
  // Nor after the dialog was dismissed.
  REQUIRE_FALSE(propose_ready(rig.file(), kind).isEmpty());
  rig.file().dropProposal();
  rig.file().saveTo(url_of(dir / "c.csv"));
  CHECK_FALSE(rig.file().busy());
}

TEST_CASE("cancel at every poll of a ready text or image", "[app][export]") {
  const int kind = GENERATE(0, 1, 2);
  const int polls = [&] {
    const ScratchDir dir;
    Rig rig;
    REQUIRE_FALSE(propose_ready(rig.file(), kind).isEmpty());
    rig.file().saveTo(url_of(dir / "target"));
    rig.finish();
    REQUIRE(rig.kind() == Toast::Kind::success);
    return rig.meeting.polls();
  }();
  // Before and after it is made, and around the fsync.
  REQUIRE(polls >= 4);
  for (int at = 0; at < polls; ++at) {
    CAPTURE(kind, polls, at);
    const ScratchDir dir;
    write_bytes(dir / "target", "old");
    Rig rig{content_from(gauge_specs()), at};
    REQUIRE_FALSE(propose_ready(rig.file(), kind).isEmpty());
    rig.file().saveTo(url_of(dir / "target"));
    REQUIRE(mov::test::drive_until([&] { return rig.meeting.arrived(); }, 30s));
    rig.file().cancel();
    rig.meeting.go_on();
    check_cancelled(rig, dir);
  }
}

TEST_CASE("a ready text or image that cannot be made says why",
          "[app][export]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  const bool is_text = GENERATE(true, false);
  const QUrl proposed =
      is_text ? rig.file().propose(app::TextToSave{
                    .file_name = "marks.csv",
                    .text = []() -> std::string { throw std::bad_alloc{}; }})
              : rig.file().propose(app::ImageToSave{
                    .file_name = "scatter.png",
                    .image = {.lay_out =
                                  [] {
                                    return std::unexpected{
                                        app::ImageExportError::no_room};
                                  },
                              .paint_on = app::PaintThread::pool}});
  REQUIRE_FALSE(proposed.isEmpty());
  rig.file().saveTo(url_of(dir / "target"));
  rig.finish();
  REQUIRE(rig.rows() == 1);
  CHECK(rig.kind() == Toast::Kind::error);
  CHECK(rig.body().contains(is_text ? QStringLiteral("memory")
                                    : QStringLiteral("no room")));
  CHECK(read_bytes(dir / "target") == "old");
}

// ---- Errors -----------------------------------------------------------------

TEST_CASE("an export that cannot be written says why", "[app][export]") {
  const ScratchDir dir;
  Rig rig;
  const Format format =
      GENERATE(Format::Csv, Format::StationNetcdf, Format::Png, Format::Pdf);
  // The system's reason, whichever writer met it.
  const auto told = [&rig](std::errc cause) {
    REQUIRE(rig.rows() == 1);
    CHECK(rig.kind() == Toast::Kind::error);
    INFO(rig.body().toStdString());
    CHECK(rig.body().contains(
        QString::fromStdString(std::make_error_code(cause).message())));
    CHECK_FALSE(rig.file().busy());
  };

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
    told(std::errc::permission_denied);
  }
  SECTION("a folder that is not there") {
    rig.save(format, dir.path() / "gone" / "target");
    rig.finish();
    CHECK(entry_names(dir.path()).empty());
    told(std::errc::no_such_file_or_directory);
  }
  SECTION("a folder of that name") {
    std::filesystem::create_directory(dir / "target");
    rig.save(format, dir / "target");
    rig.finish();
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
    told(std::errc::is_a_directory);
  }
  SECTION("not a file of this computer") {
    REQUIRE(
        not rig.file()
                .propose(Scope::Station, format, Series::Shown, Range::Whole)
                .isEmpty());
    rig.file().saveTo(QUrl{QStringLiteral("https://example.org/a.csv")});
    CHECK_FALSE(rig.file().busy());
    REQUIRE(rig.rows() == 1);
    CHECK(rig.kind() == Toast::Kind::error);
    CHECK(rig.body().contains(QStringLiteral("this computer")));
  }
}

// ---- Quitting (mov/app/quit_guard.hpp) --------------------------------------

namespace {

/// The guard over a Rig's Export, counting what it says.
struct GuardRig : Rig {
  using Rig::Rig;

  app::QuitGuard guard{file()};
  int asked = 0;
  int agreed = 0;
  // Each time it agreed, it had nothing left to ask.
  bool agreed_freely = true;
  QMetaObject::Connection asking =
      QObject::connect(&guard, &app::QuitGuard::askingChanged, &guard,
                       [this] { asked += guard.asking() ? 1 : 0; });
  QMetaObject::Connection quits =
      QObject::connect(&guard, &app::QuitGuard::quitAgreed, &guard, [this] {
        ++agreed;
        agreed_freely = agreed_freely and guard.requestQuit();
      });
};

}  // namespace

TEST_CASE("quitting asks nothing when no export is being saved",
          "[app][export][quit]") {
  const ScratchDir dir;
  GuardRig rig;
  CHECK(rig.guard.requestQuit());
  // The save dialog is open: nothing is being saved yet.
  REQUIRE_FALSE(
      rig.file()
          .propose(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
          .isEmpty());
  CHECK(rig.guard.requestQuit());
  rig.file().saveTo(url_of(dir / "target"));
  rig.finish();
  CHECK(rig.guard.requestQuit());
  // Answers to no question.
  rig.guard.keepSaving();
  rig.guard.quitAnyway();
  CHECK(rig.asked == 0);
  CHECK(rig.agreed == 0);
}

TEST_CASE("quitting while an export is being saved asks",
          "[app][export][quit]") {
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  GuardRig rig{content_from(gauge_specs()), 0};
  rig.save(format, dir / "target");
  CHECK_FALSE(rig.guard.requestQuit());
  CHECK(rig.guard.asking());
  // Asked to quit again meanwhile: the same question.
  CHECK_FALSE(rig.guard.requestQuit());
  CHECK(rig.asked == 1);
  CHECK(rig.agreed == 0);

  SECTION("keep saving") {
    rig.guard.keepSaving();
    CHECK_FALSE(rig.guard.asking());
    CHECK(rig.file().saving());
    // The next one asks again.
    CHECK_FALSE(rig.guard.requestQuit());
    CHECK(rig.asked == 2);
    rig.guard.keepSaving();
    rig.meeting.go_on();
    rig.finish();
    CHECK(rig.kind() == Toast::Kind::success);
    CHECK(read_bytes(dir / "target") != "old");
    CHECK(rig.agreed == 0);
  }
  SECTION("quit") {
    rig.guard.quitAnyway();
    CHECK_FALSE(rig.guard.asking());
    CHECK(rig.agreed == 1);
    CHECK(rig.agreed_freely);
    // The export has not heard it yet, and nobody waits for that.
    CHECK(rig.file().busy());
    CHECK(rig.guard.requestQuit());
    rig.meeting.go_on();
    rig.finish();
    CHECK(read_bytes(dir / "target") == "old");
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
    CHECK(rig.agreed == 1);
  }
  SECTION("the export ends well") {
    rig.meeting.go_on();
    rig.finish();
    CHECK_FALSE(rig.guard.asking());
    CHECK(rig.agreed == 1);
    CHECK(rig.agreed_freely);
    CHECK(rig.guard.requestQuit());
    CHECK(read_bytes(dir / "target") != "old");
  }
  SECTION("the export is cancelled elsewhere, as the session ends") {
    rig.file().cancel();
    CHECK(rig.guard.requestQuit());
    rig.meeting.go_on();
    rig.finish();
    CHECK_FALSE(rig.guard.asking());
    CHECK(rig.agreed == 0);
    CHECK(read_bytes(dir / "target") == "old");
  }
}

TEST_CASE("an export that fails while the quit is asked about keeps the app",
          "[app][export][quit]") {
  const Format format = GENERATE(Format::Csv, Format::StationNetcdf);
  const ScratchDir dir;
  GuardRig rig{content_from(gauge_specs()), 0};
  rig.save(format, dir.path() / "gone" / "target");
  REQUIRE_FALSE(rig.guard.requestQuit());
  rig.meeting.go_on();
  rig.finish();
  CHECK_FALSE(rig.guard.asking());
  CHECK(rig.agreed == 0);
  CHECK(rig.kind() == Toast::Kind::error);
}

// Its toast has something to say, which nobody would read (D129, provisional).
TEST_CASE("an export that ends with a remark keeps the app",
          "[app][export][quit]") {
  const Format format = GENERATE(Format::Imeds, Format::StationNetcdf);
  const ScratchDir dir;
  std::vector<SeriesSpec> specs = gauge_specs();
  specs.resize(1);
  specs[0].unit = core::LengthUnit::foot;  // written in m
  GuardRig rig{content_from(specs), 0};
  rig.save(format, dir / "target");
  REQUIRE_FALSE(rig.guard.requestQuit());
  rig.meeting.go_on();
  rig.finish();
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK_FALSE(rig.details().isEmpty());
  CHECK_FALSE(rig.guard.asking());
  CHECK(rig.agreed == 0);
}

TEST_CASE("quitting asks nothing once the export was cancelled",
          "[app][export][quit]") {
  const ScratchDir dir;
  GuardRig rig{content_from(gauge_specs()), 0};
  rig.save(Format::Csv, dir / "target");
  rig.file().cancel();
  REQUIRE(rig.file().busy());
  CHECK_FALSE(rig.file().saving());
  CHECK(rig.guard.requestQuit());
  CHECK(rig.asked == 0);
}

// ---- Teardown ---------------------------------------------------------------

TEST_CASE("Export destroyed while its file is written", "[app][export]") {
  const Format format =
      GENERATE(Format::Csv, Format::StationNetcdf, Format::Png);
  const int polls = polls_of(format);
  for (int at = 0; at < polls; ++at) {
    CAPTURE(polls, at);
    const ScratchDir dir;
    write_bytes(dir / "target", "old");
    {
      Rig rig{content_from(gauge_specs()), at};
      rig.save(format, dir / "target");
      REQUIRE(
          mov::test::drive_until([&] { return rig.meeting.arrived(); }, 30s));
      rig.exporter.reset();
      CHECK(rig.rows() == 0);
      rig.meeting.go_on();
    }  // then the images' pool and the queue, which wait for their tasks
    REQUIRE(mov::test::drive_until(pool_idle, 30s));
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
    CHECK(read_bytes(dir / "target") == "old");
  }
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
    REQUIRE(mov::test::drive_until(pool_idle, 30s));
  }
  mov::test::flush_deferred_deletes();
  CHECK(entry_names(dir.path()).empty());
}
