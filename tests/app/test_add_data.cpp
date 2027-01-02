// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Add data (mov/app/add_data.hpp; docs/gui-design.md §4.9, decisions 55,
// 74, 83): each kind of file to its status, the silent add with its toast,
// the dialog for a batch that needs it, a folder, a read error, a file
// dropped while the dialog is open, and Cancel during detection. Real files:
// tests/fixtures/io, and netCDF files written here (a v5 station file by
// io::write_station_netcdf, the others by mov_nc_fixtures). A task that must
// hold the queue spins on an atomic; the test waits only through
// drive_until.

#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "model_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/hwm_breaks.hpp"
#include "mov/app/hwm_options.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/settings.hpp"
#include "nc_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AddData;
using mov::app::AddFileListModel;
using mov::app::NotificationListModel;
using mov::test::GlobalPool;
using mov::view::AddStatus;
namespace io = mov::io;
namespace core = mov::core;

[[nodiscard]] QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}

[[nodiscard]] QUrl fixture_url(std::string_view relative) {
  return url_of(mov::test::fixture(relative));
}

/// A v5 station netCDF file of msl_small.imeds's stations, in `dir`.
[[nodiscard]] std::filesystem::path station_nc(
    const mov::test::ScratchDir& dir) {
  const auto imeds = io::read_imeds(
      mov::test::fixture("io/imeds/msl_small.imeds"), io::ReadContext{});
  REQUIRE(imeds);
  const std::filesystem::path path = dir / "stations.nc";
  REQUIRE(io::write_station_netcdf(
      path, imeds->value.table, io::StationNcWriteOptions{},
      std::chrono::sys_seconds{std::chrono::sys_days{
          std::chrono::year{2026} / std::chrono::January / 1}}));
  return path;
}

/// Holds the netCDF queue until released: the tasks behind it wait.
struct Spinner {
  std::shared_ptr<std::atomic<bool>> started =
      std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> released =
      std::make_shared<std::atomic<bool>>(false);

  [[nodiscard]] auto reader() const {
    return [started = started, released = released](
               const io::ReadContext& ctx) -> std::expected<bool, io::Error> {
      *started = true;
      while (not *released and not ctx.stop.stop_requested()) {
        std::this_thread::yield();
      }
      return true;
    };
  }
};

/// Copies of msl_small.imeds named `names`, in `dir`.
[[nodiscard]] QList<QUrl> imeds_copies(
    const mov::test::ScratchDir& dir,
    std::initializer_list<const char*> names) {
  QList<QUrl> urls;
  for (const char* name : names) {
    std::filesystem::copy_file(mov::test::fixture("io/imeds/msl_small.imeds"),
                               dir / name);
    urls.push_back(url_of(dir / name));
  }
  return urls;
}

/// The units the user reads: metric until a test sets others.
struct Display {
  explicit Display(const mov::app::Clock& clock)
      : setting{settings, zones, clock} {}
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::DisplaySetting setting;
};

struct Rig {
  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  Display display{time};
  AddData add{{.queue = queue,
               .projects = projects,
               .toasts = toasts,
               .timers = time,
               .clock = time,
               .display = display.setting,
               .settings = display.settings}};

  [[nodiscard]] const std::vector<mov::app::AddFile>& files() {
    return add.files()->files();
  }
  [[nodiscard]] bool settled() const { return add.pendingCount() == 0; }
  [[nodiscard]] QString toast_title(int row) const {
    return toasts.data(toasts.index(row), NotificationListModel::TitleRole)
        .toString();
  }
  [[nodiscard]] QString status_text(int row) {
    const AddFileListModel& model = *add.files();
    return model.data(model.index(row), AddFileListModel::StatusTextRole)
        .toString();
  }
  [[nodiscard]] bool running(int row) {
    const AddFileListModel& model = *add.files();
    return model.data(model.index(row), AddFileListModel::RunningRole).toBool();
  }
  /// Calls `f` once, inside the signal, when row 0 first shows `status`:
  /// before the event loop delivers what follows (the stage's end).
  template <class F>
  void on_first(AddStatus status, F f) {
    auto done = std::make_shared<bool>(false);
    QObject::connect(&add, &AddData::filesChanged, &add,
                     [this, status, done, f = std::move(f)]() mutable {
                       if (not *done and not files().empty() and
                           files()[0].status == status) {
                         *done = true;
                         f();
                       }
                     });
  }
  void drive() {
    REQUIRE(mov::test::drive_until([this] { return settled(); }, 30s));
  }
};

}  // namespace

