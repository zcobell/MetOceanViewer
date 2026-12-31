// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Sessions of MetOceanViewer 4 in Add data (mov/app/add_data.hpp,
// legacy_files.hpp, import_words.hpp): the layers that come of one, what the
// user is asked of a run, the files that are not where the session says, and
// what is told of the rest. The sessions are written here with netCDF-C, in the
// folder of the files that they name; v4's own two are read as well.

#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtCore/QtTypes>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "fake_range.hpp"
#include "legacy_session_fixtures.hpp"
#include "model_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/import_report.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AddData;
using mov::app::NotificationListModel;
using mov::app::StationLayer;
using mov::test::ScratchDir;
using mov::test::ncgen::SessionNc;
using mov::view::AddStatus;
namespace app = mov::app;
namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;

[[nodiscard]] QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}

/// Copies of fixtures in `folder`, which is made: gauges, an ASCII water level
/// of a run, its velocities and its stations.
void put_files(const std::filesystem::path& folder) {
  std::filesystem::create_directories(folder);
  const auto copy = [&](const char* fixture, const char* name) {
    std::filesystem::copy_file(mov::test::fixture(fixture), folder / name);
  };
  copy("io/imeds/msl_small.imeds", "gauges.imeds");
  copy("io/adcirc/legacy/fort.61", "fort.61");
  copy("io/adcirc/legacy/stations.csv", "stations.csv");
  std::ofstream{folder / "metres.imeds"}
      << "% IMEDS generic format\n% year month day hour min sec value\n"
         "Gauges    UTC    MSL    m\nPensacola    30.4    -87.2\n"
         "2020 09 16 00 00 00 1.0\n2020 09 16 01 00 00 1.5\n";
}

/// A session with nothing but its files that is not taken over.
[[nodiscard]] SessionNc plain(std::vector<std::string> files, double kind) {
  const std::size_t rows = files.size();
  return {.files = std::move(files),
          .names = std::vector<std::string>(rows, "Run"),
          .colors = std::vector<std::string>(rows, "#0a64ff"),
          .kinds = std::vector<double>(rows, kind),
          .cold_starts = std::vector<std::string>(rows, "2012-08-20 00:00:00"),
          .station_files = std::vector<std::string>(rows, ""),
          .x_shifts = std::vector<double>(rows, 0.0),
          .y_shifts = std::vector<double>(rows, 0.0),
          .multipliers = std::vector<double>(rows, 1.0),
          .shown = std::vector<double>(rows, 1.0),
          .epsg = std::vector<double>(rows, 4326.0),
          .dflow_variables = std::vector<std::string>(rows, ""),
          .layers = std::vector<double>(rows, 1.0),
          .line_styles = std::vector<double>(rows, 1.0),
          .title = "",
          .x_label = "",
          .y_label = ""};
}
// The kinds of file as v4 numbered them. ADCIRC's ASCII outputs had the number
// that its parser gave for "not a netCDF file".
constexpr double of_adcirc_netcdf = 0;
constexpr double of_adcirc_ascii = -99992;
constexpr double of_imeds = 4;

struct Rig {
  ScratchDir dir;
  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  app::NetcdfQueue queue;
  app::ProjectLayerListModel projects;
  NotificationListModel toasts{time};
  mov::test::FakeZones zones{{"UTC"}};
  app::SettingsStore settings{view::UserSettings{}};
  app::DisplaySetting display{settings, zones, time};
  mov::test::app::FakeRange range{time, display};
  AddData add{{.queue = queue,
               .projects = projects,
               .toasts = toasts,
               .timers = time,
               .clock = time,
               .display = display,
               .settings = settings,
               .range = range}};

  Rig() { put_files(dir / "data"); }

