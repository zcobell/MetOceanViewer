// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Outputs of ADCIRC through Add data (docs/phase6-design.md §2.1): what is
// found before the user is asked, what each answer comes to, the answers of one
// file for the others of its run, and the layer that is made of them. Real
// files: tests/fixtures/io/adcirc, and netCDF files of mov_nc_fixtures.

#include <QAbstractItemModel>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "fake_range.hpp"
#include "model_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/place_looks.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AddData;
using mov::app::PlaceLooks;
using mov::app::RunOptions;
using mov::app::StationLayer;
using mov::test::ncgen::AdcircNc;
using mov::view::AddStatus;
namespace core = mov::core;
namespace io = mov::io;

QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}
QUrl fixture_url(std::string_view relative) {
  return url_of(mov::test::fixture(relative));
}

constexpr std::string_view fort61 = "io/adcirc/legacy/fort.61";
constexpr std::string_view fort62 = "io/adcirc/legacy/fort.62";
constexpr std::string_view stations = "io/adcirc/legacy/stations.csv";

const QString looking = QStringLiteral("Looking at the stations…");

/// Add data with a list of files, over a time that the test moves.
struct Rig {
  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::test::app::FakeRange range{time, display};
  AddData add{{.queue = queue,
               .projects = projects,
               .toasts = toasts,
               .timers = time,
               .clock = time,
               .display = display,
               .settings = settings,
               .range = range}};
  RunOptions& run = *add.run();

  void drop(const QList<QUrl>& urls) {
    add.addFiles(urls);
    drive();
  }
  void drive() {
    REQUIRE(mov::test::drive_until([this] { return add.pendingCount() == 0; },
                                   30s));
  }
  /// Lets the look for the stations that an answer asked for end, in the file
  /// of the pane.
  void look() {
    time.advance(PlaceLooks::delay);
    REQUIRE(mov::test::drive_until(
        [this] {
          return run.crsHint() != looking and
                 not(run.crsHint().isEmpty() and run.crsProblem().isEmpty() and
                     run.stationFileProblem().isEmpty());
        },
        30s));
  }
  /// Lets every task end that is on the queue or on the pool, and its answer
  /// come here.
  void settle() {
    const auto last = queue.read(
        [](const io::ReadContext&) -> std::expected<bool, io::Error> {
          return true;
        });
    REQUIRE(mov::test::drive_until(
        [&] {
          return last.result.isFinished() and
                 QThreadPool::globalInstance()->activeThreadCount() == 0;
        },
        30s));
    // The watchers hear of it by an event each.
    REQUIRE(mov::test::drive_until(
        [turns = 0]() mutable { return ++turns > 3; }, 30s));
  }
  [[nodiscard]] const std::vector<mov::app::AddFile>& files() {
    return add.files()->files();
  }
  [[nodiscard]] QString status_text(int row) {
    const mov::app::AddFileListModel& model = *add.files();
    return model
        .data(model.index(row), mov::app::AddFileListModel::StatusTextRole)
        .toString();
  }
  /// The settings of the first column of layer `row`.
  [[nodiscard]] core::ColumnStatement stated(std::size_t row) const {
    return stations_of(projects.layers()[row])
        ->set()
        .series.column(core::ColumnIndex{0})
        .stated;
  }
  /// The unit of the first column of layer `row`, as read.
  [[nodiscard]] std::optional<core::Unit> unit(std::size_t row) const {
    return stations_of(projects.layers()[row])
        ->data()
        ->table->schema()
        .front()
        .unit();
  }
  [[nodiscard]] core::Time first_time(std::size_t row) const {
    return stations_of(projects.layers()[row])
        ->data()
        ->table->times(core::StationIndex{0})
        .front();
  }
  /// Answers all that an ASCII water level asks.
  void answer_ascii() {
    run.chooseStationFile(fixture_url(stations));
    run.chooseDatum(1);
    run.setStartDate(QStringLiteral("Sep 5, 2004"));
    run.setStartTime(QStringLiteral("06:00"));
    look();
  }
};

constexpr core::Time sep5 =
    std::chrono::sys_days{std::chrono::year{2004} / 9 / 5};

/// A netCDF output in `dir`, as `spec` has it.
QUrl netcdf(const mov::test::ScratchDir& dir, const char* name,
            const AdcircNc& spec) {
  mov::test::ncgen::make_adcirc_nc(dir / name, spec);
  return url_of(dir / name);
}
AdcircNc wind() {
  AdcircNc spec;
  spec.variables = {"windx", "windy"};
  return spec;
}
/// `spec` with its stations at `x` and `y`.
AdcircNc at(AdcircNc spec, std::vector<double> x, std::vector<double> y) {
  spec.stations = x.size();
  spec.x = std::move(x);
  spec.y = std::move(y);
  return spec;
}
/// `spec` at stations in m of UTM zone 15N; water levels without one.
AdcircNc projected(AdcircNc spec = {}) {
  return at(std::move(spec), {788502.0, 788602.0, 788702.0},
            {3320332.0, 3320432.0, 3320532.0});
}
/// Runs on the queue until `go`; `started` says that it does.
struct Hold {
  std::shared_ptr<std::atomic<bool>> started =
      std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> go =
      std::make_shared<std::atomic<bool>>(false);