TEST_CASE("Add data takes local files only", "[app][add_data]") {
  CHECK(AddData::accepts({fixture_url("io/imeds/msl_small.imeds")}));
  CHECK(AddData::accepts({QUrl{QStringLiteral("https://example.org/a.nc")},
                          fixture_url("io/imeds/msl_small.imeds")}));
  CHECK_FALSE(
      AddData::accepts({QUrl{QStringLiteral("https://example.org/a")}}));
  CHECK_FALSE(AddData::accepts({}));

  Rig rig;
  rig.add.addFiles({QUrl{QStringLiteral("https://example.org/a.nc")}});
  CHECK(rig.files().empty());
  CHECK_FALSE(rig.add.dialogOpen());
}

TEST_CASE("a batch that loads without a warning is added silently",
          "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.add.addFiles(
      {fixture_url("io/imeds/msl_small.imeds"), url_of(station_nc(dir))});
  // Detected and read: each file's status, the IMEDS read on the pool and
  // the netCDF read on the queue.
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.add.pendingCount() == 2);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.projects.count() == 2 and rig.files().empty(); }, 30s));
  CHECK_FALSE(rig.add.dialogOpen());
  const auto& layers = rig.projects.layers();
  CHECK(stations_of(layers[0])->data()->kind == io::FileType::imeds);
  CHECK(stations_of(layers[1])->data()->kind == io::FileType::station_netcdf);
  CHECK(stations_of(layers[0])->data()->summary.stations ==
        stations_of(layers[1])->data()->summary.stations);
  CHECK(stations_of(layers[0])->set().color !=
        stations_of(layers[1])->set().color);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toast_title(0) == QStringLiteral("Added 2 files"));
}

TEST_CASE("each kind of file ends in its status", "[app][add_data]") {
  const mov::test::ScratchDir dir;
  namespace gen = mov::test::ncgen;
  gen::make_adcirc_nc(dir / "fort.61.nc", gen::AdcircNc{});
  gen::make_typed(dir / "typed.nc");
  {
    std::ofstream text{dir / "notes.txt"};
    text << "Just some notes.\nNothing to read here.\n";
  }
  Rig rig;
  rig.add.addFiles({
      fixture_url("io/imeds/msl_small.imeds"),
      fixture_url("io/imeds/header_tz_cst.imeds"),
      fixture_url("io/adcirc/elevation_small.txt"),
      fixture_url("io/hwm/hwm_header.csv"),
      url_of(dir / "fort.61.nc"),
      url_of(dir / "typed.nc"),
      url_of(dir / "notes.txt"),
      fixture_url("io/imeds/bad_date.imeds"),
      url_of(dir / "missing.imeds"),
  });
  rig.drive();
  // A file that needs the user opens the dialog: every row stays.
  CHECK(rig.add.dialogOpen());
  const auto& files = rig.files();
  REQUIRE(files.size() == 9);
  CHECK(files[0].status == AddStatus::added);
  CHECK(files[0].warnings == 0);
  CHECK(files[0].message.isEmpty());
  // Added, with its warning said.
  CHECK(files[1].status == AddStatus::added);
  CHECK(files[1].warnings == 1);
  CHECK_FALSE(files[1].message.isEmpty());
  // Marks do not say the unit of their heights, nor outputs of ADCIRC their
  // datum: the user is asked.
  for (const std::size_t asking : {2U, 3U, 4U}) {
    CAPTURE(asking);
    CHECK(files[asking].status == AddStatus::needs_options);
    CHECK(rig.status_text(static_cast<int>(asking)) ==
          QStringLiteral("Needs options"));
  }
  CHECK(rig.add.askingCount() == 3);
  CHECK(files[2].kind == io::FileType::adcirc_ascii);
  CHECK(files[3].kind == io::FileType::hwm_csv);
  CHECK(files[4].kind == io::FileType::adcirc_netcdf);
  // Can't be read: a netCDF of no kind, plain text, a read error and a
  // file that is not there, each with its reason.
  for (const std::size_t unreadable : {5U, 6U, 7U, 8U}) {
    CAPTURE(unreadable);
    CHECK(files[unreadable].status == AddStatus::unreadable);
    CHECK_FALSE(files[unreadable].message.isEmpty());
  }
  CHECK(rig.projects.count() == 2);
  CHECK(rig.add.addedCount() == 2);
  CHECK(rig.add.problemCount() == 5);
  // No toast: the dialog says it.
  CHECK(rig.toasts.rowCount({}) == 0);

  // The model's rows say the same.
  const AddFileListModel& model = *rig.add.files();
  CHECK(model.data(model.index(2), AddFileListModel::StatusRole).toInt() ==
        static_cast<int>(AddFileListModel::Status::NeedsOptions));
  CHECK(model.data(model.index(0), AddFileListModel::KindRole).toString() ==
        QStringLiteral("IMEDS"));
  CHECK(model.data(model.index(0), AddFileListModel::PendingRole) == false);

  // Closing the dialog lets the files go; the layers stay.
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 2);
}