  /// Holds the queue, so that what comes stays under way, until `go` is true.
  void hold_queue(std::shared_ptr<const std::atomic<bool>> go) {
    const auto held = std::make_shared<std::atomic<bool>>(false);
    static_cast<void>(queue.read(
        [go = std::move(go),
         held](const io::ReadContext& ctx) -> std::expected<bool, io::Error> {
          *held = true;
          while (not *go and not ctx.stop.stop_requested()) {
            std::this_thread::yield();
          }
          return true;
        }));
    // A detection posted before this runs would go ahead of it.
    REQUIRE(mov::test::drive_until([&] { return held->load(); }, 30s));
  }
  /// Drops `session` as storm.mvs, beside the folder of the files.
  void open(const SessionNc& session) {
    mov::test::ncgen::make_session_nc(dir / "storm.mvs", session);
    drop(dir / "storm.mvs");
  }
  void drop(const std::filesystem::path& file) {
    add.addFiles({url_of(file)});
    drive();
  }
  void drive() {
    REQUIRE(mov::test::drive_until([this] { return add.pendingCount() == 0; },
                                   30s));
  }
  [[nodiscard]] const std::vector<app::AddFile>& files() {
    return add.files()->files();
  }
  /// The key of row `row`, which the pane gives.
  [[nodiscard]] quint64 key(std::size_t row) { return files()[row].key; }
  /// What the session's row says, a line each.
  [[nodiscard]] QStringList told() {
    return files().front().told().split(u'\n');
  }
  [[nodiscard]] QString status_text(int row) {
    const app::AddFileListModel& model = *add.files();
    return model.data(model.index(row), app::AddFileListModel::StatusTextRole)
        .toString();
  }
  [[nodiscard]] QString toast(NotificationListModel::Role role) const {
    return toasts.data(toasts.index(0), role).toString();
  }
  [[nodiscard]] const StationLayer& layer(std::size_t row) const {
    return *stations_of(projects.layers()[row]);
  }
  [[nodiscard]] core::ColumnSettings column(std::size_t row) const {
    const core::SeriesSettings settings_there = layer(row).set().series;
    return settings_there.column(core::ColumnIndex{0});
  }
};

constexpr auto body = NotificationListModel::BodyRole;
constexpr auto title = NotificationListModel::TitleRole;

}  // namespace

TEST_CASE("the files of a session come as they were",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session =
      plain({"data/metres.imeds", "data/gauges.imeds"}, of_imeds);
  session.names = {"In feet", ""};
  session.colors = {"#0a64ff", "#ff0000"};
  session.multipliers = {3.28084, 1.05};
  session.y_shifts = {0.0, 0.0};
  session.x_shifts = {0.0, 2.0};
  session.shown = {1.0, 0.0};
  session.line_styles = {2.0, 1.0};
  rig.open(session);
  // Nothing is lost, so nothing is asked.
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.files().empty());
  REQUIRE(rig.projects.count() == 2);
  const auto& layers = rig.projects.layers();
  CHECK(layers[0].name == QStringLiteral("In feet"));
  // Without a name of its own, the file's.
  CHECK(layers[1].name == QStringLiteral("gauges.imeds"));
  CHECK(layers[0].shown);
  CHECK_FALSE(layers[1].shown);
  CHECK(rig.layer(0).set().color ==
        view::LayerColor{view::OwnColor{.red = 10, .green = 100, .blue = 255}});
  CHECK(rig.layer(0).set().line == view::LineStyle::long_dashes);
  CHECK(rig.layer(1).set().line == view::LineStyle::solid);
  // The factor to feet is the display units' work; the other one is kept.
  CHECK_FALSE(rig.column(0).scale.has_value());
  CHECK(rig.column(1).scale == 1.05);
  CHECK(rig.layer(1).set().series.later() == 2h);
  // The session is no layer: two files were added.
  CHECK(rig.toast(title) == QStringLiteral("Added 2 files"));
  CHECK(rig.range.chosen.empty());
}

TEST_CASE("the plot's own settings are not taken over, and the toast says so",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session = plain({"data/gauges.imeds"}, of_imeds);
  session.title = "Storm";
  session.auto_y = 0;
  session.auto_days = 0;
  rig.open(session);
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 1);
  CHECK(rig.toast(body).contains(
      QStringLiteral("Not taken over: the plot's title and y range.")));
  CHECK(rig.toast(body).contains(QStringLiteral("The range is now ")));
  // The days that it showed, the last one whole.
  const auto day = [](int d) {
    return core::Time{std::chrono::sys_days{std::chrono::year{2012} / 8 / d}};
  };
  REQUIRE(rig.range.chosen.size() == 1);
  CHECK(rig.range.chosen.front().begin() == day(20));
  CHECK(rig.range.chosen.front().end() == day(31) + 24h);
}