  [[nodiscard]] auto reader() const {
    return [started = started, go = go](
               const io::ReadContext& ctx) -> std::expected<bool, io::Error> {
      *started = true;
      while (not *go and not ctx.stop.stop_requested()) {
        std::this_thread::yield();
      }
      return true;
    };
  }
  void wait_until_started() const {
    REQUIRE(mov::test::drive_until([this] { return started->load(); }, 30s));
  }
};

}  // namespace

TEST_CASE("an ASCII output is asked for all that it does not say",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  CHECK(rig.add.dialogOpen());
  REQUIRE(rig.run.active());
  CHECK(rig.add.selected()->facts() ==
        QStringLiteral("3 stations · 144 times, 10 min apart"));
  CHECK(rig.run.ascii());
  CHECK(rig.run.kindNames() == QStringList{QStringLiteral("Water level"),
                                           QStringLiteral("Air pressure"),
                                           QStringLiteral("Ice"),
                                           QStringLiteral("Level correction")});
  CHECK(rig.run.kindIndex() == 0);
  CHECK(rig.run.crs() == QStringLiteral("4326"));
  CHECK(rig.run.datumIndex() == -1);
  CHECK(rig.run.datumNames().front() == QStringLiteral("Not stated"));
  CHECK(rig.run.asksStart());
  CHECK(rig.run.statedStart().isEmpty());
  // In degrees ADCIRC allows no other.
  CHECK(rig.run.unitsNames() ==
        QStringList{QStringLiteral("Metric"), QStringLiteral("English")});
  CHECK(rig.run.unitsIndex() == 0);
  CHECK_FALSE(rig.run.offersExchange());
  CHECK_FALSE(rig.run.offersShare());
  CHECK_FALSE(rig.add.selected()->complete());

  rig.answer_ascii();
  CHECK(rig.run.stationFile() == QStringLiteral("stations.csv"));
  CHECK(rig.run.stationFileHint() ==
        QStringLiteral("3 stations, as many as the file has"));
  CHECK(rig.run.crsHint().startsWith(
      QStringLiteral("WGS 84. The first station is at ")));
  CHECK(rig.run.startHint() ==
        QStringLiteral("The data then cover Sep 5, 2004 06:10 to Sep 6, 2004 "
                       "06:00."));
  CHECK(rig.add.selected()->complete());

  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  const StationLayer& layer = *stations_of(rig.projects.layers()[0]);
  CHECK(layer.set().role == mov::view::LayerRole::model);
  CHECK(rig.stated(0) ==
        core::ColumnStatement{.datum = core::VerticalDatum::navd88});
  CHECK(rig.unit(0) == core::Unit{core::LengthUnit::meter});
  CHECK(rig.first_time(0) == sep5 + 6h + 10min);
}

TEST_CASE("the kind of an ASCII output decides what else is asked",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  CHECK(rig.run.asksDatum());
  rig.run.chooseKind(1);  // an air pressure
  CHECK(rig.run.kindIndex() == 1);
  CHECK_FALSE(rig.run.asksDatum());
  rig.run.chooseKind(3);  // a level correction: a height above no datum
  CHECK_FALSE(rig.run.asksDatum());
  rig.run.chooseKind(4);
  rig.run.chooseKind(-1);
  CHECK(rig.run.kindIndex() == 3);
}

TEST_CASE("the units of a run on a grid are asked, and shared",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  // Three stations of UTM zone 15N, for an output that has as many.
  mov::test::write_bytes(dir / "grid.txt",
                         "3\n 788502 3320332\n 788602 3320432\n"
                         " 788702 3320532\n");
  Rig rig;
  rig.drop({fixture_url(fort61), fixture_url(fort62)});
  rig.add.selected()->choose(0);
  rig.run.chooseStationFile(url_of(dir / "grid.txt"));
  rig.run.setCrs(QStringLiteral("26915"));
  rig.run.chooseDatum(0);
  CHECK(rig.run.datumIndex() == 0);
  rig.run.setStartDate(QStringLiteral("Sep 5, 2004"));
  rig.look();
  // It can be in feet, and only the user knows.
  CHECK(rig.run.unitsIndex() == -1);
  CHECK_FALSE(rig.add.selected()->complete());
  rig.run.chooseUnits(2);
  CHECK(rig.run.unitsIndex() == -1);
  rig.run.chooseUnits(1);
  CHECK(rig.run.unitsIndex() == 1);
  CHECK(rig.add.selected()->complete());
  CHECK(rig.run.shareText() ==
        QStringLiteral("Use the grid, units and start for fort.62 too"));
  CHECK(rig.run.shareValues() ==
        QStringLiteral("EPSG 26915 · English units · Sep 5, 2004 00:00 UTC"));
  rig.add.add(0);
  rig.add.selected()->choose(1);
  CHECK(rig.run.unitsIndex() == 1);
  rig.run.chooseStationFile(url_of(dir / "grid.txt"));
  rig.look();
  rig.add.add(1);
  rig.drive();
  REQUIRE(rig.projects.count() == 2);
  CHECK(rig.unit(0) == core::Unit{core::LengthUnit::foot});
  CHECK(rig.unit(1) == core::Unit{core::SpeedUnit::foot_per_second});
  CHECK(rig.stated(0) == core::ColumnStatement{});
}