TEST_CASE("a session is told from a file that can't be read",
          "[app][add_data][session]") {
  const mov::test::ScratchDir dir;
  {
    std::ofstream session{dir / "storm.movs"};
    session << R"({"format":"metoceanviewer-session","version":"1.0"})" << '\n';
  }
  Rig rig;
  rig.add.addFiles({url_of(dir / "storm.movs"),
                    fixture_url("io/session/legacy_new_format.mvs")});
  rig.drive();
  CHECK(rig.add.dialogOpen());
  const auto& files = rig.files();
  REQUIRE(files.size() == 2);
  CHECK(files[0].kind == io::FileType::session);
  // It came with another file, which would go into another session.
  CHECK(files[0].status == AddStatus::not_alone);
  CHECK_FALSE(files[0].message.isEmpty());
  CHECK(files[1].kind == io::FileType::legacy_session);
  CHECK(files[1].status == AddStatus::unreadable);
  CHECK(files[1].message ==
        QStringLiteral("Sessions of MetOceanViewer 4 can't be opened, but you "
                       "can add their data files themselves."));
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("a session that comes alone is handed on, and is in no list",
          "[app][add_data][session]") {
  const mov::test::ScratchDir dir;
  const std::filesystem::path path = dir / "storm.movs";
  {
    std::ofstream session{path};
    session << R"({"format":"metoceanviewer-session","version":"1.0"})" << '\n';
  }
  Rig rig;
  std::vector<std::filesystem::path> found;
  QObject::connect(
      &rig.add, &mov::app::AddData::sessionFound, &rig.add,
      [&](const std::filesystem::path& file) { found.push_back(file); });
  rig.add.addFiles({url_of(path)});
  rig.drive();
  CHECK(found == std::vector{path});
  CHECK(rig.files().empty());
  CHECK_FALSE(rig.add.dialogOpen());

  // The dialog shows what came before, and stays.
  rig.add.addFiles({url_of(dir.path())});
  REQUIRE(rig.add.dialogOpen());
  rig.add.addFiles({url_of(path)});
  rig.drive();
  CHECK(found.size() == 2);
  CHECK(rig.files().size() == 1);
  CHECK(rig.add.dialogOpen());
}

TEST_CASE("a folder is refused with a message", "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.add.addFiles({url_of(dir.path())});
  REQUIRE(rig.files().size() == 1);
  CHECK(rig.files()[0].status == AddStatus::folder);
  CHECK_FALSE(rig.files()[0].message.isEmpty());
  // At once: nothing is detected.
  CHECK(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("files added while the dialog is open join its list",
          "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.add.addFiles({url_of(dir.path())});  // a folder opens the dialog
  REQUIRE(rig.add.dialogOpen());
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  rig.drive();
  CHECK(rig.add.dialogOpen());
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.files()[1].status == AddStatus::added);
  CHECK(rig.projects.count() == 1);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("Cancel during detection stops the file at once", "[app][add_data]") {
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));

  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds"),
                    fixture_url("io/imeds/mllw_small.imeds")});
  REQUIRE(rig.files().size() == 2);
  CHECK(rig.files()[0].status == AddStatus::queued);
  rig.add.cancel(0);
  CHECK(rig.files()[0].status == AddStatus::cancelled);
  CHECK(rig.add.pendingCount() == 1);
  // A file that ended is not cancelled again.
  rig.add.cancel(0);
  rig.add.cancel(7);
  CHECK(rig.files()[0].status == AddStatus::cancelled);

  *spinner.released = true;
  REQUIRE(mov::test::drive_until(
      [&] { return rig.projects.count() == 1 and rig.files().empty(); }, 30s));
  // Silently: the cancelled file needs no word, and the other was added.
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.projects.layers()[0].name == QStringLiteral("mllw_small.imeds"));
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toast_title(0) == QStringLiteral("Added 1 file"));
}

