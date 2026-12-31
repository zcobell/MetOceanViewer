// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A large drop and Details beside it (docs/gui-design.md §4.9, B2): 50
// IMEDS files of 20 stations × 8,760 hourly values each are added while a
// project station's display (derive_display, what Details runs on the
// pool) is asked for. Reported: the drop's time, and the display's time
// idle and during the drop. Hidden ("[.][benchmark]"); run by name in a
// Release build:
//   mov_app_tests "[benchmark][add_data]"

#include <QFuture>
#include <QFutureWatcher>
#include <QList>
#include <QMetaObject>
#include <QMetaProperty>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimeZone>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "fake_range.hpp"
#include "legacy_session_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/import_report.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/settings.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr int files = 50;
constexpr int stations = 20;
constexpr int hours = 8760;

/// An IMEDS file of `stations` × `hours` hourly values.
void write_imeds(const std::filesystem::path& path, int seed) {
  std::ofstream out{path};
  out << "% IMEDS generic format - Water Level\n"
         "% year month day hour min sec watlev(m)\n"
         "BENCH    UTC    MSL\n";
  for (int s = 0; s < stations; ++s) {
    out << std::format("STA_{}_{} {:.4f} {:.4f}\n", seed, s, 30.0 + (0.1 * s),
                       -80.0 - (0.1 * seed));
    for (int h = 0; h < hours; ++h) {
      const int day = h / 24;
      // 2015 is not a leap year: day 0 to 364.
      const auto date = std::chrono::year_month_day{
          std::chrono::sys_days{std::chrono::year{2015} / 1 / 1} +
          std::chrono::days{day}};
      out << std::format("{} {:02} {:02} {:02} 00 00 {:.3f}\n",
                         static_cast<int>(date.year()),
                         static_cast<unsigned>(date.month()),
                         static_cast<unsigned>(date.day()), h % 24,
                         0.5 + (0.001 * ((h * 7 + s) % 1000)));
    }
  }
}

/// derive_display of `layer`'s first station on the global pool, as
/// Details runs it; its time from the ask to the result on this thread.
[[nodiscard]] Clock::duration display_time(
    const mov::app::ProjectLayer& layer) {
  const auto asked = Clock::now();
  const QFuture<std::size_t> shown = QtConcurrent::run(
      QThreadPool::globalInstance(), [data = stations_of(layer)->data()] {
        const mov::app::Displayed made = mov::app::derive_display(
            {.source = mov::test::app::series_as_read(data, 0),
             .inputs = {.units = mov::core::UnitSystem::metric,
                        .column = std::nullopt}},
            {.owner =
                 mov::view::ProjectStationRef{.layer = mov::view::LayerId{1},
                                              .station = 0},
             .requested = {},
             .zone = QTimeZone::utc(),
             .now = {}});
        return made.series().series.size();
      });
  // Stamped when the result reaches this thread's loop, not when the
  // drive's 10 ms check sees it.
  std::optional<Clock::time_point> arrived;
  QFutureWatcher<std::size_t> watcher;
  QObject::connect(&watcher, &QFutureWatcherBase::finished, &watcher,
                   [&arrived] { arrived = Clock::now(); });
  watcher.setFuture(shown);
  REQUIRE(mov::test::drive_until([&] { return arrived.has_value(); }, 120s));
  return arrived.value_or(asked) - asked;
}

[[nodiscard]] double ms(Clock::duration d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

}  // namespace