TEST_CASE("the start of a run is a day of the calendar, in UTC",
          "[app][add_data][run]") {
  using std::chrono::sys_days;
  using std::chrono::year;
  const auto number = [](sys_days day) {
    return static_cast<int>(day.time_since_epoch().count());
  };
  Rig rig;
  rig.drop({fixture_url(fort61)});
  // No day while nothing is entered.
  CHECK_FALSE(rig.run.startDay().isValid());
  for (const char* const text :
       {"Sep 5, 2004", "2004-09-05", "september 5 2004"}) {
    INFO(text);
    rig.run.setStartDate(QString::fromLatin1(text));
    CHECK(rig.run.startDay() == QVariant{number(year{2004} / 9 / 5)});
  }
  for (const char* const text : {"soon", "Feb 30, 2004", "Sep 5, 04"}) {
    INFO(text);
    rig.run.setStartDate(QString::fromLatin1(text));
    CHECK_FALSE(rig.run.startDay().isValid());
  }
  // The text of a day is one that the field takes; days before 1970 are
  // negative.
  CHECK(RunOptions::dayText(number(year{2004} / 9 / 5)) ==
        QStringLiteral("Sep 5, 2004"));
  for (const sys_days day :
       {sys_days{year{1969} / 12 / 31}, sys_days{year{1970} / 1 / 1},
        sys_days{year{2004} / 2 / 29}, sys_days{year{2100} / 12 / 31}}) {
    INFO(number(day));
    rig.run.setStartDate(RunOptions::dayText(number(day)));
    CHECK(rig.run.startDay() == QVariant{number(day)});
    CHECK(rig.run.startProblem().isEmpty());
  }
  // Today is the clock's, until its midnight.
  CHECK(rig.run.today() == number(year{2026} / 12 / 15));
  rig.time.advance(24h - 1ms);
  CHECK(rig.run.today() == number(year{2026} / 12 / 15));
  rig.time.advance(1ms);
  CHECK(rig.run.today() == number(year{2026} / 12 / 16));
}

TEST_CASE("a station file of another output is marked",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  SECTION("with another number of stations") {
    rig.run.chooseStationFile(fixture_url("io/adcirc/stations_bom_blank.csv"));
    rig.look();
    CHECK(rig.run.stationFileProblem() ==
          QStringLiteral("It has 2 stations, and the output has 3."));
  }
  SECTION("that is none") {
    rig.run.chooseStationFile(fixture_url("io/imeds/msl_small.imeds"));
    rig.look();
    CHECK_FALSE(rig.run.stationFileProblem().isEmpty());
    CHECK(rig.run.crsProblem().isEmpty());
  }
  SECTION("and one on the network is not taken") {
    rig.run.chooseStationFile(QUrl{QStringLiteral("https://example.org/s")});
    CHECK(rig.run.stationFile().isEmpty());
  }
  CHECK_FALSE(rig.add.selected()->complete());
}

TEST_CASE("a coordinate system that is not the stations' is marked",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  SECTION("a grid, of degrees") {
    rig.run.setCrs(QStringLiteral("26916"));
    CHECK_FALSE(rig.add.selected()->complete());
    rig.look();
    CHECK(rig.run.crsProblem().startsWith(
        QStringLiteral("NAD83 / UTM zone 16N (26916) is a grid, and")));
  }
  SECTION("no coordinate system") {
    rig.run.setCrs(QStringLiteral("99999"));
    rig.look();
    CHECK(rig.run.crsProblem().contains(QStringLiteral("99999")));
  }
  SECTION("no number") {
    rig.run.setCrs(QStringLiteral("UTM"));
    CHECK_FALSE(rig.run.crsProblem().isEmpty());
  }
  CHECK(rig.add.files()
            ->data(rig.add.files()->index(0),
                   mov::app::AddFileListModel::StatusTextRole)
            .toString() == QStringLiteral("Check the options"));
  CHECK(rig.add.readyCount() == 0);
  // Mended, it can be added.
  rig.run.setCrs(QStringLiteral("4326"));
  rig.look();
  CHECK(rig.run.crsProblem().isEmpty());
  CHECK(rig.add.selected()->complete());
}