TEST_CASE("a batch cancelled whole ends with no toast", "[app][add_data]") {
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  rig.add.cancel(0);
  CHECK(rig.files().empty());
  *spinner.released = true;
  REQUIRE(
      mov::test::drive_until([&] { return holding.result.isFinished(); }, 30s));
  CHECK(rig.projects.count() == 0);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("destroying Add data with files under way stops them",
          "[app][add_data]") {
  mov::test::ManualTime time{core::Time{}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  const Display display{time};
  const Spinner spinner;
  const auto holding = queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  {
    AddData add{{.queue = queue,
                 .projects = projects,
                 .toasts = toasts,
                 .timers = time,
                 .clock = time,
                 .display = display.setting,
                 .settings = display.settings}};
    add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  }
  *spinner.released = true;
  REQUIRE(
      mov::test::drive_until([&] { return holding.result.isFinished(); }, 30s));
  CHECK(projects.count() == 0);
}

TEST_CASE("the layers join in the order their files came", "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  // The netCDF file is read on the queue behind the spinner; the IMEDS
  // file, read on the pool, is built first and waits for it.
  rig.add.addFiles(
      {url_of(station_nc(dir)), fixture_url("io/imeds/msl_small.imeds")});
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files().size() == 2 and rig.files()[1].built; }, 30s));
  CHECK(rig.projects.count() == 0);
  CHECK(rig.status_text(1) ==
        QStringLiteral("Waiting for the files before it"));
  *spinner.released = true;
  REQUIRE(mov::test::drive_until(
      [&] { return rig.projects.count() == 2 and rig.settled(); }, 30s));
  const auto& layers = rig.projects.layers();
  const auto slot = [&](std::size_t layer) {
    return std::get<mov::view::PaletteSlot>(
               stations_of(layers[layer])->set().color)
        .index();
  };
  CHECK(stations_of(layers[0])->data()->kind == io::FileType::station_netcdf);
  CHECK(slot(0) == 0);
  CHECK(stations_of(layers[1])->data()->kind == io::FileType::imeds);
  CHECK(slot(1) == 1);
}

TEST_CASE("a file cancelled ahead lets the built ones behind it join",
          "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.add.addFiles(
      {url_of(station_nc(dir)), fixture_url("io/imeds/msl_small.imeds")});
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.files().size() == 2 and rig.files()[1].built; }, 30s));
  rig.add.cancel(0);
  CHECK(rig.projects.count() == 1);
  CHECK(stations_of(rig.projects.layers()[0])->data()->kind ==
        io::FileType::imeds);
  *spinner.released = true;
  REQUIRE(
      mov::test::drive_until([&] { return holding.result.isFinished(); }, 30s));
}

TEST_CASE("IMEDS reads beyond the limit wait, and say so", "[app][add_data]") {
  const mov::test::ScratchDir dir;
  GlobalPool pool{4};
  REQUIRE(AddData::text_read_limit() == 2);
  Rig rig;
  // The pool is busy: the reads admitted cannot end, the third waits.
  pool.hold(4);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 4; }, 30s));
  rig.add.addFiles(imeds_copies(dir, {"a.imeds", "b.imeds", "c.imeds"}));
  // Until the third is detected too: detection runs on the netCDF queue,
  // one file after another, and under load the third can still be in
  // detection (running, "Detecting…") when the second's read is admitted.
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.files().size() == 3 and
               rig.files()[1].status == AddStatus::reading and
               rig.files()[2].kind.has_value() and
               rig.files()[2].status != AddStatus::detecting;
      },
      30s));
  CHECK(rig.running(0));
  CHECK(rig.running(1));
  CHECK(rig.status_text(0) == QStringLiteral("Reading…"));
  CHECK(rig.files()[2].status == AddStatus::queued);
  CHECK_FALSE(rig.running(2));
  CHECK(rig.status_text(2) == QStringLiteral("Waiting"));
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.projects.count() == 3 and rig.settled(); }, 30s));
  CHECK(rig.projects.layers()[2].name == QStringLiteral("c.imeds"));
}

TEST_CASE("Cancel during a running detection drops its result",
          "[app][add_data]") {
  Rig rig;
  rig.on_first(AddStatus::detecting, [&] { rig.add.cancel(0); });
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  // The batch was cancelled whole: it ends with no file and no toast.
  REQUIRE(mov::test::drive_until([&] { return rig.files().empty(); }, 30s));
  CHECK(rig.projects.count() == 0);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("Cancel during an IMEDS read stops it", "[app][add_data]") {
  GlobalPool pool{2};
  Rig rig;
  pool.hold(2);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 2; }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  REQUIRE(mov::test::drive_until(
      [&] {
        return not rig.files().empty() and
               rig.files()[0].status == AddStatus::reading;
      },
      30s));
  rig.add.cancel(0);
  CHECK(rig.files().empty());
  pool.release();
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  CHECK(rig.projects.count() == 0);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("Cancel while the layer is built drops it", "[app][add_data]") {
  GlobalPool pool{1};
  Rig rig;
  // One thread: the read runs, then the hold, and the build waits behind
  // it.
  rig.on_first(AddStatus::reading, [&] { pool.hold(1); });
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  REQUIRE(mov::test::drive_until(
      [&] { return not rig.files().empty() and rig.files()[0].building; },
      30s));
  CHECK(rig.status_text(0) == QStringLiteral("Preparing the layer…"));
  rig.add.cancel(0);
  pool.release();
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("destroying Add data with a read or a build in flight",
          "[app][add_data]") {
  mov::test::ManualTime time{core::Time{}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  const Display display{time};
  SECTION("a read") {
    GlobalPool pool{2};
    pool.hold(2);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 2; }, 30s));
    {
      AddData add{{.queue = queue,
                   .projects = projects,
                   .toasts = toasts,
                   .timers = time,
                   .clock = time,
                   .display = display.setting,
                   .settings = display.settings}};
      add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
      REQUIRE(mov::test::drive_until(
          [&] { return add.files()->files()[0].status == AddStatus::reading; },
          30s));
    }
  }
  SECTION("a build") {
    GlobalPool pool{1};
    {
      AddData add{{.queue = queue,
                   .projects = projects,
                   .toasts = toasts,
                   .timers = time,
                   .clock = time,
                   .display = display.setting,
                   .settings = display.settings}};
      QObject::connect(&add, &AddData::filesChanged, &add, [&] {
        if (pool.holding() == 0 and not add.files()->files().empty() and
            add.files()->files()[0].status == AddStatus::reading) {
          pool.hold(1);
        }
      });
      add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
      REQUIRE(mov::test::drive_until(
          [&] { return add.files()->files()[0].building; }, 30s));
    }
  }
  // The pool's tasks end after the object: their results are dropped.
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  CHECK(projects.count() == 0);
  CHECK(toasts.rowCount({}) == 0);
}