TEST_CASE("a run is asked only what the session did not know",
          "[app][add_data][session_import][B21]") {
  Rig rig;
  SessionNc session = plain({"data/fort.61"}, of_adcirc_ascii);
  session.station_files = {"data/stations.csv"};
  session.cold_starts = {"2004-09-05 06:00:00"};
  session.x_shifts = {-5.0};
  rig.open(session);
  REQUIRE(rig.add.dialogOpen());
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.files()[0].status == AddStatus::imported);
  CHECK(rig.files()[1].status == AddStatus::needs_options);
  app::RunOptions& run = *rig.add.run();
  REQUIRE(run.active());
  CHECK(run.stationFile() == QStringLiteral("stations.csv"));
  CHECK(run.crs() == QStringLiteral("4326"));
  CHECK(run.startDate() == QStringLiteral("Sep 5, 2004"));
  CHECK(run.startTime() == QStringLiteral("06:00"));
  // The datum, which v4 did not know.
  CHECK(run.datumIndex() == -1);
  // And what the shift was for: v4 took the start for local time.
  REQUIRE(run.asksShift());
  CHECK(run.shiftIndex() == -1);
  CHECK(run.shiftQuestion() ==
        QStringLiteral(
            "This run is shifted by \u22125 h. MetOceanViewer 4 drew ADCIRC "
            "runs in your computer's time zone. Was the shift there to correct "
            "that?"));
  CHECK(
      run.shiftHints() ==
      QStringList{QStringLiteral("The run starts on Sep 5, 2004 06:00 UTC."),
                  QStringLiteral("The run starts on Sep 5, 2004 01:00 UTC.")});
  run.chooseDatum(1);
  CHECK_FALSE(rig.add.selected()->complete());
  run.chooseShift(2);  // no such row
  CHECK(run.shiftIndex() == -1);
  const int row = GENERATE(0, 1);
  CAPTURE(row);
  run.chooseShift(row);
  CHECK(run.shiftIndex() == row);
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(app::PlaceLooks::delay);
        return rig.add.selected()->complete();
      },
      30s));
  rig.add.add(rig.add.selected()->row());
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  CHECK(rig.projects.layers()[0].name == QStringLiteral("Run"));
  const core::Time first =
      rig.layer(0).data()->table->times(core::StationIndex{0}).front();
  CHECK(first ==
        core::Time{std::chrono::sys_days{std::chrono::year{2004} / 9 / 5}} +
            6h + 10min);
  CHECK(rig.layer(0).set().series.later() == (row == 0 ? 0h : -5h));
}

namespace {

/// A session with two runs of a wind's components, "One" and "Two", which start
/// at another time than the session says.
[[nodiscard]] SessionNc two_winds(const std::filesystem::path& folder) {
  mov::test::ncgen::AdcircNc spec;
  spec.variables = {"windx", "windy"};
  mov::test::ncgen::make_adcirc_nc(folder / "data/fort.72.nc", spec);
  SessionNc session =
      plain({"data/fort.72.nc", "data/fort.72.nc"}, of_adcirc_netcdf);
  session.names = {"One", "Two"};
  return session;
}

}  // namespace

TEST_CASE("runs without a shift: once that they moved, and each start",
          "[app][add_data][session_import]") {
  Rig rig;
  rig.open(two_winds(rig.dir.path()));
  REQUIRE(rig.projects.count() == 2);
  // The file says its own start, which the session's was not.
  const QStringList told = rig.told();
  CHECK(rig.status_text(0) == QStringLiteral("Imported, with 2 warnings"));
  REQUIRE(told.size() == 3);
  CHECK(
      told[0].startsWith(QStringLiteral("One (fort.72.nc): the run started")));
  CHECK(
      told[0].endsWith(QStringLiteral("as the file says. The session had "
                                      "Aug 20, 2012 00:00 UTC.")));
  CHECK(
      told[1].startsWith(QStringLiteral("Two (fort.72.nc): the run started")));
  CHECK(told[2].contains(QStringLiteral("runs in your computer's time zone")));
}

TEST_CASE("a factor and a shift of a wind's speed are told, not taken over",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session = two_winds(rig.dir.path());
  session.multipliers = {1.94384, 1.1};
  session.y_shifts = {0.0, 2.0};
  rig.open(session);
  REQUIRE(rig.projects.count() == 2);
  // v4 drew the speed; the file has its two components. Of the first only the
  // unit was changed.
  CHECK(rig.told().filter(QStringLiteral("not taken over: the factor")) ==
        QStringList{QStringLiteral(
            "Two (fort.72.nc): not taken over: the factor × 1.1 and the shift "
            "by +2 m/s. Here the speed is computed from its two components.")});
  CHECK_FALSE(rig.column(1).scale.has_value());
}

