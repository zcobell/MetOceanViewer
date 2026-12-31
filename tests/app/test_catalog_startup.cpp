// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// CatalogStartup (docs/gui-design.md §4.5, §8 "Offline and quit"): the
// layers from the compiled-in snapshots, nothing sent before the gate
// opens, the key step's end (a value, a failure or a cancel) as the gate's
// last wait, a key that comes late still reaching the Network (decision
// 95), the background refreshes of stale catalogs (silent, offline), and
// quitting with refreshes in flight over a transport that never answers.
//
// Hidden ([.]): each case loads the snapshots (seconds; more under the
// sanitizers and coverage), so they run as their own ctest test,
// mov_app_startup (tests/app/CMakeLists.txt). Run them with the "[startup]"
// filter.

#include <QFuture>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QtCore/QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "fake_keychain.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/detail/keychain.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/pairing.hpp"

// Qt's macros declare a function of the global namespace, which they cannot
// from within another.
// NOLINTBEGIN(misc-use-anonymous-namespace)
static void drop_station_lists() { Q_CLEANUP_RESOURCE(mov_station_snapshots); }
static void restore_station_lists() { Q_INIT_RESOURCE(mov_station_snapshots); }
// NOLINTEND(misc-use-anonymous-namespace)

namespace {

using namespace std::chrono_literals;
using mov::app::CatalogStartup;
using mov::app::detail::KeychainAnswer;
using mov::app::detail::KeychainStatus;
using mov::app::detail::Secret;
using mov::providers::ApiKey;
using mov::providers::Network;
using mov::test::app::AppStateRig;
using mov::test::app::Coops;
using mov::test::app::HeldKeyStep;
using mov::test::app::Ndbc;
using mov::test::app::RefreshRig;
using mov::test::app::Usgs;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using Mode = mov::test::FakeKeychainState::Mode;
using mov::test::FakeKeychainState;
using mov::test::providers::HttpRequest;

/// After every snapshot (generated December 2026) by more than 30 days:
/// each catalog is stale.
const mov::core::Time later =
    mov::test::providers::at(std::chrono::year{2027} / 2 / 1);

/// The startup over a RefreshRig, as AppState wires it.
struct StartupRig : RefreshRig {
  StartupRig(mov::test::providers::FakeTransport::Script script,
             mov::app::UsgsKeyStep key_step, mov::core::Time now = later,
             mov::app::LayerBuilders build_layers = mov::app::layers_on_pool())
      : RefreshRig{std::move(script), now},
        startup{{.catalogs = store,
                 .clock = time,
                 .usgs_key_step = std::move(key_step),
                 .on_usgs_key = mov::app::usgs_key_sink(*fake.network),
                 .build_layers = std::move(build_layers)},
                layers,
                refresher} {
    QObject::connect(
        &layers, &mov::app::StationLayers::installed, &layers,
        [this] { requests_at_install.push_back(fake.log->requests.size()); });
  }

  [[nodiscard]] bool all_installed() const {
    return requests_at_install.size() == 3;
  }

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

Secret secret(std::string_view text) {
  auto made = Secret::make(text);
  if (not made) {
    throw std::invalid_argument{"not a secret"};
  }
  return *std::move(made);
}

/// The program without the station lists built into it, for as long as it
/// lives.
class WithoutSnapshots {
 public:
  WithoutSnapshots() { drop_station_lists(); }
  WithoutSnapshots(const WithoutSnapshots&) = delete;
  WithoutSnapshots& operator=(const WithoutSnapshots&) = delete;
  WithoutSnapshots(WithoutSnapshots&&) = delete;
  WithoutSnapshots& operator=(WithoutSnapshots&&) = delete;
  ~WithoutSnapshots() { restore_station_lists(); }
};

/// The application's key step (stored_usgs_key) over a SecretStore whose
/// keychain is a fake, with its own timers for the bound. Declared before
/// the StartupRig, as the composition root holds the read before the state.
struct StoredKey {
  explicit StoredKey(Mode mode)
      : keychain{std::make_shared<FakeKeychainState>(mode)},
        store{{.keychain = std::make_unique<mov::test::FakeKeychain>(keychain),
               .fallback_dir = dir / "secrets"}} {}

  [[nodiscard]] mov::app::UsgsKeyStep step() {
    return mov::app::stored_usgs_key(store, timers, context, load);
  }