TEST_CASE("a file whose queue stage hangs says it is not responding",
          "[app][add_data]") {
  Rig rig;
  std::vector<QString> seen;
  // Inside the signal: detection runs, as long as the test likes.
  rig.on_first(AddStatus::detecting, [&] {
    rig.time.advance(AddData::not_responding);
    seen.push_back(rig.status_text(0));
    seen.push_back(rig.status_text(1));
    // Cancel stops waiting for it at once; the queue is free only when
    // its task ends.
    rig.add.cancel(0);
    seen.push_back(rig.status_text(0));
    seen.push_back(rig.status_text(1));
  });
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds"),
                    fixture_url("io/imeds/mllw_small.imeds")});
  REQUIRE(mov::test::drive_until(
      [&] { return rig.projects.count() == 1 and rig.files().empty(); }, 30s));
  CHECK(
      seen ==
      std::vector<QString>{
          QStringLiteral("Not responding"),
          QStringLiteral("Waiting for msl_small.imeds, which isn't responding"),
          QStringLiteral("Cancelled"),
          QStringLiteral("Waiting for msl_small.imeds, which isn't responding"),
      });
}

TEST_CASE("a slow silent batch shows its progress, then its done toast",
          "[app][add_data]") {
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds"),
                    fixture_url("io/imeds/mllw_small.imeds")});
  rig.time.advance(AddData::progress_delay - 1ms);
  CHECK(rig.toasts.rowCount({}) == 0);
  rig.time.advance(1ms);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toast_title(0) == QStringLiteral("Reading 2 files…"));
  const auto progress = [&] {
    return rig.toasts.data(rig.toasts.index(0),
                           NotificationListModel::ProgressRole);
  };
  CHECK(progress() == 0.0);
  CHECK(rig.toasts.data(rig.toasts.index(0), NotificationListModel::ActionsRole)
            .toStringList() == QStringList{QStringLiteral("Cancel")});
  *spinner.released = true;
  REQUIRE(mov::test::drive_until([&] { return rig.files().empty(); }, 30s));
  // The same toast, now the done one.
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toast_title(0) == QStringLiteral("Added 2 files"));
  CHECK_FALSE(progress().isValid());
}

TEST_CASE("a progress toast closed by the user stays closed",
          "[app][add_data]") {
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds"),
                    fixture_url("io/imeds/mllw_small.imeds")});
  rig.time.advance(AddData::progress_delay);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  rig.toasts.dismiss(0);
  rig.add.cancel(0);  // the batch moves on
  CHECK(rig.toasts.rowCount({}) == 0);
  *spinner.released = true;
  REQUIRE(mov::test::drive_until([&] { return rig.files().empty(); }, 30s));
  // The done toast comes on its own.
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toast_title(0) == QStringLiteral("Added 1 file"));
}

