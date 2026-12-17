// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// CatalogStartup (docs/gui-design.md §4.5, §8 "Offline and quit"): the
// layers from the compiled-in snapshots, nothing sent before step 3, the
// key read and its bound, the background refreshes of stale catalogs
// (silent, offline), and quitting with refreshes in flight over a transport
// that never answers.

#include <QFuture>
#include <QModelIndex>
#include <QObject>
#include <QPromise>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::CatalogStartup;
using mov::app::UsgsKeyStartup;
using mov::providers::ApiKey;
using mov::providers::Network;
using mov::test::app::Coops;
using mov::test::app::Ndbc;
using mov::test::app::Usgs;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using DS = mov::core::DataSource;

/// After every snapshot (generated December 2026) by more than 30 days:
/// each catalog is stale.
const mov::core::Time later =
    mov::test::providers::at(std::chrono::year{2027} / 2 / 1);

/// A key read the test answers, or never.
struct HeldKeyRead {
  std::shared_ptr<QPromise<std::optional<ApiKey>>> promise =
      std::make_shared<QPromise<std::optional<ApiKey>>>();
  HeldKeyRead() { promise->start(); }
  [[nodiscard]] mov::app::UsgsKeyRead read() const {
    return [p = promise] { return p->future(); };
  }
  void answer(std::optional<ApiKey> key) const {
    promise->addResult(std::move(key));
    promise->finish();
  }
};

/// The startup's parts over a FakeTransport, as AppState wires them.
struct StartupRig {
  StartupRig(mov::test::providers::FakeTransport::Script script,
             mov::app::UsgsKeyRead read_key, mov::core::Time now = later)
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = now})},
        startup{{.catalogs = store,
                 .network = *fake.network,
                 .clock = time,
                 .timer_source = time,
                 .read_usgs_key = std::move(read_key)},
                layers,
                refresher} {
    const auto record = [this] {
      requests_at_install.push_back(fake.log->requests.size());
    };
    QObject::connect(&layers, &mov::app::StationLayers::coopsInstalled, &layers,
                     record);
    QObject::connect(&layers, &mov::app::StationLayers::usgsInstalled, &layers,
                     record);
    QObject::connect(&layers, &mov::app::StationLayers::ndbcInstalled, &layers,
                     record);
  }

  [[nodiscard]] bool all_installed() const {
    return requests_at_install.size() == 3;
  }

  mov::test::ScratchDir dir;
  mov::test::ManualTime time;
  mov::test::providers::FakeNetwork fake;
  mov::providers::CatalogStore store{*fake.network, dir / "stations"};
  mov::app::NotificationListModel toasts{time};
  mov::app::StationLayers layers;
  mov::app::CatalogRefresher refresher{store, layers, toasts, time};
  CatalogStartup startup;
  std::vector<std::size_t> requests_at_install;
};

FakeResponse offline(const HttpRequest& /*r*/) {
  return FakeResponse{.what = mov::fetch::TransportErrc::host_not_found};
}

FakeResponse hang(const HttpRequest& /*r*/) {
  return FakeResponse{.when = Hang{}};
}

ApiKey key(std::string_view text) {
  auto k = ApiKey::make(text);
  REQUIRE(k.has_value());
  return *std::move(k);
}

}  // namespace

TEST_CASE("startup offline: the snapshots' layers, then silent refreshes",
          "[app][startup]") {
  const HeldKeyRead key_read;
  StartupRig rig{offline, key_read.read()};
  int settled = 0;
  QObject::connect(&rig.startup, &CatalogStartup::settled, &rig.startup,
                   [&] { ++settled; });
  CHECK(not rig.startup.load(DS::noaa_coops).has_value());

  rig.startup.start();
  rig.startup.start();  // once
  REQUIRE(mov::test::drive_until([&] { return rig.all_installed(); }, 60s));
  // The three layers are in, from the snapshots, and nothing was sent: the
  // key read holds step 3.
  CHECK(rig.requests_at_install == std::vector<std::size_t>{0, 0, 0});
  CHECK(rig.fake.log->requests.empty());
  CHECK(not rig.startup.is_settled());
  CHECK(settled == 0);
  for (const DS s : {DS::noaa_coops, DS::usgs, DS::ndbc}) {
    const auto& load = rig.startup.load(s);
    REQUIRE(load.has_value());
    REQUIRE(load->has_value());
    CHECK((*load)->origin == mov::io::CatalogOrigin::snapshot);
    CHECK(not(*load)->cache_error);
  }
  REQUIRE(rig.layers.layer<Coops>() != nullptr);
  REQUIRE(rig.layers.layer<Usgs>() != nullptr);
  REQUIRE(rig.layers.layer<Ndbc>() != nullptr);
  CHECK(rig.layers.layer<Usgs>()->payload.size() > 10'000);
  CHECK(not rig.layers.usgsGeoJson().isEmpty());
  const auto usgs_before = rig.layers.layer<Usgs>();

  // Step 3: no key; every catalog is stale, so three background refreshes.
  key_read.answer(std::nullopt);
  REQUIRE(
      mov::test::drive_until([&] { return rig.startup.is_settled(); }, 30s));
  CHECK(settled == 1);
  CHECK(rig.startup.usgs_key() == UsgsKeyStartup::none);
  CHECK(rig.refresher.refreshing());
  REQUIRE(mov::test::drive_until([&] { return not rig.refresher.refreshing(); },
                                 60s));
  CHECK(not rig.fake.log->requests.empty());
  for (const DS s : {DS::noaa_coops, DS::usgs, DS::ndbc}) {
    const auto& last = rig.refresher.state(s).last;
    REQUIRE(last.has_value());
    CHECK(std::holds_alternative<mov::app::RefreshKept>(*last));
  }
  // Offline changes nothing on the map, and says nothing.
  CHECK(rig.layers.layer<Usgs>() == usgs_before);
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
  CHECK(rig.toasts.waiting() == 0);
  REQUIRE(
      mov::test::drive_until([] { return Network::live_jobs() == 0; }, 30s));
}

TEST_CASE("the key read is bounded; a late answer is dropped",
          "[app][startup]") {
  const HeldKeyRead key_read;
  StartupRig rig{offline, key_read.read()};
  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.all_installed(); }, 60s));
  rig.time.advance(CatalogStartup::key_bound - 1ms);
  CHECK(not rig.startup.is_settled());
  rig.time.advance(1ms);
  CHECK(rig.startup.is_settled());
  CHECK(rig.startup.usgs_key() == UsgsKeyStartup::timed_out);
  // The keychain answers after all: dropped.
  key_read.answer(key("late-key"));
  REQUIRE(mov::test::drive_until([&] { return not rig.refresher.refreshing(); },
                                 60s));
  CHECK(rig.startup.usgs_key() == UsgsKeyStartup::timed_out);
  for (const HttpRequest& r : rig.fake.log->requests) {
    CHECK(not r.api_key.has_value());
  }
}

