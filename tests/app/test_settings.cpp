// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Settings in the app (docs/gui-design.md §4.10): the file read and
// written through QSettings, the store, and the writer's debounce, flush,
// failure and quit. Time is a ManualTime; a write's outcome comes back
// through the event loop, which only drive_until turns.

#include <QFileInfo>
#include <QFuture>
#include <QObject>
#include <QSettings>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <tuple>
#include <variant>
#include <vector>

#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::SettingsFileFault;
using mov::app::SettingsStore;
using mov::app::SettingsWriteError;
using mov::app::SettingsWriter;
using mov::view::UserSettings;

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

UserSettings with_updates(bool enabled) {
  return UserSettings{.preferences = {.updates_enabled = enabled},
                      .remembered = {}};
}

/// What the file holds for updates/enabled, read the way main() reads it.
std::optional<bool> stored_updates(const std::filesystem::path& file) {
  const auto read = mov::app::read_settings_file(file);
  if (read.parsed.problems.empty()) {
    return read.parsed.settings.preferences.updates_enabled;
  }
  return std::nullopt;
}

void write_text(const std::filesystem::path& file, const char* text) {
  std::ofstream out{file, std::ios::binary};
  out << text;
}

/// A file that cannot be written: its directory is a regular file.
std::filesystem::path unwritable(const mov::test::ScratchDir& dir) {
  write_text(dir / "not-a-dir", "x");
  return dir / "not-a-dir" / "settings.ini";
}

template <class T>
T finished(QFuture<T> future) {
  REQUIRE(mov::test::drive_until([&] { return future.isFinished(); }, 30s));
  REQUIRE(not future.isCanceled());
  return mov::providers::take_finished(future);
}

}  // namespace

TEST_CASE("a missing settings file is a first run: defaults, no error",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto read = mov::app::read_settings_file(dir / "settings.ini");
  CHECK(not read.error);
  CHECK(read.parsed.settings == UserSettings{});
  REQUIRE(read.parsed.problems.size() == 1);
  CHECK(not mov::view::worth_telling(read.parsed.problems[0]));
}

TEST_CASE("the settings file round-trips through QSettings",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  REQUIRE(mov::app::write_settings_file(
      file, mov::view::serialize_user_settings(with_updates(false))));
  const auto read = mov::app::read_settings_file(file);
  CHECK(not read.error);
  CHECK(read.parsed.settings == with_updates(false));
  CHECK(read.parsed.problems.empty());
}

TEST_CASE("a write keeps the keys it does not name", "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[future]\nfeature=on\n[updates]\nenabled=true\n");
  REQUIRE(mov::app::write_settings_file(
      file, mov::view::serialize_user_settings(with_updates(false))));
  const QSettings settings{QFileInfo{file}.filePath(), QSettings::IniFormat};
  CHECK(settings.value(QStringLiteral("future/feature")).toString() == "on");
  CHECK(settings.value(QStringLiteral("updates/enabled")).toString() ==
        "false");
}

TEST_CASE("a bad stored value takes its default and is a problem to tell",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates]\nenabled=sometimes\n");
  const auto read = mov::app::read_settings_file(file);
  CHECK(not read.error);
  CHECK(read.parsed.settings == UserSettings{});
  REQUIRE(read.parsed.problems.size() == 1);
  CHECK(mov::view::worth_telling(read.parsed.problems[0]));
}

TEST_CASE("an unquoted value with commas reads back as written",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates]\nenabled=true,false\n");
  const auto read = mov::app::read_settings_file(file);
  REQUIRE(read.parsed.problems.size() == 1);
  const auto& rejected =
      std::get<mov::view::SettingRejected>(read.parsed.problems[0].what);
  CHECK(rejected.value == "true,false");
}

TEST_CASE("an unwritable settings file is an access error", "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = unwritable(dir);
  const auto written = mov::app::write_settings_file(
      file, mov::view::serialize_user_settings(UserSettings{}));
  REQUIRE(not written);
  CHECK(written.error() ==
        SettingsWriteError{.cause = SettingsFileFault::access, .file = file});
}