TEST_CASE("the progress toast's Cancel cancels the batch", "[app][add_data]") {
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  rig.time.advance(AddData::progress_delay);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  rig.toasts.act(0, 0);
  CHECK(rig.files().empty());
  CHECK(rig.toasts.rowCount({}) == 0);
  *spinner.released = true;
  REQUIRE(
      mov::test::drive_until([&] { return holding.result.isFinished(); }, 30s));
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("a batch that needs the dialog takes its progress toast back",
          "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/bad_date.imeds")});
  rig.time.advance(AddData::progress_delay);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  *spinner.released = true;
  REQUIRE(mov::test::drive_until([&] { return rig.add.dialogOpen(); }, 30s));
  CHECK(rig.toasts.rowCount({}) == 0);
  // Not shown again behind the dialog.
  rig.time.advance(AddData::progress_delay);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("a file that ends after the dialog's close is the silent batch's",
          "[app][add_data]") {
  const mov::test::ScratchDir dir;
  Rig rig;
  rig.add.addFiles({url_of(dir.path())});
  REQUIRE(rig.add.dialogOpen());
  const Spinner spinner;
  const auto holding = rig.queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds"),
                    fixture_url("io/imeds/header_tz_cst.imeds")});
  // Done is pressed, and the files end while the dialog's exit runs.
  rig.add.closeDialog();
  CHECK_FALSE(rig.add.dialogOpen());
  REQUIRE(rig.files().size() == 2);
  *spinner.released = true;
  // The file with a warning opens the dialog again, with both files.
  REQUIRE(mov::test::drive_until([&] { return rig.settled(); }, 30s));
  CHECK(rig.add.dialogOpen());
  CHECK(rig.files().size() == 2);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("the file chooser's filters come from the kinds table",
          "[app][add_data]") {
  CHECK(AddData::nameFilters() ==
        QStringList{
            QStringLiteral("Station files (*.nc *.nc4 *.imeds *.txt "
                           "*.dat *.61 *.62 *.71 *.72 *.91 *.csv *.movs)"),
            QStringLiteral("All files (*)")});
}

// ---- Files that need options ----

namespace {

constexpr std::string_view marks_csv = "io/hwm/hwm_header.csv";

/// The layer's marks; the test fails without them.
[[nodiscard]] const mov::app::HwmLayer& its_marks(
    const mov::app::ProjectLayer& layer) {
  const mov::app::HwmLayer* const marks = mov::app::marks_of(layer);
  REQUIRE(marks != nullptr);
  return *marks;
}

}  // namespace

TEST_CASE("a file of marks asks for its unit, and is a layer of marks",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles({fixture_url(marks_csv)});
  rig.drive();
  // The dialog opens on it.
  CHECK(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 0);
  CHECK(rig.add.selected()->row() == 0);
  CHECK(rig.add.selected()->name() == QStringLiteral("hwm_header.csv"));
  CHECK(rig.add.selected()->kind() == QStringLiteral("High-water marks"));
  CHECK(rig.add.selected()->needsOptions());
  CHECK(rig.add.selected()->complete());
  CHECK(rig.add.askingCount() == 1);
  CHECK(rig.add.readyCount() == 1);
  mov::app::HwmOptions& options = *rig.add.marks();
  REQUIRE(options.active());
  // In the user's units, until they say others.
  CHECK(options.unitNames() ==
        QStringList{QStringLiteral("ft"), QStringLiteral("m")});
  CHECK(options.unitIndex() == 1);
  options.chooseUnit(2);
  options.chooseUnit(-1);
  CHECK(options.unitIndex() == 1);
  options.chooseUnit(0);
  CHECK(options.unitIndex() == 0);

  rig.add.add(0);
  CHECK_FALSE(options.active());
  CHECK(rig.add.askingCount() == 0);
  rig.drive();
  REQUIRE(rig.projects.count() == 1);
  const mov::app::HwmLayer& marks = its_marks(rig.projects.layers()[0]);
  const mov::view::HwmContent& content = marks.data()->content;
  CHECK(content.marks.size() == 8);
  CHECK(content.unit == core::MarkUnit::foot);
  CHECK(content.file == "hwm_header.csv");
  CHECK(marks.payload().classes() == core::ErrorClasses::feet_default());
  CHECK(rig.files()[0].status == AddStatus::added);
  // Its header is a warning, which the pane goes on showing.
  CHECK(rig.add.selected()->row() == 0);
  CHECK_FALSE(rig.add.selected()->message().isEmpty());
}

TEST_CASE("marks are asked for in feet where the user reads feet",
          "[app][add_data][options]") {
  Rig rig;
  rig.display.setting.chooseUnits(1);
  REQUIRE(rig.display.setting.units() == core::UnitSystem::english);
  rig.add.addFiles({fixture_url(marks_csv)});
  rig.drive();
  CHECK(rig.add.marks()->unitIndex() == 0);
}