TEST_CASE("Add data: a 50-file drop beside a Details display",
          "[.][benchmark][add_data]") {
  const mov::test::ScratchDir dir;
  QList<QUrl> urls;
  for (int f = 0; f < files; ++f) {
    const auto path = dir / std::format("bench_{:02}.imeds", f);
    write_imeds(path, f);
    urls.push_back(
        QUrl::fromLocalFile(QString::fromStdU16String(path.u16string())));
  }
  mov::test::ManualTime time{mov::core::Time{}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  mov::app::QtTimerSource timers;
  const mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::DisplaySetting display{settings, zones, time};
  mov::test::app::FakeRange range{time, display};
  mov::app::AddData add{{.queue = queue,
                         .projects = projects,
                         .toasts = toasts,
                         .timers = timers,
                         .clock = time,
                         .display = display,
                         .settings = settings,
                         .range = range}};

  // The layer the selection is of.
  add.addFiles({urls.front()});
  REQUIRE(
      mov::test::drive_until([&] { return add.pendingCount() == 0; }, 120s));
  REQUIRE(projects.count() == 1);
  const mov::app::ProjectLayer selected = projects.layers().front();
  const auto idle = display_time(selected);

  const auto dropped = Clock::now();
  add.addFiles(urls.mid(1));
  // A selection made while the drop is read.
  REQUIRE(mov::test::drive_until([&] { return add.pendingCount() < files - 1; },
                                 120s));
  const auto busy = display_time(selected);
  REQUIRE(
      mov::test::drive_until([&] { return add.pendingCount() == 0; }, 600s));
  const auto drop = Clock::now() - dropped;
  REQUIRE(projects.count() == files);

  WARN(std::format(
      "{} threads, {} IMEDS reads at once; a {}-file drop ({} stations × {} "
      "values each): {:.0f} ms; Details' display idle {:.1f} ms, during the "
      "drop {:.1f} ms",
      QThreadPool::globalInstance()->maxThreadCount(),
      mov::app::AddData::text_read_limit(), files - 1, stations, hours,
      ms(drop), ms(idle), ms(busy)));
}

TEST_CASE("Add data: a key typed in one of 100 files of a run",
          "[.][benchmark][add_data]") {
  constexpr int run_files = 100;
  const mov::test::ScratchDir dir;
  QList<QUrl> urls;
  for (int f = 0; f < run_files; ++f) {
    const auto path = dir / std::format("run_{:03}_fort.62", f);
    std::filesystem::copy_file(mov::test::fixture("io/adcirc/legacy/fort.62"),
                               path);
    urls.push_back(
        QUrl::fromLocalFile(QString::fromStdU16String(path.u16string())));
  }
  mov::test::ManualTime time{mov::core::Time{}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  const mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::DisplaySetting display{settings, zones, time};
  mov::test::app::FakeRange range{time, display};
  mov::app::AddData add{{.queue = queue,
                         .projects = projects,
                         .toasts = toasts,
                         .timers = time,
                         .clock = time,
                         .display = display,
                         .settings = settings,
                         .range = range}};
  mov::app::RunOptions& run = *add.run();
  add.addFiles(urls);
  REQUIRE(
      mov::test::drive_until([&] { return add.pendingCount() == 0; }, 120s));
  REQUIRE(add.askingCount() == run_files);

  // As the pane's bindings do: every property is read when one has changed.
  int changes = 0;
  QObject::connect(&run, &mov::app::RunOptions::changed, &run, [&] {
    ++changes;
    const QMetaObject& meta = *run.metaObject();
    for (int p = meta.propertyOffset(); p < meta.propertyCount(); ++p) {
      static_cast<void>(meta.property(p).read(&run));
    }
  });
  const auto typed = [&](const char* text) {
    const auto start = Clock::now();
    run.setStartDate(QString::fromLatin1(text));
    return Clock::now() - start;
  };
  constexpr std::array keys{"S",          "Se",         "Sep",      "Sep ",
                            "Sep 5",      "Sep 5,",     "Sep 5, 2", "Sep 5, 20",
                            "Sep 5, 200", "Sep 5, 2004"};
  std::array<double, keys.size()> spent{};
  std::ranges::transform(keys, spent.begin(),
                         [&](const char* text) { return ms(typed(text)); });
  std::ranges::sort(spent);
  WARN(std::format(
      "a key with {} files of a run: median {:.2f} ms, longest {:.2f} ms, {} "
      "changes for {} keys",
      run_files, spent[spent.size() / 2], spent.back(), changes, keys.size()));
}

TEST_CASE("Add data: a session of MetOceanViewer 4 with 10,000 rows",
          "[.][benchmark][add_data]") {
  constexpr std::size_t rows = 10'000;
  const mov::test::ScratchDir dir;
  // Every row has a fault of its own, and no file is there.
  const auto of_rows = [](const auto& value) {
    return std::vector(rows, value);
  };
  mov::test::ncgen::SessionNc session;
  session.files.clear();
  for (std::size_t row = 0; row < rows; ++row) {
    session.files.push_back(std::format("gone/{}/fort.61", row));
  }
  session.names = of_rows(std::string{"Run"});
  session.colors = of_rows(std::string{"no color"});
  session.kinds = of_rows(4.0);
  session.cold_starts = of_rows(std::string{"no start"});
  session.station_files = of_rows(std::string{});
  session.x_shifts = of_rows(0.0);
  session.y_shifts = of_rows(0.0);
  session.multipliers = of_rows(1.0);
  session.shown = of_rows(1.0);
  session.epsg = of_rows(4326.0);
  session.dflow_variables = of_rows(std::string{});
  session.layers = of_rows(1.0);
  session.line_styles = of_rows(1.0);
  mov::test::ncgen::make_session_nc(dir / "large.mvs", session);

  const auto reading = Clock::now();
  const auto found = mov::app::find_legacy_session(dir / "large.mvs", {});
  const auto read = Clock::now() - reading;
  REQUIRE(found.has_value());
  const auto telling = Clock::now();
  const mov::app::ImportReport report = mov::app::import_words::report(*found);
  const auto told = Clock::now() - telling;
  CHECK(report.warning_count() >= 2 * rows);

  mov::test::ManualTime time{mov::core::Time{}};
  mov::app::NetcdfQueue queue;
  mov::app::ProjectLayerListModel projects;
  mov::app::NotificationListModel toasts{time};
  const mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::DisplaySetting display{settings, zones, time};
  mov::test::app::FakeRange range{time, display};
  mov::app::AddData add{{.queue = queue,
                         .projects = projects,
                         .toasts = toasts,
                         .timers = time,
                         .clock = time,
                         .display = display,
                         .settings = settings,
                         .range = range}};
  // As the dialog does.
  int counted = 0;
  QObject::connect(&add, &mov::app::AddData::filesChanged, &add, [&] {
    counted += add.pendingCount() + add.askingCount() + add.readyCount() +
               add.addedCount() + add.problemCount();
  });
  // The longest time that this thread does not answer.
  auto last = Clock::now();
  auto longest = Clock::duration::zero();
  const auto turn = [&] {
    longest = std::max(longest, Clock::now() - last);
    last = Clock::now();
  };
  add.addFiles({QUrl::fromLocalFile(
      QString::fromStdU16String((dir / "large.mvs").u16string()))});
  REQUIRE(mov::test::drive_until(
      [&] {
        turn();
        return add.pendingCount() == 0;
      },
      600s));
  turn();
  REQUIRE(add.files()->files().size() == rows + 1);
  const auto listed = std::exchange(longest, Clock::duration::zero());
  add.lookInFolder(
      QUrl::fromLocalFile(QString::fromStdString(dir.path().string())));
  REQUIRE(mov::test::drive_until(
      [&] {
        turn();
        return add.pendingCount() == 0;
      },
      600s));
  turn();
  WARN(std::format(
      "a session of {} rows: read and looked for {:.0f} ms, its report {:.0f} "
      "ms, both on a worker; the longest turn of the GUI thread {:.0f} ms as "
      "the files are listed, {:.0f} ms as they are looked for in a folder",
      rows, ms(read), ms(told), ms(listed), ms(longest)));
}