  /// The read the step started (a test fails if none did).
  [[nodiscard]] const mov::app::UsgsKeyLoad& loaded() const {
    if (not load) {
      throw std::logic_error{"the key step did not start"};
    }
    return *load;
  }

  mov::test::ScratchDir dir;
  mov::test::ManualTime timers{later};
  std::shared_ptr<FakeKeychainState> keychain;
  mov::app::SecretStore store;
  QObject context;
  std::optional<mov::app::UsgsKeyLoad> load;
};

/// The loop runs for a while and `ready` stays false.
bool stays_unready(const CatalogStartup& startup) {
  return not mov::test::drive_until([&] { return startup.is_ready(); }, 50ms);
}

}  // namespace

TEST_CASE("startup offline: the snapshots' layers, then silent refreshes",
          "[app][startup][.]") {
  const HeldKeyStep key_step;
  StartupRig rig{offline, key_step.step()};
  int ready = 0;
  QObject::connect(&rig.startup, &CatalogStartup::ready, &rig.startup,
                   [&] { ++ready; });
  bool ever_refreshing = false;
  QObject::connect(
      &rig.refresher, &mov::app::CatalogRefresher::changed, &rig.refresher,
      [&] { ever_refreshing = ever_refreshing or rig.refresher.refreshing(); });
  CHECK(not rig.startup.load_report<Coops>().has_value());

  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.all_installed(); }, 60s));
  // The three layers are in, from the snapshots, and nothing was sent: the
  // key step holds the gate.
  CHECK(rig.requests_at_install == std::vector<std::size_t>{0, 0, 0});
  CHECK(stays_unready(rig.startup));
  CHECK(rig.fake.log->requests.empty());
  CHECK(ready == 0);
  CHECK(not rig.startup.key_step_ended());
  const auto snapshot_loaded = [](const auto& load) {
    return load.has_value() and load->has_value() and
           (*load)->origin == mov::io::CatalogOrigin::snapshot and
           not(*load)->cache_error;
  };
  CHECK(snapshot_loaded(rig.startup.load_report<Coops>()));
  CHECK(snapshot_loaded(rig.startup.load_report<Usgs>()));
  CHECK(snapshot_loaded(rig.startup.load_report<Ndbc>()));
  REQUIRE(rig.layers.layer<Coops>() != nullptr);
  REQUIRE(rig.layers.layer<Usgs>() != nullptr);
  REQUIRE(rig.layers.layer<Ndbc>() != nullptr);
  CHECK(rig.layers.layer<Usgs>()->payload.size() > 10'000);
  CHECK(not rig.layers.source<Usgs>().geoJson().isEmpty());
  const auto usgs_before = rig.layers.layer<Usgs>();

  // The step ends with no key; every catalog is stale, so three background
  // refreshes: silent, so the properties stay still.
  key_step.end();
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 30s));
  CHECK(ready == 1);
  CHECK(rig.startup.key_step_ended());
  REQUIRE(mov::test::drive_until(
      [&] {
        return not rig.refresher.state<Coops>().running and
               not rig.refresher.state<Usgs>().running and
               not rig.refresher.state<Ndbc>().running;
      },
      60s));
  CHECK(not rig.fake.log->requests.empty());
  const auto kept = [](const mov::app::ProviderRefresh& r) {
    return r.last.has_value() and
           std::holds_alternative<mov::app::RefreshKept>(*r.last);
  };
  CHECK(kept(rig.refresher.state<Coops>()));
  CHECK(kept(rig.refresher.state<Usgs>()));
  CHECK(kept(rig.refresher.state<Ndbc>()));
  // Background: never counted as refreshing.
  CHECK(not ever_refreshing);
  // Offline changes nothing on the map, and says nothing.
  CHECK(rig.layers.layer<Usgs>() == usgs_before);
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
  CHECK(rig.toasts.waiting() == 0);
  REQUIRE(
      mov::test::drive_until([] { return Network::live_jobs() == 0; }, 30s));
}