TEST_CASE("the classes of a layer of marks can be given with its file",
          "[app][add_data][options][marks]") {
  const auto metres = [](double v) {
    return core::Length::in(v, core::LengthUnit::meter);
  };
  Rig rig;
  // The user's own for new layers in metres.
  core::ErrorClasses::Breaks breaks{};
  const core::ErrorClasses own = core::ErrorClasses::meters_default();
  std::ranges::copy(own.breaks(), breaks.begin());
  breaks.back() = metres(4);
  const auto kept = core::ErrorClasses::make(breaks).value();
  rig.display.settings.update([&kept](mov::view::UserSettings& settings) {
    settings.preferences.hwm_classes.set(core::MarkUnit::meter, kept);
  });
  rig.add.addFiles(
      {fixture_url(marks_csv), fixture_url("io/hwm/hwm_dry_marks.csv")});
  rig.drive();
  mov::app::SelectedFile& selected = *rig.add.selected();
  mov::app::HwmOptions& options = *rig.add.marks();
  mov::app::HwmBreaks& limits = *options.limits();
  REQUIRE(selected.row() == 0);
  CHECK(limits.unit() == QStringLiteral("m"));
  CHECK(limits.texts().back() == QStringLiteral("4"));

  SECTION("as they are typed") {
    limits.type(6, QStringLiteral("3"));
    // The other file has its own.
    selected.choose(1);
    CHECK(limits.texts().back() == QStringLiteral("4"));
    selected.choose(0);
    CHECK(limits.texts().back() == QStringLiteral("3"));
    rig.add.addAll();
    rig.drive();
    REQUIRE(rig.projects.count() == 2);
    const auto last = [&rig](std::size_t layer) {
      const core::ErrorClasses& classes =
          its_marks(rig.projects.layers()[layer]).payload().classes();
      return classes.breaks().back();
    };
    CHECK(last(0) == metres(3));
    CHECK(last(1) == metres(4));
  }
  SECTION("another unit enters its own") {
    limits.type(6, QStringLiteral("3"));
    options.chooseUnit(0);
    CHECK(limits.unit() == QStringLiteral("ft"));
    CHECK(limits.classes() == core::ErrorClasses::feet_default());
    // The unit it has already changes nothing.
    limits.type(6, QStringLiteral("9"));
    options.chooseUnit(0);
    CHECK(limits.texts().back() == QStringLiteral("9"));
  }
  SECTION("while one cannot be right, the file is not added") {
    limits.type(6, QStringLiteral("high"));
    CHECK(limits.problemAt() == 6);
    CHECK_FALSE(selected.complete());
    CHECK(rig.add.readyCount() == 1);
    rig.add.add(0);
    CHECK(rig.files()[0].status == AddStatus::needs_options);
    CHECK(rig.status_text(0) == QStringLiteral("Check the options"));
    // The other is not wrong, and what is typed stays with its file.
    selected.choose(1);
    CHECK(selected.complete());
    CHECK(limits.problemAt() == -1);
    CHECK(limits.classes() == kept);
    selected.choose(0);
    CHECK(limits.texts().back() == QStringLiteral("high"));
    CHECK(limits.problemAt() == 6);
    // Nor is one added with the rest.
    rig.add.addAll();
    rig.drive();
    CHECK(rig.projects.count() == 1);
    CHECK(rig.files()[0].status == AddStatus::needs_options);
    CHECK(limits.texts().back() == QStringLiteral("high"));
  }
  SECTION("to go through the files changes none of them") {
    const auto before = rig.files()[0].form;
    selected.choose(1);
    selected.choose(0);
    CHECK(rig.files()[0].form == before);
  }
  SECTION("Reset enters the app's own") {
    limits.reset();
    rig.add.add(0);
    rig.drive();
    REQUIRE(rig.projects.count() == 1);
    CHECK(its_marks(rig.projects.layers()[0]).payload().classes() ==
          core::ErrorClasses::meters_default());
  }
}

TEST_CASE("a file that needs options holds no other back",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles(
      {fixture_url(marks_csv), fixture_url("io/imeds/msl_small.imeds")});
  rig.drive();
  // The second is on the map while the first waits, and shows first.
  REQUIRE(rig.projects.count() == 1);
  CHECK(rig.projects.layers()[0].name == QStringLiteral("msl_small.imeds"));
  CHECK(rig.add.selected()->row() == 0);
  rig.add.addAll();
  rig.drive();
  REQUIRE(rig.projects.count() == 2);
  CHECK(rig.projects.layers()[1].name == QStringLiteral("hwm_header.csv"));
}

TEST_CASE("the pane goes on to the next file that needs options",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles({fixture_url("io/imeds/bad_date.imeds"),
                    fixture_url(marks_csv),
                    fixture_url("io/hwm/hwm_dry_marks.csv")});
  rig.drive();
  const mov::app::SelectedFile& selected = *rig.add.selected();
  // Before the one that can't be read, which nothing can be done about.
  CHECK(selected.row() == 1);
  rig.add.add(1);
  CHECK(selected.row() == 2);
  rig.add.add(2);
  // With nothing left to ask, it stays with the file added last.
  CHECK(selected.row() == 2);
  rig.drive();
  CHECK(selected.row() == 2);
  CHECK(rig.projects.count() == 2);
}