TEST_CASE("stations in m are not taken for degrees", "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", projected())});
  // Looked at before the user is asked: nothing is waited for.
  CHECK(rig.run.crsProblem().contains(
      QStringLiteral("788,502 east, 3,320,332 north")));
  rig.run.setCrs(QStringLiteral("26915"));
  rig.look();
  CHECK(rig.run.crsHint().startsWith(
      QStringLiteral("NAD83 / UTM zone 15N. The first station is at 29.9")));
  rig.run.chooseDatum(0);
  rig.add.add(0);
  rig.drive();
  CHECK(rig.projects.count() == 1);
  // The next file of the run starts with it, and so with its stations.
  rig.drop({netcdf(dir, "other-run.61.nc", projected())});
  CHECK(rig.run.crs() == QStringLiteral("26915"));
  CHECK(rig.run.datumIndex() == 0);
  CHECK(rig.add.selected()->complete());
  // One of longitudes and latitudes does not.
  rig.drop({netcdf(dir, "other.61.nc", AdcircNc{})});
  rig.add.selected()->choose(static_cast<int>(rig.files().size()) - 1);
  CHECK(rig.run.crsProblem().isEmpty());
}

TEST_CASE("a netCDF output that says all of itself is added silently",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.72.nc", wind())});
  REQUIRE(
      mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(stations_of(rig.projects.layers()[0])->set().role ==
        mov::view::LayerRole::model);
  CHECK(rig.first_time(0) ==
        core::Time{std::chrono::sys_days{std::chrono::year{2010} / 1 / 1}} +
            10min);
}

TEST_CASE("what a netCDF output states is shown, not asked",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
  REQUIRE(rig.run.active());
  CHECK_FALSE(rig.run.ascii());
  CHECK(rig.run.kindNames().isEmpty());
  CHECK(rig.run.unitsIndex() == -1);
  CHECK_FALSE(rig.run.asksStart());
  CHECK(rig.run.statedStart() ==
        QStringLiteral("Jan 1, 2010 00:00 UTC, as the file says"));
  CHECK_FALSE(rig.run.startHint().isEmpty());
  // Only the datum is missing.
  rig.run.chooseDatum(1);
  CHECK(rig.add.selected()->complete());
  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  CHECK(rig.stated(0) ==
        core::ColumnStatement{.datum = core::VerticalDatum::navd88});
  CHECK(rig.files()[0].warnings == 0);
}

TEST_CASE("longitude and latitude can be exchanged where both fit",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.72.nc",
                   at(wind(), {36.0, 36.1, 36.2}, {-75.0, -75.1, -75.2}))});
  // The file does not tell, so the user is asked to look.
  REQUIRE(rig.run.active());
  CHECK_FALSE(rig.run.placeWarning().isEmpty());
  CHECK(rig.run.offersExchange());
  CHECK_FALSE(rig.run.exchanged());
  CHECK(rig.run.crsHint().contains(QStringLiteral("75.000° S, 36.000° E")));
  CHECK(rig.add.selected()->complete());
  rig.run.setExchanged(true);
  CHECK(rig.run.exchanged());
  rig.look();
  CHECK(rig.run.crsHint().contains(QStringLiteral("36.000° N, 75.000° W")));
  CHECK(rig.run.placeWarning().isEmpty());
  // It can be taken back.
  CHECK(rig.run.offersExchange());
  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  CHECK(stations_of(rig.projects.layers()[0])
            ->data()
            ->table->station(core::StationIndex{0})
            .location.lat() == 36.0);
  CHECK(rig.files()[0].warnings == 0);
}

TEST_CASE("the files of a run take one another's answers",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  AdcircNc undated = wind();
  undated.time_units = "seconds since Met";
  Rig rig;
  rig.drop({fixture_url(fort61), netcdf(dir, "fort.72.nc", undated),
            fixture_url(fort62)});
  REQUIRE(rig.add.askingCount() == 3);
  // The pane is with the one that was looked into first, whichever that was.
  rig.add.selected()->choose(0);
  REQUIRE(rig.run.offersShare());
  CHECK(rig.run.share());
  CHECK(rig.run.shareText() ==
        QStringLiteral(
            "Use the grid, units and start for the 2 other ADCIRC files too"));
  rig.answer_ascii();
  // The grid is as it was preset: nobody has said it.
  CHECK(rig.run.shareValues() == QStringLiteral("Sep 5, 2004 06:00 UTC"));
  // The other's own pane shows them, and it can be added.
  rig.add.selected()->choose(1);
  CHECK(rig.run.startDate() == QStringLiteral("Sep 5, 2004"));
  CHECK(rig.add.selected()->complete());
  // It is asked for no datum, so it has none to give.
  CHECK(rig.run.shareText() ==
        QStringLiteral(
            "Use the grid and start for the 2 other ADCIRC files too"));
  CHECK(rig.run.shareValues() == QStringLiteral("Sep 5, 2004 06:00 UTC"));
  // The station file is each one's own.
  rig.add.selected()->choose(2);
  CHECK(rig.run.stationFile().isEmpty());
  CHECK_FALSE(rig.add.selected()->complete());
  CHECK(rig.add.readyCount() == 2);

  // Each for itself.
  rig.run.setShare(false);
  rig.run.setStartTime(QStringLiteral("12:00"));
  rig.add.selected()->choose(1);
  CHECK(rig.run.startTime() == QStringLiteral("06:00"));
  // Shared again, what the pane shows is what the others take.
  rig.run.setShare(true);
  rig.add.selected()->choose(2);
  CHECK(rig.run.startTime() == QStringLiteral("06:00"));

  rig.add.addAll();
  rig.drive();
  CHECK(rig.projects.count() == 2);
  CHECK(rig.add.askingCount() == 1);
  CHECK(rig.first_time(1) == sep5 + 6h + 10min);
}