TEST_CASE("a file that is not there is found in another folder",
          "[app][add_data][session_import][B20]") {
  Rig rig;
  put_files(rig.dir / "moved/here");
  SessionNc session = plain({"data/gauges.imeds", "/old/run/gauges.imeds",
                             "gone/fort.61", "gone/other.imeds"},
                            of_imeds);
  session.kinds[2] = of_adcirc_ascii;
  session.names = {"There", "Moved", "Run", "Nowhere"};
  session.station_files[2] = "gone/stations.csv";
  rig.open(session);
  REQUIRE(rig.add.dialogOpen());
  REQUIRE(rig.files().size() == 5);
  CHECK(rig.files()[0].status == AddStatus::imported);
  CHECK(rig.files()[1].status == AddStatus::added);
  for (const std::size_t row : {2U, 3U, 4U}) {
    CAPTURE(row);
    CHECK(rig.files()[row].status == AddStatus::missing);
    CHECK(rig.status_text(static_cast<int>(row)) ==
          QStringLiteral("Not found"));
  }
  CHECK(rig.files()[2].name == QStringLiteral("Moved (gauges.imeds)"));
  CHECK(rig.files()[2].message ==
        QStringLiteral("The session has it at /old/run/gauges.imeds"));
  CHECK(rig.add.selected()->away());
  CHECK_FALSE(rig.add.selected()->elsewhere());

  // A folder without them, then the right one.
  rig.add.lookInFolder(QUrl{QStringLiteral("https://example.org/")});
  rig.add.lookInFolder(url_of(rig.dir / "moved"));
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.files()[2].message ==
               QStringLiteral(
                   "The session has it at /old/run/gauges.imeds\nIt is not in "
                   "“moved” either.");
      },
      30s));
  CHECK(rig.files()[2].status == AddStatus::missing);
  rig.add.lookInFolder(url_of(rig.dir / "moved/here"));
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.files()[2].status == AddStatus::added and
               rig.files()[3].status == AddStatus::needs_options;
      },
      30s));
  CHECK(rig.files()[4].status == AddStatus::missing);
  // It has the session's looks.
  REQUIRE(rig.projects.count() == 2);
  CHECK(rig.projects.layers()[1].name == QStringLiteral("Moved"));
  // And the run its station file, from the same folder.
  rig.add.selected()->choose(3);
  CHECK(rig.add.run()->stationFile() == QStringLiteral("stations.csv"));
}

TEST_CASE("a file on another computer is opened only when the user says so",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session =
      plain({"//server.invalid/share/gauges.imeds", "data/fort.61"}, of_imeds);
  session.kinds[1] = of_adcirc_ascii;
  session.names = {"Far", "Run"};
  session.station_files[1] = "//server.invalid/share/stations.csv";
  rig.open(session);
  REQUIRE(rig.files().size() == 3);
  CHECK(rig.files()[1].status == AddStatus::elsewhere);
  CHECK(rig.files()[1].stage == 0);  // nothing was started for it
  CHECK(rig.status_text(1) == QStringLiteral("On another computer"));
  CHECK(rig.files()[1].message.contains(QStringLiteral("server.invalid")));
  // Nor was its station file looked for.
  CHECK(rig.told()
            .filter(QStringLiteral(
                "Run (fort.61): its station file is on another computer"))
            .size() == 1);
  rig.add.selected()->choose(1);
  CHECK(rig.add.selected()->elsewhere());

  // A folder of this computer has it.
  put_files(rig.dir / "copy");
  const bool looks = GENERATE(false, true);
  if (looks) {
    rig.add.lookInFolder(url_of(rig.dir / "copy"));
    REQUIRE(mov::test::drive_until(
        [&] { return rig.files()[1].status == AddStatus::added; }, 30s));
    return;
  }
  rig.add.openAnyway(0);  // no such file
  rig.add.openAnyway(rig.key(0));
  CHECK(rig.add.pendingCount() == 0);
  rig.add.openAnyway(rig.key(1));
  CHECK(rig.add.pendingCount() == 1);
  rig.drive();
  // Here no such computer is.
  CHECK(rig.files()[1].status == AddStatus::elsewhere);
}

TEST_CASE("what a session lost is said in its row",
          "[app][add_data][session_import][B19]") {
  Rig rig;
  SessionNc session =
      plain({"data/gauges.imeds", "", "data/gauges.imeds", "data/typed.nc"},
            of_imeds);
  session.names = {"Gauge", "Nothing", "Other kind", "Later"};
  session.colors[0] = "no color";
  session.kinds[2] = of_adcirc_netcdf;
  rig.open(session);
  REQUIRE(rig.add.dialogOpen());
  // A row that names no file is none of the list.
  REQUIRE(rig.files().size() == 4);
  CHECK(rig.status_text(0) == QStringLiteral("Imported, with 3 warnings"));
  CHECK(rig.told() ==
        QStringList{
            QStringLiteral(
                "Gauge (gauges.imeds): its color can't be read (“no color”)."),
            QStringLiteral("“Nothing”: the session names no file for it."),
            QStringLiteral("Other kind (gauges.imeds): the session took it for "
                           "ADCIRC netCDF. It is IMEDS.")});
  CHECK(rig.files()[3].status == AddStatus::missing);
  // The first without a color of the session's has the first of ours.
  CHECK(rig.layer(0).set().color ==
        view::LayerColor{view::next_palette_slot({})});
  rig.add.closeDialog();
  CHECK(rig.files().empty());
}

