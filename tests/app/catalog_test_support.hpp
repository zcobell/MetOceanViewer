// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the catalog layers' tests share (docs/gui-design.md §4.5, §5.2):
// catalogs from text, layers built from them, NDBC's recorded station list
// as a transport's answer, and the services of a refresh over a
// FakeTransport with a ManualTime, a key step the test drives, and an
// AppState over them.

#include <QByteArray>
#include <QPromise>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "fake_tile_cache_clearer.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::test::app {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeResponse;
using mov::test::providers::HttpRequest;

using mov::test::catalog_text;
using mov::test::degrees;
using mov::test::four_coops_stations;

/// The catalog of P in `text`; REQUIREs that it reads.
template <io::CatalogProvider P>
[[nodiscard]] std::shared_ptr<const io::Catalog<P>> catalog_of(
    std::string_view text) {
  auto read = io::parse_station_catalog(
      text, core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* catalog = std::get_if<io::Catalog<P>>(&read->value);
  REQUIRE(catalog != nullptr);
  return std::make_shared<const io::Catalog<P>>(std::move(*catalog));
}

/// The layer of `catalog`, built here (the tests' thread).
template <io::CatalogProvider P>
[[nodiscard]] mov::app::SharedLayer<P> layer_of(
    std::shared_ptr<const io::Catalog<P>> catalog) {
  auto built = mov::app::build_layer<P>(std::move(catalog));
  REQUIRE(built.has_value());
  return *std::move(built);
}

template <io::CatalogProvider P>
[[nodiscard]] view::StationRef ref(std::string_view id) {
  return view::CatalogRef<P>{.id = mov::test::providers::station<P>(id)};
}

/// NDBC's recorded station list (15 stations, 41002 among them).
[[nodiscard]] inline FakeResponse active_stations(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what =
          FakeAnswer{.body = QByteArray::fromStdString(mov::test::read_bytes(
                         mov::test::fixture("io/ndbc/activestations.xml"))),
                     .content_type = "text/xml"}};
}

/// Two NDBC stations generated 2026-10-01: 41002, which the recorded list
/// has, and ZZZZ1, which it does not.
[[nodiscard]] inline std::shared_ptr<const io::NdbcCatalog>
two_ndbc_stations() {
  return catalog_of<Ndbc>(catalog_text(
      "ndbc", "2026-10-01T00:00:00Z",
      R"({"id":"41002","name":"a","lon":-76.3382,"lat":33.3606,"ndbc":{"platform_type":"buoy"}},
{"id":"ZZZZ1","name":"b","lon":-80,"lat":30,"ndbc":{"platform_type":"fixed"}})"));
}

/// The selection-fetch tests' clock: NDBC's realtime2 file and the USGS
/// series cover the day before it.
[[nodiscard]] inline core::Time test_now() {
  return mov::test::providers::at(std::chrono::year{2026} / 10 / 1,
                                  std::chrono::hours{3});
}

/// Pensacola (a gauge with predictions: observed against predicted) and
/// Panama City (prediction-only).
[[nodiscard]] inline std::shared_ptr<const io::CoopsCatalog> coops_stations() {
  return catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}}},
{"id": "8729108", "name": "Panama City", "lon": -85.6669, "lat": 30.1523,
 "coops": {"predictions": "any_interval"}})"));
}

/// 2026-11-15: after every test catalog, within 30 days of none.
[[nodiscard]] inline core::Time mid_november() {
  return mov::test::providers::at(std::chrono::year{2026} / 11 / 15);
}

/// The parts of AppServices a refresh uses, over a FakeTransport whose
/// clock reads `now`, with a ManualTime from `now`.
struct RefreshRig {
  explicit RefreshRig(mov::test::providers::FakeTransport::Script script,
                      core::Time now = mid_november())
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = now})} {}

  mov::test::ScratchDir dir;
  mov::test::ManualTime time;
  mov::test::providers::FakeNetwork fake;
  mov::providers::CatalogStore store{*fake.network, dir / "stations"};
  mov::app::NotificationListModel toasts{time};
  mov::app::StationLayers layers;
  mov::app::CatalogRefresher refresher{store, layers, toasts, time};
};

/// A key step the test drives (mov/app/usgs_key.hpp): it ends when the
/// test says, or never. (A key through the sink: the application's step
/// over a fake keychain, test_catalog_startup.cpp's StoredKey.)
class HeldKeyStep {
 public:
  HeldKeyStep() { promise_->start(); }

  [[nodiscard]] mov::app::UsgsKeyStep step() const {
    return [promise = promise_](const mov::app::UsgsKeySink& /*on_key*/) {
      return promise->future();
    };
  }
  /// The step ends with no key.
  void end() const { promise_->finish(); }
  /// The read fails: the step ends as "no key".
  void fail() const {
    promise_->setException(std::make_exception_ptr(std::runtime_error{"x"}));
    promise_->finish();
  }
  /// The read is cancelled: the step ends as "no key".
  void cancel() const {
    promise_->future().cancel();
    promise_->finish();
  }

 private:
  std::shared_ptr<QPromise<void>> promise_ = std::make_shared<QPromise<void>>();
};

/// An AppState over a RefreshRig's services (its own toasts, layers and
/// refresher are AppState's), as ui's CompositionRoot builds one.
struct AppStateRig {
  explicit AppStateRig(mov::test::providers::FakeTransport::Script script,
                       mov::app::UsgsKeyStep key_step = mov::app::no_usgs_key,
                       core::Time now = mid_november())
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = now})},
        state{std::make_unique<mov::app::AppState>(
            mov::app::AppStateServices{.clock = time,
                                       .timer_source = time,
                                       .chart_timers = time,
                                       .zones = zones,
                                       .settings_report = report,
                                       .settings_store = settings,
                                       .settings_writer = writer,
                                       .catalogs = store,
                                       .map_cache_dir = map_cache_dir,
                                       .tile_cache_clearer = clearer,
                                       .network = *fake.network,
                                       .providers = providers.refs(),
                                       .usgs_key_step = std::move(key_step),
                                       .update_check = update_check,
                                       .secrets = secrets,
                                       .mapbox_check = mapbox_check,
                                       .netcdf = netcdf,
                                       .home_country = std::nullopt})} {}

  mov::test::ScratchDir dir;
  mov::test::ManualTime time;
  mov::test::FakeTileCacheClearer clearer;
  /// Never released: the zone menu stays the system zone alone.
  const mov::test::FakeZones zones{{"UTC"}};
  mov::test::providers::FakeNetwork fake;
  mov::providers::CatalogStore store{*fake.network, dir / "stations"};
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::providers::UpdateCheck update_check{*fake.network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const std::filesystem::path map_cache_dir = dir / "map";
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{settings, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  mov::app::NetcdfQueue netcdf;
  /// Reset it to destroy the view-models before the Network.
  std::unique_ptr<mov::app::AppState> state;
};

}  // namespace mov::test::app