TEST_CASE("a file that comes later takes the answers of its run",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  rig.drop({fixture_url(fort62)});
  rig.add.selected()->choose(1);
  CHECK(rig.run.startDate() == QStringLiteral("Sep 5, 2004"));
  // The next batch is another run: its start is not carried.
  rig.add.closeDialog();
  rig.drop({fixture_url(fort61)});
  CHECK(rig.run.startDate().isEmpty());
  CHECK(rig.run.datumIndex() == -1);  // none was added with it
  CHECK(rig.run.share());
}

TEST_CASE("a station file that changed is looked at again",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  std::filesystem::copy_file(mov::test::fixture(stations), dir / "s.csv");
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  rig.run.chooseStationFile(url_of(dir / "s.csv"));
  rig.look();
  REQUIRE(rig.add.selected()->complete());
  // The file is changed after it was looked at.
  std::filesystem::copy_file(
      mov::test::fixture("io/adcirc/stations_bom_blank.csv"), dir / "s.csv",
      std::filesystem::copy_options::overwrite_existing);
  rig.add.add(0);
  rig.drive();
  CHECK(rig.files()[0].status == AddStatus::needs_options);
  rig.look();
  CHECK_FALSE(rig.run.stationFileProblem().isEmpty());
  CHECK(rig.run.startDate() == QStringLiteral("Sep 5, 2004"));
  CHECK_FALSE(rig.add.selected()->complete());
  rig.run.chooseStationFile(fixture_url(stations));
  rig.look();
  CHECK(rig.add.selected()->complete());
}

TEST_CASE("what the reader refuses of an answer comes back to it",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  std::filesystem::copy_file(mov::test::fixture(stations), dir / "s.csv");
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  rig.run.setCrs(QStringLiteral("26915"));
  rig.run.chooseUnits(0);
  mov::test::write_bytes(dir / "s.csv",
                         "3\n 788502 3320332\n 788602 3320432\n"
                         " 788702 3320532\n");
  rig.run.chooseStationFile(url_of(dir / "s.csv"));
  rig.look();
  REQUIRE(rig.add.selected()->complete());
  // One of its stations then has no place on the grid.
  mov::test::write_bytes(dir / "s.csv",
                         "3\n 788502 3320332\n 788602 3320432\n"
                         " 1e30 1e30\n");
  rig.add.add(0);
  rig.drive();
  CHECK(rig.files()[0].status == AddStatus::needs_options);
  CHECK_FALSE(rig.run.crsProblem().isEmpty());
  CHECK_FALSE(rig.add.selected()->complete());
  // Another answer than that one leaves it.
  rig.run.chooseDatum(0);
  CHECK_FALSE(rig.run.crsProblem().isEmpty());
  rig.run.chooseStationFile(url_of(dir / "s.csv"));
  CHECK(rig.run.crsProblem().isEmpty());
}

TEST_CASE("only the last of quick answers is looked at",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
  rig.run.setCrs(QStringLiteral("2"));
  rig.time.advance(PlaceLooks::delay / 2);
  rig.run.setCrs(QStringLiteral("269"));
  rig.time.advance(PlaceLooks::delay / 2);
  // Nobody said anything of what is still typed.
  CHECK(rig.run.crsHint() == looking);
  CHECK(rig.run.crsProblem().isEmpty());
  CHECK_FALSE(rig.add.selected()->complete());
  rig.run.setCrs(QStringLiteral("4269"));
  rig.look();
  CHECK(rig.run.crsHint().startsWith(QStringLiteral("NAD83.")));
}

TEST_CASE("a file can go while its stations are looked for",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  // Written while no read runs: netCDF is for one thread at a time.
  const auto next = netcdf(dir, "fort.72.nc", wind());
  const auto held = std::make_shared<std::atomic<bool>>(true);
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
  static_cast<void>(rig.queue.read(
      [held](const io::ReadContext& ctx) -> std::expected<bool, io::Error> {
        while (*held and not ctx.stop.stop_requested()) {
          std::this_thread::yield();
        }
        return true;
      }));
  rig.run.setCrs(QStringLiteral("4269"));
  rig.time.advance(PlaceLooks::delay);
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  *held = false;
  // The queue goes on to what comes next.
  rig.drop({next});
  CHECK(mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
}

// ---- The looks for the stations ----

TEST_CASE("a look that nobody asks for any more ends no read",
          "[app][add_data][run][looks]") {
  mov::test::GlobalPool pool{2};
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  REQUIRE(rig.add.selected()->complete());
  pool.hold(2);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 2; }, 30s));
  // Another grid, looked at behind what the pool does, then the first one
  // again, whose stations are known.
  rig.run.setCrs(QStringLiteral("26915"));
  rig.time.advance(PlaceLooks::delay);
  rig.run.setCrs(QStringLiteral("4326"));
  REQUIRE(rig.add.selected()->complete());
  rig.add.add(0);
  rig.add.closeDialog();
  pool.release();
  REQUIRE(
      mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
  CHECK_FALSE(rig.add.dialogOpen());
}