TEST_CASE("a session that another one names is not imported",
          "[app][add_data][session_import]") {
  Rig rig;
  rig.open(plain({"storm.mvs"}, of_imeds));
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.files()[1].status == AddStatus::unreadable);
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("closing the dialog keeps the session of a file under way",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session =
      plain({"data/gauges.imeds", "gone/gauges.imeds"}, of_imeds);
  session.colors[0] = "no color";
  rig.open(session);
  REQUIRE(rig.add.dialogOpen());
  put_files(rig.dir / "copy");
  const auto go = std::make_shared<std::atomic<bool>>(false);
  rig.hold_queue(go);
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files()[2].status == AddStatus::queued; }, 30s));
  rig.add.closeDialog();
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.files()[0].status == AddStatus::imported);
  CHECK(rig.files()[0].told().isEmpty());
  *go = true;
  REQUIRE(mov::test::drive_until([&] { return rig.files().empty(); }, 30s));
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 2);
}

// ---- Files on another computer ----

namespace {

/// A session of `files`, gauges all, with a name for each.
[[nodiscard]] SessionNc gauges(std::vector<std::string> files,
                               std::vector<std::string> names) {
  SessionNc session = plain(std::move(files), of_imeds);
  session.names = std::move(names);
  return session;
}

/// A link at `link` to `target`; whether this computer lets us make one.
[[nodiscard]] bool made_link(const std::string& target,
                             const std::filesystem::path& link) {
  std::error_code error;
  std::filesystem::create_symlink(target, link, error);
  return not error;
}

}  // namespace

TEST_CASE("the pane stays with the file that the user opened",
          "[app][add_data][session_import]") {
  Rig rig;
  rig.open(gauges({"//one.invalid/runs/a.imeds", "//two.invalid/runs/b.imeds"},
                  {"One", "Two"}));
  REQUIRE(rig.files().size() == 3);
  REQUIRE(rig.add.selected()->row() == 1);
  rig.add.openAnyway(rig.add.selected()->fileKey());
  CHECK(rig.add.selected()->row() == 1);
  CHECK_FALSE(rig.add.selected()->elsewhere());
  // As the second press of a double click does.
  rig.add.openAnyway(rig.add.selected()->fileKey());
  CHECK(rig.files()[2].status == AddStatus::elsewhere);
  rig.drive();
  CHECK(rig.files()[2].status == AddStatus::elsewhere);
}

TEST_CASE("a link to another computer is not followed",
          "[app][add_data][session_import]") {
  Rig rig;
  const auto data = rig.dir / "data";
  // On POSIX two slashes lead to the same file, which would be found.
  const std::string far = "/" + (data / "gauges.imeds").generic_string();
  const std::string far_folder = "/" + data.generic_string();
  if (not made_link(far, data / "far.imeds") or
      not made_link("far.imeds", data / "again.imeds") or
      not made_link(far_folder, data / "folder") or
      not made_link("gauges.imeds", data / "near.imeds") or
      not made_link("round.imeds", data / "round.imeds")) {
    SKIP("no links can be made here");
  }
  rig.open(
      gauges({"data/far.imeds", "data/again.imeds", "data/folder/gauges.imeds",
              "data/near.imeds", "data/round.imeds"},
             {"Far", "Again", "Folder", "Near", "Round"}));
  REQUIRE(rig.files().size() == 6);
  for (const std::size_t row : {1U, 2U, 3U}) {
    CAPTURE(row);
    CHECK(rig.files()[row].status == AddStatus::elsewhere);
    CHECK(rig.files()[row].stage == 0);  // nothing was started for it
  }
  CHECK(rig.files()[4].status == AddStatus::added);
  CHECK(rig.files()[5].status == AddStatus::missing);
}

