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
#include <QString>
#include <QUrl>
#include <QVariant>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include "model_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "nc_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AddData;
using mov::app::AddFileListModel;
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

struct Rig {
  mov::test::ManualTime time{core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  AddData add{queue, projects, toasts};

  [[nodiscard]] const std::vector<mov::app::AddFile>& files() {
    return add.files()->files();
  }
  [[nodiscard]] bool settled() const { return add.pendingCount() == 0; }
  [[nodiscard]] QString toast_title(int row) const {
    const auto roles = toasts.roleNames();
    return toasts.data(toasts.index(row), roles.key("title")).toString();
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
  CHECK(layers[0].data->kind == io::FileType::imeds);
  CHECK(layers[1].data->kind == io::FileType::station_netcdf);
  CHECK(layers[0].data->summary.stations == layers[1].data->summary.stations);
  CHECK(layers[0].slot != layers[1].slot);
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
  // The kinds of a later version, with the reason.
  for (const std::size_t later : {2U, 3U, 4U}) {
    CAPTURE(later);
    CHECK(files[later].status == AddStatus::later);
    CHECK_FALSE(files[later].message.isEmpty());
  }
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
  CHECK(rig.add.problemCount() == 8);
  // No toast: the dialog says it.
  CHECK(rig.toasts.rowCount({}) == 0);

  // The model's rows say the same.
  const AddFileListModel& model = *rig.add.files();
  CHECK(model.data(model.index(2), AddFileListModel::StatusRole).toInt() ==
        static_cast<int>(AddFileListModel::Status::Later));
  CHECK(model.data(model.index(0), AddFileListModel::KindRole).toString() ==
        QStringLiteral("IMEDS"));
  CHECK(model.data(model.index(0), AddFileListModel::PendingRole) == false);

  // Closing the dialog lets the files go; the layers stay.
  rig.add.closeDialog();
  CHECK(rig.files().empty());
  CHECK_FALSE(rig.add.dialogOpen());
  CHECK(rig.projects.count() == 2);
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
  Rig rig;
  rig.add.openDialog();
  rig.add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  rig.drive();
  CHECK(rig.add.dialogOpen());
  REQUIRE(rig.files().size() == 1);
  CHECK(rig.files()[0].status == AddStatus::added);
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
  CHECK(rig.projects.layers()[0].data->name ==
        QStringLiteral("mllw_small.imeds"));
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
  const Spinner spinner;
  const auto holding = queue.read(spinner.reader());
  REQUIRE(mov::test::drive_until([&] { return spinner.started->load(); }, 30s));
  {
    AddData add{queue, projects, toasts};
    add.addFiles({fixture_url("io/imeds/msl_small.imeds")});
  }
  *spinner.released = true;
  REQUIRE(
      mov::test::drive_until([&] { return holding.result.isFinished(); }, 30s));
  CHECK(projects.count() == 0);
}