TEST_CASE("an answer changed and changed back stays answered",
          "[app][add_data][run][looks]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop(
      {netcdf(dir, "fort.61.nc", AdcircNc{}), netcdf(dir, "fort.62.nc", [] {
         AdcircNc currents;
         currents.variables = {"u-vel", "v-vel"};
         currents.time_units = "seconds since Met";
         return currents;
       }())});
  rig.add.selected()->choose(1);
  rig.run.setStartDate(QStringLiteral("Sep 5, 2004"));
  rig.add.selected()->choose(0);
  rig.run.chooseDatum(1);
  rig.run.setCrs(QStringLiteral("4269"));
  rig.look();
  rig.settle();
  REQUIRE(rig.add.readyCount() == 2);
  // Within the delay of a look.
  rig.run.setCrs(QStringLiteral("426"));
  rig.time.advance(PlaceLooks::delay / 2);
  rig.run.setCrs(QStringLiteral("4269"));
  rig.time.advance(PlaceLooks::delay);
  rig.settle();
  CHECK(rig.add.selected()->complete());
  // So does the one that has it from the first.
  CHECK(rig.add.readyCount() == 2);
}

TEST_CASE("a look and an inspection go ahead of the reads that wait",
          "[app][add_data][run][looks]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  const Hold first;
  const Hold second;
  SECTION("a look") {
    rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
    static_cast<void>(rig.queue.read(first.reader()));
    static_cast<void>(rig.queue.read(second.reader()));
    first.wait_until_started();
    rig.run.setCrs(QStringLiteral("4269"));
    rig.time.advance(PlaceLooks::delay);
    *first.go = true;
    CHECK(mov::test::drive_until(
        [&] { return rig.run.crsHint().startsWith(QStringLiteral("NAD83.")); },
        5s));
  }
  SECTION("an inspection") {
    const Hold before;
    static_cast<void>(rig.queue.read(before.reader()));
    static_cast<void>(rig.queue.read(first.reader()));
    static_cast<void>(rig.queue.read(second.reader()));
    before.wait_until_started();
    rig.add.addFiles({netcdf(dir, "fort.61.nc", AdcircNc{})});
    *before.go = true;
    first.wait_until_started();
    REQUIRE(mov::test::drive_until(
        [&] { return rig.files()[0].kind.has_value(); }, 30s));
    *first.go = true;
    CHECK(mov::test::drive_until([&] { return rig.run.active(); }, 5s));
  }
  *second.go = true;
}

TEST_CASE("the pane says that the stations are looked at, and when that hangs",
          "[app][add_data][run][looks]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{}), fixture_url(fort62)});
  rig.add.selected()->choose(0);
  const Hold hold;
  static_cast<void>(rig.queue.read(hold.reader()));
  hold.wait_until_started();
  rig.run.setCrs(QStringLiteral("4269"));
  CHECK(rig.run.crsHint() == looking);
  rig.time.advance(PlaceLooks::delay);
  // Behind something else on the queue, it does not hang itself.
  rig.time.advance(PlaceLooks::not_responding);
  CHECK(rig.run.crsHint() == looking);
  // As it starts to run, so much time goes by.
  QStringList hints;
  QObject::connect(rig.add.files(), &QAbstractItemModel::dataChanged, &rig.run,
                   [&] {
                     if (rig.files()[0].look == mov::app::LookState::running) {
                       rig.time.advance(PlaceLooks::not_responding);
                       hints << rig.run.crsHint();
                     }
                   });
  *hold.go = true;
  REQUIRE(mov::test::drive_until(
      [&] { return rig.run.crsHint().startsWith(QStringLiteral("NAD83.")); },
      30s));
  CHECK(hints == QStringList{QStringLiteral(
                     "The file with the stations isn't responding.")});
}

TEST_CASE("a station file that was mended can be chosen again",
          "[app][add_data][run][looks]") {
  const mov::test::ScratchDir dir;
  std::filesystem::copy_file(
      mov::test::fixture("io/adcirc/stations_bom_blank.csv"), dir / "s.csv");
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.run.chooseStationFile(url_of(dir / "s.csv"));
  rig.look();
  REQUIRE_FALSE(rig.run.stationFileProblem().isEmpty());
  std::filesystem::copy_file(mov::test::fixture(stations), dir / "s.csv",
                             std::filesystem::copy_options::overwrite_existing);
  rig.run.chooseStationFile(url_of(dir / "s.csv"));
  rig.time.advance(PlaceLooks::delay);
  rig.settle();
  CHECK(rig.run.stationFileProblem().isEmpty());
  CHECK(rig.run.stationFileHint() ==
        QStringLiteral("3 stations, as many as the file has"));
}

