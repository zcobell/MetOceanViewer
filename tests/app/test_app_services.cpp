// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// AppServices (mov/app/app_services.hpp; docs/gui-design.md §4.1, §3.4):
// what it hands out, and its teardown with work in flight: a fetch whose
// exchange never answers (kept with its progress, as SelectionFetch will), a
// netCDF read that runs until stopped, and a settings change the debounce
// still holds. Run under ASan (the asan-qt preset) this is the lifetime
// test: nothing may run, or touch freed memory, after the services go.

#include <QFileInfo>
#include <QFuture>
#include <QObject>
#include <QStandardPaths>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>

#include "mov/app/app_services.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/progress.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::AppServices;
using mov::app::AppServicesOptions;
using mov::providers::CoopsValue;
using mov::providers::Network;
using mov::providers::Result;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
namespace cc = mov::core::coops;
namespace core = mov::core;

/// Options in `dir` with a FakeTransport that never answers; `log` gets
/// its log.
AppServicesOptions hanging_options(const mov::test::ScratchDir& dir,
                                   std::shared_ptr<FakeLog>& log) {
  AppServicesOptions options = AppServicesOptions::in_directory(dir.path());
  options.transport = [&log] {
    auto transport = std::make_unique<FakeTransport>(
        [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
    log = transport->log();
    return transport;
  };
  return options;
}

cc::Request ten_days() {
  using mov::test::providers::at;
  using mov::test::providers::span;
  using mov::test::providers::station;
  const core::Time begin = at(std::chrono::year{2026} / 10 / 1);
  return {.station = station<core::provider::Coops>("8729840"),
          .range = span(begin, begin + std::chrono::days{10}),
          .product = cc::WaterLevel{
              .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
              .datum = cc::Datum::msl}};
}

}  // namespace

TEST_CASE("AppServices hands out its services", "[app][services]") {
  const mov::test::ScratchDir dir;
  std::shared_ptr<FakeLog> log;
  AppServices services{hanging_options(dir, log)};
  REQUIRE(log != nullptr);  // the transport was made, once
  const auto before = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
  CHECK(services.clock().now() - before < 1h);
  const auto timer = services.timer_source().make_timer([] {});
  CHECK_FALSE(timer->active());
  // A first run: the defaults, nothing to tell.
  CHECK(services.settings_report().clean());
  CHECK(services.settings_store().current() == mov::view::UserSettings{});
  // The Network's clock is the app's (one "now", §4.11).
  CHECK(services.network().options().clock_start.has_value());
  CHECK(services.catalogs().cache_path<core::provider::Coops>().parent_path() ==
        dir / "stations");
  // One of each data provider: every fetch's references are to the same
  // ones.
  const mov::providers::DataProviderRefs refs = services.data_providers();
  const mov::providers::DataProviderRefs again = services.data_providers();
  CHECK(&mov::providers::provider<mov::providers::UsgsProvider>(refs) ==
        &mov::providers::provider<mov::providers::UsgsProvider>(again));
  CHECK(&mov::providers::provider<mov::providers::NdbcProvider>(refs) ==
        &mov::providers::provider<mov::providers::NdbcProvider>(again));
}

TEST_CASE("AppServices' clocks start where they are told to",
          "[app][services]") {
  const mov::test::ScratchDir dir;
  std::shared_ptr<FakeLog> log;
  AppServicesOptions options = hanging_options(dir, log);
  CHECK_FALSE(options.clock_start.has_value());
  const core::Time start =
      mov::test::providers::at(std::chrono::year{2020} / 2 / 29, 12h);
  options.clock_start = start;
  AppServices services{std::move(options)};
  CHECK(services.clock().now() >= start);
  CHECK(services.clock().now() < start + 1h);
  const core::Time network =
      mov::test::must(services.network().options().clock_start);
  CHECK(network >= start);
  CHECK(network < start + 1h);
}

TEST_CASE("the user's options name an INI file, a cache and a transport",
          "[app][services]") {
  const AppServicesOptions user = AppServicesOptions::for_user();
  CHECK(user.settings_file.filename() == "settings.ini");
  CHECK(user.settings_file.parent_path() ==
        QFileInfo{
            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)}
            .filesystemFilePath());
  CHECK(user.catalog_cache_dir.is_absolute());
  CHECK(user.map_cache_dir == QFileInfo{QStandardPaths::writableLocation(
                                            QStandardPaths::CacheLocation)}
                                      .filesystemFilePath() /
                                  "map");
  REQUIRE(user.transport);
  CHECK(user.transport() != nullptr);
  // The platform's keychain (made, never asked here), else app-local data.
  CHECK(user.secrets.keychain != nullptr);
  CHECK(user.secrets.fallback_dir ==
        QFileInfo{QStandardPaths::writableLocation(
                      QStandardPaths::AppLocalDataLocation)}
            .filesystemFilePath());

  const mov::test::ScratchDir dir;
  const AppServicesOptions scratch =
      AppServicesOptions::in_directory(dir.path());
  CHECK(scratch.settings_file == dir / "settings.ini");
  CHECK(scratch.catalog_cache_dir == dir / "stations");
  CHECK(scratch.map_cache_dir == dir / "map");
  REQUIRE(scratch.transport);
  CHECK(scratch.transport() != nullptr);
  CHECK(scratch.secrets.fallback_dir == dir / "secrets");
}