TEST_CASE("the key found reaches the Network before the refreshes",
          "[app][startup]") {
  const ApiKey stored = key("stored-key");
  StartupRig rig{
      offline, [&stored] {
        return QtFuture::makeReadyValueFuture(std::optional<ApiKey>{stored});
      }};
  rig.startup.start();
  REQUIRE(
      mov::test::drive_until([&] { return rig.startup.is_settled(); }, 60s));
  CHECK(rig.startup.usgs_key() == UsgsKeyStartup::found);
  REQUIRE(mov::test::drive_until([&] { return not rig.refresher.refreshing(); },
                                 60s));
  std::size_t usgs_requests = 0;
  for (const HttpRequest& r : rig.fake.log->requests) {
    if (r.origin == mov::fetch::Origin::usgs) {
      ++usgs_requests;
      CHECK(r.api_key == stored);
    } else {
      CHECK(not r.api_key.has_value());
    }
  }
  CHECK(usgs_requests > 0);
}

TEST_CASE("a fresh catalog is not refreshed", "[app][startup]") {
  // A day after the newest snapshot (CO-OPS, 2026-12-16): none is stale.
  StartupRig rig{offline, mov::app::no_usgs_key,
                 mov::test::providers::at(std::chrono::year{2026} / 12 / 17)};
  rig.startup.start();
  REQUIRE(
      mov::test::drive_until([&] { return rig.startup.is_settled(); }, 60s));
  CHECK(rig.startup.usgs_key() == UsgsKeyStartup::none);
  CHECK(not rig.refresher.refreshing());
  CHECK(rig.fake.log->requests.empty());
}

TEST_CASE(
    "a transport that never answers: the layers appear, and quitting "
    "with the refreshes in flight is clean",
    "[app][startup]") {
  const HeldKeyRead never;  // the keychain never answers either
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{later};
  auto fake = mov::test::providers::fake_network(
      hang, mov::providers::NetworkOptions{.clock_start = later});
  mov::providers::CatalogStore store{*fake.network, dir / "stations"};
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{settings, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  {
    mov::app::AppState state{{.clock = time,
                              .timer_source = time,
                              .settings_report = report,
                              .settings_writer = writer,
                              .catalogs = store,
                              .network = *fake.network,
                              .read_usgs_key = never.read()}};
    mov::app::StationLayers& layers = *state.stationLayers();
    state.catalog_startup().start();
    REQUIRE(mov::test::drive_until(
        [&] {
          return layers.layer<Coops>() and layers.layer<Usgs>() and
                 layers.layer<Ndbc>();
        },
        60s));
    CHECK(fake.log->requests.empty());
    time.advance(CatalogStartup::key_bound);
    REQUIRE(state.catalog_startup().is_settled());
    CHECK(state.catalog_startup().usgs_key() == UsgsKeyStartup::timed_out);
    // The three refreshes hang in flight.
    REQUIRE(mov::test::drive_until([&] { return fake.log->live >= 3; }, 30s));
    CHECK(state.catalogRefresher()->refreshing());
  }
  // The view-models went first, as in the application; then the Network
  // shuts the jobs down.
  fake.network.reset();
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  CHECK(fake.log->live == 0);
  // Nothing kept on the gone view-models runs (ASan: no use after free).
  REQUIRE(mov::test::drive_until([] { return true; }, 10ms));
}