// ---- What may go without being seen ----

TEST_CASE("a grid of another run is not applied unseen",
          "[app][add_data][run][unseen]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", projected())});
  rig.run.setCrs(QStringLiteral("26915"));
  rig.look();
  rig.run.chooseDatum(0);
  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  rig.add.closeDialog();
  // Of UTM zone 16N for all that anybody knows, and it has its date.
  rig.drop({netcdf(dir, "fort.72.nc", projected(wind()))});
  rig.settle();
  CHECK(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 1);
  REQUIRE(rig.run.active());
  CHECK(rig.run.crs() == QStringLiteral("26915"));
  CHECK(rig.add.selected()->complete());
}

TEST_CASE("Add all leaves a file whose stations are in doubt to the user",
          "[app][add_data][run][unseen]") {
  const mov::test::ScratchDir dir;
  AdcircNc currents;
  currents.variables = {"u-vel", "v-vel"};
  const std::vector<double> x{36.0, 36.1, 36.2};
  const std::vector<double> y{-75.0, -75.1, -75.2};
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", at({}, x, y)),
            netcdf(dir, "fort.62.nc", at(currents, x, y))});
  rig.add.selected()->choose(0);
  rig.run.chooseDatum(1);
  rig.settle();
  REQUIRE(rig.add.readyCount() == 2);
  rig.add.addAll();
  rig.drive();
  rig.settle();
  CHECK(rig.projects.count() == 1);
  CHECK(rig.files()[1].status == AddStatus::needs_options);
  CHECK(rig.status_text(1) == QStringLiteral("Check the options"));
  CHECK(rig.add.selected()->row() == 1);
  // It was read as the file has it, and says so.
  CHECK(rig.files()[0].warnings == 1);
  // Seen now, it goes.
  rig.add.addAll();
  rig.drive();
  CHECK(rig.projects.count() == 2);
}

TEST_CASE("Add all leaves marks in a unit that nobody saw to the user",
          "[app][add_data][options][unseen]") {
  Rig rig;
  rig.drop({fixture_url("io/hwm/hwm_header.csv"),
            fixture_url("io/hwm/hwm_dry_marks.csv")});
  REQUIRE(rig.add.askingCount() == 2);
  rig.add.selected()->choose(0);
  rig.add.addAll();
  rig.drive();
  CHECK(rig.projects.count() == 1);
  CHECK(rig.status_text(1) == QStringLiteral("Check the options"));
  CHECK(rig.add.selected()->row() == 1);
  rig.add.add(1);
  rig.drive();
  CHECK(rig.projects.count() == 2);
}

TEST_CASE("sharing takes no answer away", "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  AdcircNc undated = wind();
  undated.time_units = "seconds since Met";
  Rig rig;
  rig.drop({fixture_url(fort61), netcdf(dir, "fort.72.nc", undated)});
  rig.add.selected()->choose(0);
  rig.run.setShare(false);
  rig.run.chooseDatum(1);
  rig.run.setStartDate(QStringLiteral("Sep 5, 2004"));
  // The wind is asked for no datum, and has no start yet.
  rig.add.selected()->choose(1);
  rig.run.setShare(true);
  rig.add.selected()->choose(0);
  CHECK(rig.run.datumIndex() == 1);
  CHECK(rig.run.startDate() == QStringLiteral("Sep 5, 2004"));
}

TEST_CASE("a file whose count of stations changed is looked into again",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
  rig.run.chooseDatum(1);
  static_cast<void>(
      netcdf(dir, "fort.61.nc",
             at({}, {-88.0, -88.1, -88.2, -88.3}, {30.0, 30.1, 30.2, 30.3})));
  rig.add.add(0);
  rig.drive();
  CHECK(rig.files()[0].status == AddStatus::needs_options);
  CHECK(rig.add.selected()->facts().startsWith(QStringLiteral("4 stations")));
  CHECK(rig.run.datumIndex() == 1);
  CHECK(rig.add.selected()->complete());
  rig.add.add(0);
  rig.drive();
  CHECK(rig.projects.count() == 1);
}

TEST_CASE("closing says how many files were not added",
          "[app][add_data][options]") {
  Rig rig;
  rig.drop({fixture_url(fort61), fixture_url(fort62)});
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  REQUIRE(rig.toasts.rowCount({}) == 1);
  const auto title = [&] {
    return rig.toasts
        .data(rig.toasts.index(0), mov::app::NotificationListModel::TitleRole)
        .toString();
  };
  CHECK(title() == QStringLiteral("2 files were not added"));
}