TEST_CASE("a second start() does nothing", "[app][startup][.]") {
  StartupRig rig{offline, mov::app::no_usgs_key,
                 mov::test::providers::at(std::chrono::year{2026} / 12 / 17)};
  int ready = 0;
  QObject::connect(&rig.startup, &CatalogStartup::ready, &rig.startup,
                   [&] { ++ready; });
  rig.startup.start();
  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 60s));
  rig.startup.start();
  CHECK(not mov::test::drive_until([&] { return ready > 1; }, 50ms));
  CHECK(ready == 1);
  CHECK(rig.requests_at_install.size() == 3);
}

TEST_CASE(
    "a keychain that answers after the bound: its key is applied from then on",
    "[app][startup][.]") {
  // Decision 95: the read outlives its 5 s bound and the gate opens without
  // a key; the keychain answers later. Requests made before carry no key;
  // requests made after do. The step is the application's
  // (stored_usgs_key over a SecretStore, usgs_key_sink).
  StoredKey stored{Mode::hang};
  StartupRig rig{hang, stored.step()};
  rig.startup.start();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.all_installed() and stored.keychain->held() == 1; },
      60s));
  CHECK(stays_unready(rig.startup));
  stored.timers.advance(mov::app::startup_usgs_key_bound);
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 30s));
  const auto ended = mov::test::drive(stored.loaded().ended, 10s);
  REQUIRE(ended.has_value());
  CHECK(std::holds_alternative<mov::app::UsgsKeyTimedOut>(*ended));
  const auto usgs_requests = [&rig] {
    std::vector<const HttpRequest*> out;
    for (const HttpRequest& r : rig.fake.log->requests) {
      if (r.origin == mov::fetch::Origin::usgs) {
        out.push_back(&r);
      }
    }
    return out;
  };
  REQUIRE(
      mov::test::drive_until([&] { return not usgs_requests().empty(); }, 30s));
  const std::size_t before = usgs_requests().size();
  REQUIRE(before > 0);
  for (const HttpRequest* r : usgs_requests()) {
    CHECK(not r->api_key.has_value());
  }

  stored.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::ok,
                                              .secret = secret("late-key")});
  REQUIRE(mov::test::drive_until(
      [&] { return stored.loaded().answer.isFinished(); }, 30s));
  // A new refresh of USGS after the key: cancel the hanging one, then ask.
  rig.refresher.cancel();
  REQUIRE(mov::test::drive_until(
      [&] { return not rig.refresher.state<Usgs>().running; }, 30s));
  REQUIRE(rig.refresher.refresh<Usgs>(mov::app::RefreshTrigger::requested) ==
          mov::app::RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return usgs_requests().size() > before; }, 30s));
  const auto after = usgs_requests();
  for (std::size_t i = 0; i < after.size(); ++i) {
    CAPTURE(i);
    if (i < before) {
      CHECK(not after[i]->api_key.has_value());
    } else {
      CHECK(after[i]->api_key == key("late-key"));
    }
  }
  rig.refresher.cancel();
}

TEST_CASE("a key in the keychain reaches the Network before the gate",
          "[app][startup][.]") {
  StoredKey stored{Mode::working};
  stored.keychain->put(QStringLiteral("usgs-api-key"), secret("stored-key"));
  StartupRig rig{offline, stored.step()};
  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 60s));
  const auto ended = mov::test::drive(stored.loaded().ended, 10s);
  REQUIRE(ended.has_value());
  CHECK(mov::app::usgs_key_of(*ended) == key("stored-key"));
  REQUIRE(mov::test::drive_until(
      [&] { return not rig.refresher.state<Usgs>().running; }, 60s));
  std::size_t usgs_requests = 0;
  for (const HttpRequest& r : rig.fake.log->requests) {
    if (r.origin == mov::fetch::Origin::usgs) {
      ++usgs_requests;
      CHECK(r.api_key == key("stored-key"));
    } else {
      CHECK(not r.api_key.has_value());
    }
  }
  CHECK(usgs_requests > 0);
}

TEST_CASE("a failed or cancelled key read ends the step at once",
          "[app][startup][.]") {
  const bool cancelled = GENERATE(false, true);
  CAPTURE(cancelled);
  const HeldKeyStep key_step;
  StartupRig rig{offline, key_step.step(),
                 mov::test::providers::at(std::chrono::year{2026} / 12 / 17)};
  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.all_installed(); }, 60s));
  CHECK(stays_unready(rig.startup));
  if (cancelled) {
    key_step.cancel();
  } else {
    key_step.fail();
  }
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 30s));
  CHECK(rig.startup.key_step_ended());
}

