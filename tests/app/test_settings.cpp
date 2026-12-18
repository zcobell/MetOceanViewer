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
#include <QtCore/QtGlobal>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_toasts.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/toast.hpp"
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
  return UserSettings{
      .preferences = {.theme = mov::view::ThemePreference::system,
                      .updates_enabled = enabled,
                      .display = {}},
      .remembered = {}};
}

/// What the file holds for updates/enabled, read the way main() reads it;
/// nullopt unless the read is clean.
std::optional<bool> stored_updates(const std::filesystem::path& file) {
  const auto read = mov::app::read_settings_file(file);
  if (read.report.clean()) {
    return read.settings.preferences.updates_enabled;
  }
  return std::nullopt;
}

void write_text(const std::filesystem::path& file, const char* text) {
  std::ofstream out{file, std::ios::binary};
  out << text;
}

std::string read_text(const std::filesystem::path& file) {
  std::ifstream in{file, std::ios::binary};
  return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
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

/// A writer over a store in a scratch directory, on manual time. The
/// writer is made by start(), once the case has chosen `file`; quit()
/// destroys it, which runs the final write.
class WriterFixture {
 protected:
  mov::test::ScratchDir dir;
  std::filesystem::path file = dir / "settings.ini";
  mov::test::ManualTime time{start};
  SettingsStore store{UserSettings{}};
  std::optional<SettingsWriter> writer;

  /// `confirmed` defaults to a first run's: the file holds the defaults
  /// as far as the writer knows.
  SettingsWriter& start_writer(
      std::optional<UserSettings> confirmed = UserSettings{}) {
    return writer.emplace(store, time, file, confirmed);
  }
  void quit() { writer.reset(); }
};

/// The warnings logged while it lives (qInstallMessageHandler).
class LoggedWarnings {
 public:
  LoggedWarnings() : previous_{qInstallMessageHandler(&capture)} {
    const std::scoped_lock lock{mutex()};
    lines().clear();
  }
  LoggedWarnings(const LoggedWarnings&) = delete;
  LoggedWarnings& operator=(const LoggedWarnings&) = delete;
  LoggedWarnings(LoggedWarnings&&) = delete;
  LoggedWarnings& operator=(LoggedWarnings&&) = delete;
  ~LoggedWarnings() { qInstallMessageHandler(previous_); }

  [[nodiscard]] static std::vector<std::string> seen() {
    const std::scoped_lock lock{mutex()};
    return lines();
  }

 private:
  static void capture(QtMsgType /*type*/, const QMessageLogContext& /*ctx*/,
                      const QString& message) {
    const std::scoped_lock lock{mutex()};
    lines().push_back(message.toStdString());
  }
  static std::mutex& mutex() {
    static std::mutex m;
    return m;
  }
  static std::vector<std::string>& lines() {
    static std::vector<std::string> l;
    return l;
  }
  QtMessageHandler previous_;
};

}  // namespace

// ---- the file ---------------------------------------------------------------

TEST_CASE("a missing settings file is a first run: defaults, nothing to tell",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto read = mov::app::read_settings_file(dir / "settings.ini");
  CHECK(read.report.clean());
  CHECK(read.settings == UserSettings{});
}

TEST_CASE("the settings file round-trips through QSettings",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  REQUIRE(mov::app::write_settings_file(
      file, mov::view::serialize_user_settings(with_updates(false))));
  const auto read = mov::app::read_settings_file(file);
  CHECK(read.report.clean());
  CHECK(read.settings == with_updates(false));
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

TEST_CASE("a rejected stored value takes its default and is reported",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates]\nenabled=sometimes\n");
  const auto read = mov::app::read_settings_file(file);
  CHECK(not read.report.error);
  CHECK(read.settings == UserSettings{});
  CHECK(read.report.rejected ==
        std::vector{mov::view::SettingProblem{
            .key = "updates/enabled",
            .value = "sometimes",
            .fault = mov::view::ValueFault::unreadable}});
}

TEST_CASE("an unquoted value with commas reads back as written",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates]\nenabled=true,false\n");
  const auto read = mov::app::read_settings_file(file);
  REQUIRE(read.report.rejected.size() == 1);
  CHECK(read.report.rejected[0].value == "true,false");
}