TEST_CASE("the store notifies once per change, never for the same values",
          "[app][settings]") {
  SettingsStore store{UserSettings{}};
  int changes = 0;
  QObject::connect(&store, &SettingsStore::changed, [&] { ++changes; });
  store.set(UserSettings{});
  CHECK(changes == 0);
  store.update([](UserSettings& s) { s.preferences.updates_enabled = false; });
  CHECK(changes == 1);
  CHECK(store.current() == with_updates(false));
  store.update([](UserSettings& s) { s.preferences.updates_enabled = false; });
  CHECK(changes == 1);
}

TEST_CASE("the writer saves a change after a quiet period, the last one",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  const SettingsWriter writer{store, time, file};

  store.set(with_updates(false));
  time.advance(499ms);
  store.set(with_updates(true));
  store.set(with_updates(false));  // the last change wins
  time.advance(499ms);
  CHECK(not std::filesystem::exists(file));  // still quiet: nothing posted
  time.advance(1ms);
  CHECK(mov::test::drive_until([&] { return stored_updates(file) == false; },
                               30s));
  CHECK(time.active_timers() == 0);
}

TEST_CASE("flush writes now and says it landed", "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  SettingsWriter writer{store, time, file};
  store.set(with_updates(false));
  CHECK(time.active_timers() == 1);
  const SettingsWriter::Written written = finished(writer.flush());
  CHECK(written);
  CHECK(time.active_timers() == 0);  // the debounce is covered
  CHECK(stored_updates(file) == false);
}

TEST_CASE("a failed write is reported once per session", "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = unwritable(dir);
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  SettingsWriter writer{store, time, file};
  std::vector<SettingsWriteError> reported;
  QObject::connect(&writer, &SettingsWriter::writeFailed,
                   [&](const SettingsWriteError& e) { reported.push_back(e); });

  const SettingsWriter::Written first = finished(writer.flush());
  REQUIRE(not first);
  CHECK(first.error().cause ==
        std::variant<SettingsFileFault, mov::fetch::Thrown>{
            SettingsFileFault::access});
  // A debounced write fails too, and is not reported again.
  store.set(with_updates(false));
  time.advance(SettingsWriter::default_quiet);
  const SettingsWriter::Written second = finished(writer.flush());
  CHECK(not second);
  CHECK(reported.size() == 1);
}

TEST_CASE("quitting saves a change the debounce still held",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  {
    const SettingsWriter writer{store, time, file};
    store.set(with_updates(false));
  }  // the final snapshot, run by the queue's join: no event loop needed
  CHECK(stored_updates(file) == false);
}

TEST_CASE("quitting writes the latest snapshot over a queued one",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  {
    SettingsWriter writer{store, time, file};
    store.set(with_updates(false));
    std::ignore = writer.flush();  // queued, maybe dropped by clear()
    store.set(with_updates(true));
    store.set(with_updates(false));
    store.set(with_updates(true));
  }
  CHECK(stored_updates(file) == true);
}

TEST_CASE("quitting after a failed write tries once more", "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = unwritable(dir);
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  {
    SettingsWriter writer{store, time, file};
    store.set(with_updates(false));
    REQUIRE(not finished(writer.flush()));
    // The cause goes away before the quit.
    std::filesystem::remove(file.parent_path());
    std::filesystem::create_directory(file.parent_path());
  }
  CHECK(stored_updates(file) == false);
}

TEST_CASE("quitting with nothing changed leaves the file alone",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates]\nenabled=later\n");  // a value it rejects
  mov::test::ManualTime time{start};
  SettingsStore store{mov::app::read_settings_file(file).parsed.settings};
  {
    const SettingsWriter writer{store, time, file};
  }
  const QSettings settings{QFileInfo{file}.filePath(), QSettings::IniFormat};
  CHECK(settings.value(QStringLiteral("updates/enabled")).toString() ==
        "later");
}