TEST_CASE("a fresh catalog is not refreshed", "[app][startup][.]") {
  // A day after the newest snapshot (CO-OPS, 2026-12-16): none is stale.
  StartupRig rig{offline, mov::app::no_usgs_key,
                 mov::test::providers::at(std::chrono::year{2026} / 12 / 17)};
  rig.startup.start();
  REQUIRE(mov::test::drive_until([&] { return rig.startup.is_ready(); }, 60s));
  CHECK(not rig.refresher.state<Usgs>().running);
  CHECK(rig.fake.log->requests.empty());
}

TEST_CASE("a network without a station list ends the wait for its gauges",
          "[app][startup][.]") {
  const auto all_unavailable = [](const mov::app::StationLayers& layers) {
    return std::apply(
        [](const auto&... network) {
          return (std::holds_alternative<mov::view::Unavailable>(network) and
                  ...);
        },
        layers.gauges());
  };
  const auto starts = [](StartupRig& rig) {
    rig.startup.start();
    return mov::test::drive_until([&] { return rig.startup.is_ready(); }, 60s);
  };
  SECTION("which cannot be read") {
    const WithoutSnapshots none;
    StartupRig rig{offline, mov::app::no_usgs_key};
    REQUIRE(starts(rig));
    CHECK_FALSE(mov::test::must(rig.startup.load_report<Coops>()).has_value());
    CHECK(all_unavailable(rig.layers));
  }
  SECTION("whose layer cannot be built") {
    const auto fails = []<class P>() -> mov::app::LayerBuilder<P> {
      return [](const std::shared_ptr<const mov::io::Catalog<P>>&) {
        return QtFuture::makeReadyValueFuture(mov::app::LayerBuild<P>{
            std::unexpected{mov::fetch::Thrown::out_of_memory}});
      };
    };
    StartupRig rig{offline, mov::app::no_usgs_key, later,
                   mov::app::LayerBuilders{fails.operator()<Coops>(),
                                           fails.operator()<Usgs>(),
                                           fails.operator()<Ndbc>()}};
    REQUIRE(starts(rig));
    CHECK_FALSE(mov::test::must(rig.startup.load_report<Coops>()).has_value());
    CHECK(all_unavailable(rig.layers));
  }
}

TEST_CASE("the startup destroyed right after start() leaves nothing behind",
          "[app][startup][.]") {
  RefreshRig rig{offline, later};
  {
    CatalogStartup startup{
        {.catalogs = rig.store,
         .clock = rig.time,
         .usgs_key_step = mov::app::no_usgs_key,
         .on_usgs_key = mov::app::usgs_key_sink(*rig.fake.network)},
        rig.layers,
        rig.refresher};
    startup.start();
  }
  // The loads finish on the pool; their continuations were dropped with
  // the startup (ASan: no use after free), so nothing is installed.
  CHECK(not mov::test::drive_until(
      [&] { return rig.layers.layer<Usgs>() != nullptr; }, 500ms));
  CHECK(rig.fake.log->requests.empty());
}

TEST_CASE(
    "a transport that never answers: the layers appear, and quitting "
    "with the refreshes in flight is clean",
    "[app][startup][.]") {
  const HeldKeyStep key_step;  // ends when the test says
  AppStateRig rig{hang, key_step.step(), later};
  mov::app::StationLayers& layers = *rig.state->stationLayers();
  rig.state->catalog_startup().start();
  REQUIRE(mov::test::drive_until(
      [&] {
        return layers.layer<Coops>() and layers.layer<Usgs>() and
               layers.layer<Ndbc>();
      },
      60s));
  CHECK(rig.fake.log->requests.empty());
  key_step.end();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state->catalog_startup().is_ready(); }, 30s));
  // The three refreshes hang in flight.
  REQUIRE(mov::test::drive_until([&] { return rig.fake.log->live >= 3; }, 30s));
  CHECK(rig.state->catalogRefresher()->state<Usgs>().running.has_value());
  // The view-models go first, as in the application; then the Network shuts
  // the jobs down.
  rig.state.reset();
  rig.fake.network.reset();
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  CHECK(rig.fake.log->live == 0);
  // Nothing kept on the gone view-models runs (ASan: no use after free).
  CHECK(not mov::test::drive_until([] { return false; }, 50ms));
}