TEST_CASE("AppServices' secrets: the stored USGS key reaches its Network",
          "[app][services][secrets]") {
  const mov::test::ScratchDir dir;
  AppServicesOptions options = AppServicesOptions::in_directory(dir.path());
  std::shared_ptr<FakeLog> log;
  options.transport = [&log] {
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&) {
      return FakeResponse{.what = mov::test::providers::FakeAnswer{
                              .status = 404, .body = "{}"}};
    });
    log = transport->log();
    return transport;
  };
  AppServices services{std::move(options)};
  // in_directory's store uses no keychain: the key goes to a file in `dir`.
  const auto written = mov::test::drive(
      services.secrets()
          .write_usgs_key(
              mov::providers::ApiKey::make("k3y-in-services").value())
          .result,
      10s);
  REQUIRE(written.has_value());
  REQUIRE(written->has_value());
  CHECK((*written)->storage == mov::app::SecretStorage::file);
  CHECK(services.secrets().fallback_dir() == dir / "secrets");
  CHECK(mov::test::read_bytes(dir / "secrets" / "usgs-api-key") ==
        "k3y-in-services\n");

  QObject context;
  mov::providers::Network& network = services.network();
  const auto ended = mov::test::drive(
      mov::app::load_usgs_key(services.secrets(), services.timer_source(),
                              context, 5s,
                              [&network](mov::providers::ApiKey key) {
                                network.set_usgs_key(std::move(key));
                              })
          .ended,
      10s);
  REQUIRE(ended.has_value());
  CHECK(std::holds_alternative<mov::app::UsgsKeyFound>(*ended));
  REQUIRE(mov::test::providers::finish(
      mov::providers::provider<mov::providers::UsgsProvider>(
          services.data_providers())
          .series(mov::test::providers::station<core::provider::Usgs>(
              "USGS-01646500"))));
  REQUIRE(log != nullptr);
  REQUIRE(log->requests.size() == 1);
  CHECK(log->requests.front().api_key ==
        mov::providers::ApiKey::make("k3y-in-services").value());
}

TEST_CASE("AppServices reads the settings file it is given",
          "[app][services]") {
  const mov::test::ScratchDir dir;
  REQUIRE(mov::app::write_settings_file(dir / "settings.ini",
                                        {{"updates/enabled", "false"}}));
  std::shared_ptr<FakeLog> log;
  AppServices services{hanging_options(dir, log)};
  CHECK(not services.settings_store().current().preferences.updates_enabled);
  CHECK(services.settings_report().clean());
}

TEST_CASE("AppServices reports the values it rejected", "[app][services]") {
  const mov::test::ScratchDir dir;
  REQUIRE(mov::app::write_settings_file(dir / "settings.ini",
                                        {{"updates/enabled", "sometimes"}}));
  std::shared_ptr<FakeLog> log;
  {
    const AppServices services{hanging_options(dir, log)};
    CHECK(services.settings_report().rejected.size() == 1);
  }
  // The quit replaced the rejected value: the next start has nothing to
  // tell.
  CHECK(mov::app::read_settings_file(dir / "settings.ini").report.clean());
}

TEST_CASE("destroying AppServices with a fetch, a read and a write in flight",
          "[app][services]") {
  const mov::test::ScratchDir dir;
  std::shared_ptr<FakeLog> log;
  // Contexts outlive the services here, the hard case: nothing kept on
  // them may run once the services are gone.
  QObject context;
  bool stage_ran = false;
  int progress_calls = 0;
  int calls_at_teardown = 0;
  std::optional<mov::providers::KeptChain> chain;
  std::optional<QFuture<mov::app::QueuedRead<int>>> read;
  auto read_started = std::make_shared<std::atomic<bool>>(false);
  auto read_stopped = std::make_shared<std::atomic<bool>>(false);
  {
    AppServices services{hanging_options(dir, log)};

    // A fetch: kept with its progress watched, its exchanges hanging.
    chain = mov::providers::keep(
        mov::providers::provider<mov::providers::CoopsProvider>(
            services.data_providers())
            .fetch(ten_days()),
        context, [&](const QFuture<Result<CoopsValue>>&) { stage_ran = true; },
        [&](const mov::fetch::Progress&) { ++progress_calls; });
    REQUIRE(mov::test::drive_until([&] { return log->live > 0; }, 30s));

    // A netCDF read that runs until it is stopped.
    read =
        services.netcdf()
            .read([read_started, read_stopped](const mov::io::ReadContext& ctx)
                      -> std::expected<int, mov::io::Error> {
              *read_started = true;
              while (not ctx.stop.stop_requested()) {
                std::this_thread::yield();
              }
              *read_stopped = true;
              return 0;
            })
            .result;
    REQUIRE(mov::test::drive_until([&] { return read_started->load(); }, 30s));

    // A change the debounce (500 ms of wall time) has not written yet.
    services.settings_store().update([](mov::view::UserSettings& s) {
      s.preferences.updates_enabled = false;
    });
    calls_at_teardown = progress_calls;
  }
  mov::test::flush_deferred_deletes();

  // The fetch: its exchanges aborted, its job gone, its stage never run.
  // No new change either: a job's shutdown does not close its progress
  // feed, it only stops publishing to it.
  CHECK(log->live == 0);
  CHECK(Network::live_jobs() == 0);
  REQUIRE(not mov::test::drive_until(
      [&] { return stage_ran or progress_calls > calls_at_teardown; }, 100ms));
  chain->cancel();  // finished: nothing to cancel, and no hang

  // The read: stopped at its next poll, its future cancelled.
  CHECK(read_stopped->load());
  CHECK(read->isCanceled());

  // The settings: the final snapshot was written by the queue's join.
  const auto stored = mov::app::read_settings_file(dir / "settings.ini");
  CHECK(not stored.settings.preferences.updates_enabled);
}