TEST_CASE("a file the user chose stays in the pane",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles(
      {fixture_url("io/imeds/bad_date.imeds"), fixture_url(marks_csv)});
  rig.drive();
  mov::app::SelectedFile& selected = *rig.add.selected();
  int changes = 0;
  QObject::connect(&selected, &mov::app::SelectedFile::changed,
                   [&changes] { ++changes; });
  selected.choose(0);
  CHECK(selected.row() == 0);
  CHECK(changes == 1);
  CHECK_FALSE(selected.needsOptions());
  CHECK_FALSE(selected.message().isEmpty());
  selected.choose(9);
  selected.choose(-1);
  CHECK(selected.row() == 0);
  // One that comes does not take its place.
  rig.add.addFiles({fixture_url("io/hwm/hwm_dry_marks.csv")});
  rig.drive();
  CHECK(selected.row() == 0);
  // It goes with the dialog.
  rig.add.closeDialog();
  CHECK(selected.row() == -1);
  CHECK(selected.name().isEmpty());
  CHECK_FALSE(selected.running());
}

TEST_CASE("marks that can't be read say why", "[app][add_data][options]") {
  const mov::test::ScratchDir dir;
  {
    std::ofstream marks{dir / "marks.csv"};
    // Past the lines that say what kind of file it is.
    for (int row = 0; row < 20; ++row) {
      marks << "-90.1,29.9,0.5,1.0,1.5\n";
    }
    marks << "-90.3,29.9,0.7,2.5,high\n";
  }
  Rig rig;
  rig.add.addFiles({url_of(dir / "marks.csv")});
  rig.drive();
  REQUIRE(rig.files()[0].status == AddStatus::needs_options);
  rig.add.add(0);
  rig.drive();
  CHECK(rig.files()[0].status == AddStatus::unreadable);
  CHECK_FALSE(rig.add.selected()->message().isEmpty());
  // Its unit is not at fault, so it is not asked again.
  CHECK_FALSE(rig.add.marks()->active());
}

TEST_CASE("Cancel of a file whose options were given goes back to them",
          "[app][add_data][options]") {
  GlobalPool pool{2};
  Rig rig;
  rig.add.addFiles({fixture_url(marks_csv)});
  rig.drive();
  rig.add.marks()->chooseUnit(0);
  pool.hold(2);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 2; }, 30s));
  rig.add.add(0);
  REQUIRE(rig.files()[0].status == AddStatus::reading);
  SECTION("with the dialog open") {
    rig.add.cancel(0);
    CHECK(rig.files()[0].status == AddStatus::needs_options);
    // As it was given.
    CHECK(rig.add.marks()->active());
    CHECK(rig.add.marks()->unitIndex() == 0);
    pool.release();
    rig.add.add(0);
    rig.drive();
    CHECK(rig.projects.count() == 1);
  }
  SECTION("closed, there is no pane to go back to") {
    rig.add.closeDialog();
    rig.add.cancel(0);
    CHECK(rig.files().empty());
    CHECK_FALSE(rig.add.dialogOpen());
    pool.release();
  }
}

TEST_CASE("closing the dialog lets the files that need options go",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles({fixture_url(marks_csv)});
  rig.drive();
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  CHECK(rig.add.askingCount() == 0);
  CHECK_FALSE(rig.add.marks()->active());
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("a file that goes as the pane moves on from it is not read",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles(
      {fixture_url(marks_csv), fixture_url("io/hwm/hwm_dry_marks.csv")});
  rig.drive();
  REQUIRE(rig.add.askingCount() == 2);
  QObject::connect(rig.add.selected(), &mov::app::SelectedFile::changed,
                   &rig.add, [&rig] { rig.add.closeDialog(); });
  rig.add.add(0);
  CHECK(rig.files().empty());
  CHECK(rig.settled());
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("files that go while they are held back are not asked for",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles({fixture_url(marks_csv),
                    fixture_url("io/hwm/hwm_dry_marks.csv"),
                    fixture_url(marks_csv)});
  rig.drive();
  REQUIRE(rig.add.readyCount() == 3);
  QObject::connect(&rig.add, &AddData::filesChanged, &rig.add,
                   [&rig] { rig.add.closeDialog(); });
  rig.add.addAll();  // holds the two that the user has not seen
  CHECK(rig.files().empty());
  CHECK(rig.settled());
  CHECK(rig.projects.count() == 0);
}

TEST_CASE("only a row that needs options is added",
          "[app][add_data][options]") {
  Rig rig;
  rig.add.addFiles({fixture_url("io/imeds/bad_date.imeds")});
  rig.drive();
  rig.add.add(0);
  rig.add.add(-1);
  rig.add.add(1);
  CHECK(rig.settled());
  CHECK(rig.files()[0].status == AddStatus::unreadable);
}