TEST_CASE("a station file and a folder's file can be such links",
          "[app][add_data][session_import]") {
  Rig rig;
  std::filesystem::create_directories(rig.dir / "copy");
  if (not made_link("/" + (rig.dir / "data/stations.csv").generic_string(),
                    rig.dir / "data/far.csv") or
      not made_link("/" + (rig.dir / "data/gauges.imeds").generic_string(),
                    rig.dir / "copy/gone.imeds")) {
    SKIP("no links can be made here");
  }
  SessionNc session = gauges({"data/fort.61", "gone.imeds"}, {"Run", "Gone"});
  session.kinds[0] = of_adcirc_ascii;
  session.station_files[0] = "data/far.csv";
  rig.open(session);
  REQUIRE(rig.files().size() == 3);
  rig.add.selected()->choose(1);
  CHECK(rig.add.run()->stationFile().isEmpty());
  CHECK(rig.files()[0].told().contains(
      QStringLiteral("its station file is on another computer")));
  REQUIRE(rig.files()[2].status == AddStatus::missing);
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files()[2].status == AddStatus::elsewhere; }, 30s));
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("a file that could not be opened keeps both offers",
          "[app][add_data][session_import]") {
  Rig rig;
  rig.open(gauges({"//one.invalid/runs/gauges.imeds"}, {"Far"}));
  REQUIRE(rig.files().size() == 2);
  SECTION("nobody answered") {
    rig.add.openAnyway(rig.key(1));
    rig.drive();
    CHECK(rig.files()[1].status == AddStatus::elsewhere);
    // The reason first, then where it is.
    CHECK(rig.files()[1].message.contains(QStringLiteral("one.invalid")));
    CHECK(rig.files()[1].message.split(u'\n').size() == 3);
  }
  SECTION("the user stopped it") {
    const auto go = std::make_shared<std::atomic<bool>>(false);
    rig.hold_queue(go);
    rig.add.openAnyway(rig.key(1));
    rig.add.cancel(1);
    *go = true;
    CHECK(rig.files()[1].status == AddStatus::elsewhere);
  }
  // It is still looked for, and opened from where it is found.
  put_files(rig.dir / "copy");
  const auto go = std::make_shared<std::atomic<bool>>(false);
  rig.hold_queue(go);
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files()[1].status == AddStatus::queued; }, 30s));
  rig.add.cancel(1);
  // Back on the other computer, and not at the copy.
  CHECK(rig.files()[1].status == AddStatus::elsewhere);
  CHECK(rig.files()[1].path.contains(QStringLiteral("one.invalid")));
  *go = true;
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files()[1].status == AddStatus::added; }, 30s));
}

