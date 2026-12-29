// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Outputs of ADCIRC through Add data (docs/phase6-design.md §2.1): what is
// found before the user is asked, what each answer comes to, the answers of one
// file for the others of its run, and the layer that is made of them. Real
// files: tests/fixtures/io/adcirc, and netCDF files of mov_nc_fixtures.

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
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

#include "model_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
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
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AddData;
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
  AddData add{queue, projects, toasts, time, display};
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
    time.advance(AddData::look_delay);
    REQUIRE(mov::test::drive_until(
        [this] {
          return not run.crsHint().isEmpty() or
                 not run.crsProblem().isEmpty() or
                 not run.stationFileProblem().isEmpty();
        },
        30s));
  }
  [[nodiscard]] const std::vector<mov::app::AddFile>& files() {
    return add.files()->files();
  }
  /// The settings of the first column of layer `row`.
  [[nodiscard]] core::ColumnStatement stated(std::size_t row) const {
    return stations_of(projects.layers()[row])
        ->set()
        .series.column(core::ColumnIndex{0})
        .stated;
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
  spec.x = std::move(x);
  spec.y = std::move(y);
  return spec;
}
/// Water levels at stations in m of UTM zone 15N.
AdcircNc projected() {
  return at({}, {788502.0, 788602.0, 788702.0},
            {3320332.0, 3320432.0, 3320532.0});
}

}  // namespace

TEST_CASE("an ASCII output is asked for all that it does not say",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  CHECK(rig.add.dialogOpen());
  REQUIRE(rig.run.active());
  CHECK(rig.run.facts() ==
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
  CHECK(rig.run.unitNames() ==
        QStringList{QStringLiteral("m"), QStringLiteral("ft")});
  CHECK(rig.run.unitIndex() == 0);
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
        core::ColumnStatement{.unit = core::Unit{core::LengthUnit::meter},
                              .datum = core::VerticalDatum::navd88});
  CHECK(rig.first_time(0) == sep5 + 6h + 10min);
}

TEST_CASE("the kind of an ASCII output decides what else is asked",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  CHECK(rig.run.asksDatum());
  CHECK(rig.run.asksUnit());
  rig.run.chooseKind(1);  // an air pressure
  CHECK(rig.run.kindIndex() == 1);
  CHECK_FALSE(rig.run.asksDatum());
  CHECK_FALSE(rig.run.asksUnit());
  rig.run.chooseKind(3);  // a level correction: a height above no datum
  CHECK_FALSE(rig.run.asksDatum());
  CHECK(rig.run.asksUnit());
  rig.run.chooseKind(4);
  rig.run.chooseKind(-1);
  CHECK(rig.run.kindIndex() == 3);
}

TEST_CASE("the heights of a run in feet are stated to be",
          "[app][add_data][run]") {
  Rig rig;
  rig.drop({fixture_url(fort61)});
  rig.answer_ascii();
  rig.run.chooseUnit(1);
  rig.run.chooseUnit(2);
  CHECK(rig.run.unitIndex() == 1);
  rig.run.chooseDatum(0);
  CHECK(rig.run.datumIndex() == 0);
  rig.add.add(0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  CHECK(rig.stated(0) ==
        core::ColumnStatement{.unit = core::Unit{core::LengthUnit::foot}});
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
  CHECK_FALSE(rig.run.asksUnit());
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
            "Use the grid and start for the 2 other ADCIRC files too"));
  rig.answer_ascii();
  CHECK(rig.run.shareValues() ==
        QStringLiteral("EPSG 4326 · Sep 5, 2004 06:00 UTC"));
  // The other's own pane shows them, and it can be added.
  rig.add.selected()->choose(1);
  CHECK(rig.run.startDate() == QStringLiteral("Sep 5, 2004"));
  CHECK(rig.add.selected()->complete());
  CHECK(rig.run.shareText() ==
        QStringLiteral(
            "Use the grid, datum and start for the 2 other ADCIRC files too"));
  CHECK(rig.run.shareValues() ==
        QStringLiteral("EPSG 4326 · NAVD88 · Sep 5, 2004 06:00 UTC"));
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
  CHECK(rig.run.share());
}

TEST_CASE("what the reader refuses of an answer comes back to it",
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
  CHECK_FALSE(rig.run.stationFileProblem().isEmpty());
  CHECK_FALSE(rig.add.selected()->complete());
  // Another answer is looked at anew.
  rig.run.chooseStationFile(fixture_url(stations));
  rig.look();
  CHECK(rig.add.selected()->complete());
}

TEST_CASE("only the last of quick answers is looked at",
          "[app][add_data][run]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.drop({netcdf(dir, "fort.61.nc", AdcircNc{})});
  rig.run.setCrs(QStringLiteral("2"));
  rig.time.advance(AddData::look_delay / 2);
  rig.run.setCrs(QStringLiteral("269"));
  rig.time.advance(AddData::look_delay / 2);
  // Nobody said anything of what is still typed.
  CHECK(rig.run.crsHint().isEmpty());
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
  rig.time.advance(AddData::look_delay);
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  *held = false;
  // The queue goes on to what comes next.
  rig.drop({netcdf(dir, "fort.72.nc", wind())});
  CHECK(mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
}