TEST_CASE("a cancelled read keeps its place on the pool until it ends",
          "[app][add_data]") {
  mov::test::GlobalPool pool{2};
  REQUIRE(AddData::text_read_limit() == 2);
  const mov::test::ScratchDir dir;
  const auto copy = [&](const char* name) {
    std::filesystem::copy_file(mov::test::fixture("io/imeds/msl_small.imeds"),
                               dir / name);
    return url_of(dir / name);
  };
  Rig rig;
  pool.hold(2);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 2; }, 30s));
  rig.add.addFiles({copy("a.imeds"), copy("b.imeds"), copy("c.imeds")});
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.files()[1].status == AddStatus::reading and
               rig.files()[2].kind.has_value() and
               rig.files()[2].status == AddStatus::queued;
      },
      30s));
  rig.add.cancel(0);
  // Its task is on the pool still, so the third waits on.
  CHECK(rig.files()[2].status == AddStatus::queued);
  pool.release();
  REQUIRE(
      mov::test::drive_until([&] { return rig.projects.count() == 2; }, 30s));
}

TEST_CASE("a list with the latitude first is taken so, and can be turned",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  mov::test::write_bytes(dir / "gulf.txt", "3\n 29 -91\n 28 -92\n 27 -93\n");
  mov::test::write_bytes(dir / "east.txt", "3\n 36 -76\n 37 -75\n 38 -74\n");
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  rig.run.chooseStationFile(url_of(dir / "gulf.txt"));
  rig.look();
  CHECK(rig.run.crsHint().contains(QStringLiteral("29.000° N, 91.000° W")));
  CHECK_FALSE(rig.run.offersExchange());
  CHECK(rig.run.placeWarning().isEmpty());
  // These could be either; as written they are in Antarctica.
  rig.run.chooseStationFile(url_of(dir / "east.txt"));
  rig.look();
  CHECK_FALSE(rig.run.placeWarning().isEmpty());
  REQUIRE(rig.run.offersExchange());
  CHECK_FALSE(rig.run.exchanged());
  rig.run.setExchanged(true);
  // The box stays while it is looked at.
  CHECK(rig.run.offersExchange());
  rig.look();
  CHECK(rig.run.placeWarning().isEmpty());
  CHECK(rig.run.crsHint().contains(QStringLiteral("36.000° N, 76.000° W")));
  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  CHECK(stations_of(rig.projects.layers()[0])
            ->data()
            ->table->station(core::StationIndex{0})
            .location.lat() == 36.0);
}

TEST_CASE("stations outside the area of their system are in doubt",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.72.nc", projected(wind()))});
  // Florida North, in US feet: far off in Illinois.
  rig.run.setCrs(QStringLiteral("2238"));
  rig.look();
  CHECK(rig.run.crsProblem().isEmpty());
  CHECK(rig.run.placeWarning().startsWith(
      QStringLiteral("Its stations are outside the area that ")));
  CHECK(rig.add.selected()->complete());
  rig.run.setCrs(QStringLiteral("26915"));
  rig.look();
  CHECK(rig.run.placeWarning().isEmpty());
}

TEST_CASE("a file that came with its answers is read with them",
          "[app][add_data][run][seed]") {
  const auto seed = [] {
    return mov::view::RunSeed{
        .answers =
            {.crs = {.value = "4326"},
             .datum =
                 mov::view::Answer{
                     .value = mov::view::DatumAnswer{core::VerticalDatum::msl}},
             .units = mov::view::Answer{.value = io::AdcircUnits::metric},
             .start = {.value = {.date = "Sep 5, 2004", .time = "06:00"}}},
        .station_file = mov::test::fixture(stations)};
  };
  const auto path = [](std::string_view relative) {
    return QString::fromStdU16String(mov::test::fixture(relative).u16string());
  };
  Rig rig;
  SECTION("silently when they are all there") {
    rig.add.add_files({{.path = path(fort61), .seed = seed()}});
    REQUIRE(
        mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
    CHECK_FALSE(rig.add.dialogOpen());
    CHECK(rig.stated(0).datum == core::VerticalDatum::msl);
    CHECK(rig.first_time(0) == sep5 + 6h + 10min);
  }
  SECTION("and shares what it did not know, but nothing that it knew") {
    mov::view::RunSeed undated = seed();
    undated.answers.start = {};
    rig.add.add_files(
        {{.path = path(fort61), .seed = undated}, {.path = path(fort62)}});
    rig.drive();
    REQUIRE(rig.add.askingCount() == 2);
    rig.add.selected()->choose(1);
    CHECK(rig.run.offersShare());
    CHECK(rig.run.stationFile().isEmpty());
    rig.run.setStartDate(QStringLiteral("Sep 6, 2004"));
    rig.add.selected()->choose(0);
    CHECK(rig.run.startDate() == QStringLiteral("Sep 6, 2004"));
    CHECK(rig.add.selected()->complete());
    rig.run.setStartDate(QStringLiteral("Sep 7, 2004"));
    rig.add.selected()->choose(1);
    CHECK(rig.run.startDate() == QStringLiteral("Sep 7, 2004"));
    CHECK_FALSE(rig.add.selected()->complete());
  }
}