TEST_CASE("a look in a folder is work under way",
          "[app][add_data][session_import]") {
  Rig rig;
  rig.open(gauges(
      {"gone/gauges.imeds", "gone/other.imeds", "//one.invalid/runs/b.imeds"},
      {"One", "Two", "Three"}));
  put_files(rig.dir / "copy");
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  CHECK(rig.add.pendingCount() == 3);
  CHECK(rig.status_text(1) == QStringLiteral("Looking in “copy”…"));
  SECTION("it goes on when the dialog closes") {
    rig.add.closeDialog();
    REQUIRE(
        mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
    // Two are still away, which the user has to know.
    CHECK(rig.add.dialogOpen());
  }
  SECTION("each file can be let go") {
    rig.add.cancel(1);
    CHECK(rig.files()[1].status == AddStatus::missing);
    CHECK(rig.add.pendingCount() == 2);
    rig.drive();
    CHECK(rig.files()[1].status == AddStatus::missing);
    CHECK(rig.projects.count() == 0);
  }
}

TEST_CASE("closing says which files of a session were not added",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session =
      gauges({"gone/a.imeds", "//one.invalid/runs/b.imeds", "data/fort.61"},
             {"One", "Two", "Three"});
  session.kinds[2] = of_adcirc_ascii;
  rig.open(session);
  rig.add.closeDialog();
  CHECK(rig.toast(title) == QStringLiteral("3 files were not added"));
  CHECK(rig.toast(body) ==
        QStringLiteral("Three (fort.61) still needed options. One (a.imeds) "
                       "was not found. Two (b.imeds) is on another "
                       "computer."));
}

// ---- What the session says, in words ----

TEST_CASE("two files of one name are told apart",
          "[app][add_data][session_import]") {
  Rig rig;
  const std::vector<std::string> names{"Ike", "Ivan", ""};
  for (const char* const folder : {"runA", "runB", "runC"}) {
    std::filesystem::create_directories(rig.dir / folder);
    mov::test::ncgen::make_adcirc_nc(rig.dir / folder / "fort.61.nc", {});
  }
  SessionNc session =
      plain({"runA/fort.61.nc", "runB/fort.61.nc", "runC/fort.61.nc"},
            of_adcirc_netcdf);
  session.names = names;
  rig.open(session);
  REQUIRE(rig.files().size() == 4);
  CHECK(rig.files()[1].name == QStringLiteral("Ike (fort.61.nc)"));
  CHECK(rig.files()[2].name == QStringLiteral("Ivan (fort.61.nc)"));
  CHECK(rig.files()[3].name == QStringLiteral("fort.61.nc"));
  // Each has another start than the session: a warning each.
  CHECK(rig.told().filter(QStringLiteral("as the file says")).size() == 3);
  CHECK(rig.status_text(0) == QStringLiteral("Imported, with 3 warnings"));
}

TEST_CASE("the texts of a session cannot pass for something else",
          "[app][add_data][session_import]") {
  Rig rig;
  const std::string right_to_left = "\u202E";
  const std::string padding(300, 'a');
  rig.open(gauges(
      {"gone/two\nlines.imeds", "//good" + right_to_left + "dab/runs/a.imeds",
       "//files.good.example." + padding + ".evil.invalid/runs/a.imeds",
       "C:\\old\\run.imeds"},
      {"A\nB", "C" + right_to_left, "D", "E"}));
  REQUIRE(rig.files().size() == 5);
  for (const app::AddFile& file : rig.files()) {
    CAPTURE(file.name.toStdString());
    CHECK_FALSE(file.name.contains(u'\n'));
    CHECK_FALSE(file.name.contains(u'\u202E'));
    CHECK_FALSE(file.message.contains(u'\u202E'));
  }
  CHECK(rig.files()[2].message.contains(QStringLiteral("good\\u{202E}dab")));
  // Whose computer it is, is at its end.
  CHECK(rig.files()[3].message.contains(QStringLiteral(".evil.invalid”")));
  // A path as v4 had it.
  CHECK(rig.files()[4].message ==
        QStringLiteral("The session has it at C:\\old\\run.imeds"));
}

TEST_CASE("the days of a session are the range once a layer of it joins",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session = gauges({"gone/gauges.imeds"}, {"Gauge"});
  session.auto_days = 0;
  rig.open(session);
  CHECK(rig.range.chosen.empty());
  CHECK_FALSE(rig.files()[0].told().contains(QStringLiteral("The range")));
  put_files(rig.dir / "copy");
  rig.add.lookInFolder(url_of(rig.dir / "copy"));
  REQUIRE(
      mov::test::drive_until([&] { return rig.projects.count() == 1; }, 30s));
  CHECK(rig.range.chosen.size() == 1);
  CHECK(rig.files()[0].told().contains(QStringLiteral("The range is now ")));
}

TEST_CASE("days that nobody could choose leave the range as it is",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session = gauges({"data/gauges.imeds"}, {"Gauge"});
  session.auto_days = 0;
  session.first_day = "0001-01-01 00:00:00";
  session.last_day = "9999-12-31 00:00:00";
  rig.open(session);
  CHECK(rig.projects.count() == 1);
  CHECK(rig.range.chosen.empty());
  CHECK(rig.add.dialogOpen());
  CHECK(rig.told().front() ==
        QStringLiteral("The range is not changed. The session showed Jan 1, "
                       "0001 – Dec 31, 9999. That is more than a year."));
}

TEST_CASE("a typed factor that is nearly one between units is told",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session =
      gauges({"data/metres.imeds", "data/metres.imeds"}, {"Feet", "Tide"});
  session.multipliers = {3.281, 1.05};
  rig.open(session);
  REQUIRE(rig.projects.count() == 2);
  // Kept as it is, and not taken for the conversion.
  CHECK(rig.column(0).scale == 3.281);
  REQUIRE(rig.add.dialogOpen());
  CHECK(rig.files()[0].warning_count() == 1);
  CHECK(rig.told().front().startsWith(
      QStringLiteral("Feet (metres.imeds): the factor × 3.281 is kept. It is "
                     "nearly the one from m to ft.")));
}

TEST_CASE("what a session did not know is shared by its runs",
          "[app][add_data][session_import]") {
  Rig rig;
  SessionNc session = plain({"data/fort.61", "data/fort.61"}, of_adcirc_ascii);
  session.names = {"One", "Two"};
  session.station_files = {"data/stations.csv", "data/stations.csv"};
  session.cold_starts = {"2004-09-05 06:00:00", "2005-08-25 00:00:00"};
  rig.open(session);
  REQUIRE(rig.files().size() == 3);
  app::RunOptions& run = *rig.add.run();
  rig.add.selected()->choose(1);
  run.chooseDatum(1);
  rig.add.selected()->choose(2);
  CHECK(run.datumIndex() == 1);
  // And nothing that the session said.
  CHECK(run.startDate() == QStringLiteral("Aug 25, 2005"));
  run.setStartDate(QStringLiteral("Aug 26, 2005"));
  rig.add.selected()->choose(1);
  CHECK(run.startDate() == QStringLiteral("Sep 5, 2004"));
}

// v4's own two sessions, whose files are not here.
TEST_CASE("the sessions of v4's own tests", "[app][add_data][session_import]") {
  const char* const file = GENERATE("io/session/legacy_new_format.mvs",
                                    "io/session/legacy_old_format.mvs");
  Rig rig;
  rig.drop(mov::test::fixture(file));
  REQUIRE(rig.files().size() == 3);
  CHECK(rig.files()[0].status == AddStatus::imported);
  CHECK(rig.files()[1].status == AddStatus::missing);
  CHECK(rig.files()[2].status == AddStatus::missing);
}

TEST_CASE("looking for the files of a session stops when it is told to",
          "[app][session_import]") {
  const Rig rig;
  mov::test::ncgen::make_session_nc(rig.dir / "storm.mvs",
                                    plain({"data/gauges.imeds"}, of_imeds));
  const io::ReadContext stopped{.limits = {},
                                .stop = core::StopToken{[] { return true; }}};
  const auto is_cancelled = [](const io::Error& error) {
    return std::holds_alternative<io::Cancelled>(error);
  };
  const auto found = app::find_legacy_session(rig.dir / "storm.mvs", stopped);
  REQUIRE_FALSE(found.has_value());
  CHECK(is_cancelled(found.error()));
  const std::vector<app::MissingFile> wanted{{.name = "gauges.imeds"},
                                             {.name = "data"}};
  const auto looked = app::look_in(rig.dir.path(), wanted, stopped);
  REQUIRE_FALSE(looked.has_value());
  CHECK(is_cancelled(looked.error()));
  // A folder of that name is no file.
  CHECK(app::look_in(rig.dir.path(), wanted, {}) ==
        std::vector<app::FileInFolder>{{}, {}});
}

TEST_CASE("a session's texts are shown as one line that is not too long",
          "[app][session_import]") {
  using mov::app::import_words::layer_name;
  CHECK(layer_name("Gauge") == QStringLiteral("Gauge"));
  CHECK(layer_name(" two\nlines ") == QStringLiteral("two lines"));
  CHECK(layer_name(" \n ").isEmpty());
  CHECK(layer_name(std::string(200, 'a')).size() == 200);
  const QString cut = layer_name(std::string(64UZ * 1024UZ, 'a'));
  CHECK(cut.size() == 200);
  CHECK(cut.endsWith(u'…'));
  // Nothing that cannot be seen, and a `\\` as it is.
  CHECK(layer_name("a\u202Eb") == QStringLiteral("a\\u{202E}b"));
  CHECK(layer_name("C:\\run") == QStringLiteral("C:\\run"));
  // No half of a character outside the first plane.
  std::string clefs;
  for (int i = 0; i < 101; ++i) {
    clefs += "\U0001D11E";
  }
  const QString whole = layer_name(clefs);
  CHECK(whole.size() == 199);
  CHECK(whole.at(197).isLowSurrogate());
}

TEST_CASE("the report of a session has a limit, and a count beyond it",
          "[app][session_import]") {
  using OfFile = app::ImportReport::OfFile;
  app::ImportReport report;
  CHECK(report.text().isEmpty());
  // A file is told of once for each fault, whatever the words.
  CHECK(report.warn(1, OfFile::kind, QStringLiteral("a")));
  CHECK_FALSE(report.warn(1, OfFile::kind, QStringLiteral("b")));
  CHECK(report.warn(1, OfFile::start, QStringLiteral("a")));
  CHECK(report.warn(2, OfFile::kind, QStringLiteral("a")));
  CHECK(report.note(QStringLiteral("note")));
  CHECK_FALSE(report.note(QStringLiteral("note")));
  CHECK(report.warning_count() == 3);
  CHECK(report.text() == QStringLiteral("a\na\na\nnote"));
  for (int i = 0; i < 98; ++i) {
    report.warn(QStringLiteral("more"));
  }
  CHECK(report.text().endsWith(
      QStringLiteral("more\nAnd 1 more warning.\nnote")));
  report.warn(QStringLiteral("more"));
  CHECK(report.text().endsWith(QStringLiteral("And 2 more warnings.\nnote")));
  CHECK(report.warning_count() == 102);
  report.seen();
  CHECK(report.text().isEmpty());
  CHECK(report.warning_count() == 0);
  CHECK_FALSE(report.warn(1, OfFile::kind, QStringLiteral("a")));
}

TEST_CASE("a setting that no row has is told once, by the session's warning",
          "[app][session_import]") {
  const auto row = [](std::vector<io::UnusableSetting> unusable) {
    return app::FoundRow{
        .row = {.file = {.stored = "a", .file_name = "a", .location = {}},
                .unusable = std::move(unusable)},
        .place = app::FilePlace::here};
  };
  const io::UnusableSetting no_name{.setting = io::LegacySetting::name,
                                    .found = {}};
  const io::UnusableSetting no_shift{.setting = io::LegacySetting::y_shift,
                                     .found = {}};
  app::FoundLegacySession session{
      .rows = {}, .dates = std::nullopt, .not_imported = {}, .warnings = {}};
  session.rows.emplace_back(row({no_name, no_shift}));
  session.rows.emplace_back(row({no_name}));
  // Nobody said it yet.
  CHECK(app::import_words::report(session).warning_count() == 3);
  session.warnings = {{.code = io::WarningCode::skipped_variable,
                       .subject = "timeseries_names"}};
  CHECK(app::import_words::report(session).text().split(u'\n').size() == 2);
}