TEST_CASE("a file QSettings cannot parse is a format error",
          "[app][settings]") {
  const mov::test::ScratchDir dir;
  const auto file = dir / "settings.ini";
  write_text(file, "[updates\nenabled=false\n");
  const auto read = mov::app::read_settings_file(file);
  CHECK(read.report.error ==
        mov::app::SettingsReadError{.fault = SettingsFileFault::format,
                                    .file = file});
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

// ---- the store --------------------------------------------------------------

TEST_CASE("the store notifies once per change", "[app][settings]") {
  SettingsStore store{UserSettings{}};
  int changes = 0;
  QObject::connect(&store, &SettingsStore::changed, [&] { ++changes; });
  store.update([](UserSettings& s) { s.preferences.updates_enabled = false; });
  CHECK(changes == 1);
  CHECK(store.current() == with_updates(false));
}

TEST_CASE("the store says nothing when the values do not change",
          "[app][settings]") {
  SettingsStore store{UserSettings{}};
  int changes = 0;
  QObject::connect(&store, &SettingsStore::changed, [&] { ++changes; });
  store.set(UserSettings{});
  store.update([](UserSettings&) {});
  CHECK(changes == 0);
}

// ---- the writer -------------------------------------------------------------

TEST_CASE_METHOD(WriterFixture,
                 "the writer saves a change after a quiet period, the last one",
                 "[app][settings]") {
  start_writer();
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

TEST_CASE_METHOD(WriterFixture, "flush writes now and says it landed",
                 "[app][settings]") {
  SettingsWriter& w = start_writer();
  store.set(with_updates(false));
  CHECK(time.active_timers() == 1);
  const SettingsWriter::Written written = finished(w.flush());
  CHECK(written);
  CHECK(time.active_timers() == 0);  // the debounce is covered
  CHECK(stored_updates(file) == false);
}

TEST_CASE_METHOD(WriterFixture,
                 "a failed background write is reported once per session",
                 "[app][settings]") {
  file = unwritable(dir);
  SettingsWriter& w = start_writer();
  std::vector<SettingsWriteError> reported;
  QObject::connect(&w, &SettingsWriter::writeFailed,
                   [&](const SettingsWriteError& e) { reported.push_back(e); });
  for (const bool value : {false, true}) {
    store.set(with_updates(value));
    time.advance(SettingsWriter::default_quiet);
    REQUIRE(mov::test::drive_until([&] { return not reported.empty(); }, 30s));
  }
  // The second failure came back too (a flush waits behind it), unreported.
  CHECK(not finished(w.flush()));
  CHECK(reported == std::vector{SettingsWriteError{
                        .cause = SettingsFileFault::access, .file = file}});
}

TEST_CASE_METHOD(WriterFixture, "flush returns its failure and reports nothing",
                 "[app][settings]") {
  file = unwritable(dir);
  SettingsWriter& w = start_writer();
  int reported = 0;
  QObject::connect(&w, &SettingsWriter::writeFailed,
                   [&](const SettingsWriteError&) { ++reported; });
  const SettingsWriter::Written written = finished(w.flush());
  REQUIRE(not written);
  CHECK(written.error().cause ==
        std::variant<SettingsFileFault, mov::fetch::Thrown>{
            SettingsFileFault::access});
  CHECK(reported == 0);
}

TEST_CASE_METHOD(WriterFixture, "quitting saves a change the debounce held",
                 "[app][settings]") {
  start_writer();
  store.set(with_updates(false));
  quit();  // the final snapshot, run by the queue's join: no event loop
  CHECK(stored_updates(file) == false);
}

TEST_CASE_METHOD(WriterFixture,
                 "quitting writes the latest snapshot over a queued one",
                 "[app][settings]") {
  SettingsWriter& w = start_writer();
  store.set(with_updates(false));
  std::ignore = w.flush();  // queued, maybe dropped by the shutdown
  store.set(with_updates(true));
  store.set(with_updates(false));
  store.set(with_updates(true));
  quit();
  CHECK(stored_updates(file) == true);
}

TEST_CASE_METHOD(WriterFixture, "quitting after a failed write tries once more",
                 "[app][settings]") {
  file = unwritable(dir);
  SettingsWriter& w = start_writer();
  store.set(with_updates(false));
  REQUIRE(not finished(w.flush()));
  // The cause goes away before the quit.
  std::filesystem::remove(file.parent_path());
  std::filesystem::create_directory(file.parent_path());
  quit();
  CHECK(stored_updates(file) == false);
}

TEST_CASE_METHOD(WriterFixture, "the final write's failure is logged",
                 "[app][settings]") {
  file = unwritable(dir);
  const LoggedWarnings warnings;
  start_writer();
  store.set(with_updates(false));
  quit();
  CHECK(std::ranges::count_if(
            LoggedWarnings::seen(), [](const std::string& line) {
              return line.find("did not land") != std::string::npos;
            }) == 1);
}

TEST_CASE_METHOD(WriterFixture,
                 "quitting with nothing changed leaves a clean file alone",
                 "[app][settings]") {
  // Spaced as QSettings never writes it: any rewrite would show.
  const char* const text = "[updates]\nenabled = false\n[future]\nkey = on\n";
  write_text(file, text);
  const auto read = mov::app::read_settings_file(file);
  REQUIRE(read.report.clean());
  store.set(read.settings);
  start_writer(read.settings);
  quit();
  CHECK(read_text(file) == text);
}

TEST_CASE_METHOD(WriterFixture,
                 "a rejected value is replaced at quit, and told only once",
                 "[app][settings]") {
  write_text(file, "[updates]\nenabled=later\n[future]\nkey=on\n");
  const auto first = mov::app::read_settings_file(file);
  CHECK(mov::app::settings_report_toast(first.report));
  start_writer(std::nullopt);  // the report is not clean
  quit();
  const auto second = mov::app::read_settings_file(file);
  CHECK(second.report.clean());
  CHECK(not mov::app::settings_report_toast(second.report));
  const QSettings settings{QFileInfo{file}.filePath(), QSettings::IniFormat};
  CHECK(settings.value(QStringLiteral("future/key")).toString() == "on");
}

TEST_CASE_METHOD(WriterFixture,
                 "a file with a format error is rewritten at quit, and told "
                 "only once",
                 "[app][settings]") {
  write_text(file, "[updates\nenabled=false\n");
  const auto first = mov::app::read_settings_file(file);
  REQUIRE(first.report.error);
  const auto toast = mov::app::settings_report_toast(first.report);
  CHECK(toast.transform([](const mov::app::Toast& t) { return t.kind; }) ==
        mov::app::Toast::Kind::warning);
  const LoggedWarnings warnings;
  start_writer(std::nullopt);
  quit();
  CHECK(not std::ranges::any_of(LoggedWarnings::seen(), [](const auto& line) {
    return line.find("did not land") != std::string::npos;
  }));  // QSettings writes over a file it could not parse, and says so
  const auto second = mov::app::read_settings_file(file);
  CHECK(second.report.clean());
  CHECK(not mov::app::settings_report_toast(second.report));
}
