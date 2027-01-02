// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// CatalogRefresher (docs/gui-design.md §4.5): a refresh accepted (its layer
// built on the pool and installed, the selection kept), kept, cancelled and
// stalled; background ones silent, requested ones ending in a toast; a
// request joining the refresh under way; a cancel too late to stop the
// build; progress, bytes included; teardown mid-refresh. Over a
// FakeTransport, with a ManualTime for the stall; the event loop turns only
// in drive_until.

#include <QMetaObject>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QVariant>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <thread>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

using mov::test::providers::hang;
using namespace std::chrono_literals;
using mov::app::CatalogRefresher;
using mov::app::NotificationListModel;
using mov::app::RefreshStart;
using mov::app::RefreshTrigger;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::RefreshRig;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::HttpRequest;

/// A list of one station: under half of a catalog of three, so refused
/// (io::TooFewStations).
FakeResponse one_station(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what = mov::test::providers::FakeAnswer{
          .body = R"(<?xml version="1.0"?><stations>)"
                  R"(<station id="41002" lat="33.3606" lon="-76.3382" )"
                  R"(name="S Hatteras" type="buoy" met="y"/></stations>)",
          .content_type = "text/xml"}};
}

bool running(const CatalogRefresher& r) {
  return r.state<Ndbc>().running.has_value();
}

/// NDBC's refresh is under way and ends in a toast.
bool requested(const CatalogRefresher& r) {
  const auto& run = r.state<Ndbc>().running;
  return run.has_value() and run->trigger == RefreshTrigger::requested;
}

/// Holds every thread of `pool` busy from take() until release() (or its
/// destruction), so work queued meanwhile waits: an ordering a test needs,
/// not a timing.
class PoolHold {
 public:
  explicit PoolHold(QThreadPool& pool) : pool_{&pool} {}
  PoolHold(const PoolHold&) = delete;
  PoolHold& operator=(const PoolHold&) = delete;
  PoolHold(PoolHold&&) = delete;
  PoolHold& operator=(PoolHold&&) = delete;
  ~PoolHold() { release(); }

  void take() {
    for (int i = 0; i < pool_->maxThreadCount(); ++i) {
      pool_->start([released = released_] {
        while (not released->load()) {
          std::this_thread::yield();
        }
      });
    }
  }
  void release() noexcept { released_->store(true); }

 private:
  QThreadPool* pool_;
  std::shared_ptr<std::atomic<bool>> released_ =
      std::make_shared<std::atomic<bool>>(false);
};

/// NDBC's refresh has its layer building.
bool installing(const CatalogRefresher& r) {
  const auto& run = r.state<Ndbc>().running;
  return run.has_value() and run->phase == mov::app::RefreshPhase::installing;
}

template <class Outcome>
const Outcome* last_as(const CatalogRefresher& r) {
  const auto& last = r.state<Ndbc>().last;
  return last ? std::get_if<Outcome>(&*last) : nullptr;
}

QString toast_title(const NotificationListModel& toasts, int row) {
  return toasts.data(toasts.index(row), NotificationListModel::TitleRole)
      .toString();
}

mov::app::Toast::Kind toast_kind(const NotificationListModel& toasts, int row) {
  return toasts.data(toasts.index(row), NotificationListModel::KindRole)
      .value<mov::app::Toast::Kind>();
}

}  // namespace

TEST_CASE("an accepted refresh replaces the layer and keeps the selection",
          "[app][refresh]") {
  RefreshRig rig{mov::test::app::active_stations};
  const auto before = layer_of<Ndbc>(mov::test::app::two_ndbc_stations());
  rig.layers.install<Ndbc>(before);
  int installs = 0;
  QObject::connect(&rig.layers.source<Ndbc>(),
                   &mov::app::LayerSource::geoJsonChanged, &rig.layers,
                   [&] { ++installs; });
  mov::app::Selection gone;
  gone.select(ref<Ndbc>("ZZZZ1"));
  mov::app::Selection kept;
  kept.select(ref<Ndbc>("41002"));
  int selection_changes = 0;
  for (mov::app::Selection* s : {&gone, &kept}) {
    QObject::connect(s, &mov::app::Selection::changed, s,
                     [&] { ++selection_changes; });
  }

  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::background) ==
          RefreshStart::started);
  CHECK(running(rig.refresher));
  // Background: silent, so not "refreshing".
  CHECK(not rig.refresher.refreshing());
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));

  const auto* accepted = last_as<mov::app::RefreshAccepted>(rig.refresher);
  REQUIRE(accepted != nullptr);
  CHECK(accepted->stations == 15);
  CHECK(accepted->previous == 2);
  CHECK(not accepted->write_error);
  CHECK(std::filesystem::exists(rig.store.cache_path<Ndbc>()));
  CHECK(installs == 1);
  REQUIRE(rig.layers.layer<Ndbc>() != before);
  CHECK(rig.layers.layer<Ndbc>()->catalog->size() == 15);
  CHECK(rig.layers.layer<Ndbc>()->payload.size() == 15);
  // Both selections stay; the one whose station left loses only its ring.
  CHECK(selection_changes == 0);
  CHECK(gone.station() == ref<Ndbc>("ZZZZ1"));
  // The ring is drawn where the facts place the station (map_marks).
  const mov::app::ProjectLayerListModel no_projects;
  CHECK(not mov::app::facts_of(rig.layers, no_projects, ref<Ndbc>("ZZZZ1")).at);
  CHECK(mov::app::facts_of(rig.layers, no_projects, ref<Ndbc>("41002")).at);
  // Background: silent.
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
  CHECK(not rig.refresher.refreshing());
  REQUIRE(mov::test::drive_until(
      [] { return mov::providers::Network::live_jobs() == 0; }, 30s));
}

TEST_CASE("a requested refresh shows its progress and ends in a toast",
          "[app][refresh]") {
  RefreshRig rig{mov::test::app::active_stations};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  rig.refresher.refreshNow();  // only NDBC has a layer to refresh from
  CHECK(not rig.refresher.state<mov::test::app::Coops>().running);
  CHECK(not rig.refresher.state<mov::test::app::Usgs>().running);
  // The refusals are recorded.
  CHECK(rig.refresher.state<mov::test::app::Coops>().last_request ==
        RefreshStart::no_catalog);
  CHECK(rig.refresher.state<mov::test::app::Usgs>().last_request ==
        RefreshStart::no_catalog);
  CHECK(rig.refresher.state<Ndbc>().last_request == RefreshStart::started);
  REQUIRE(running(rig.refresher));
  CHECK(requested(rig.refresher));
  CHECK(rig.refresher.refreshing());
  // The build's progress, one request: {0, 1} then {1, 1}.
  std::vector<mov::fetch::Units> seen;
  QObject::connect(&rig.refresher, &CatalogRefresher::changed, &rig.refresher,
                   [&] {
                     if (const auto& r = rig.refresher.state<Ndbc>().running;
                         r and r->progress and
                         (seen.empty() or seen.back() != *r->progress)) {
                       seen.push_back(*r->progress);
                       CHECK(rig.refresher.progressDone() ==
                             static_cast<int>(r->progress->done));
                       CHECK(rig.refresher.progressTotal() ==
                             static_cast<int>(r->progress->total));
                     }
                   });
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  // {1, 1} may come after the settle, when the watch is gone already.
  REQUIRE(not seen.empty());
  CHECK(seen.front() == mov::fetch::Units{.done = 0, .total = 1});
  CHECK(seen.size() <= 2);
  CHECK(rig.refresher.progressDone() == 0);
  CHECK(rig.refresher.progressTotal() == 0);
  REQUIRE(last_as<mov::app::RefreshAccepted>(rig.refresher) != nullptr);
  REQUIRE(rig.toasts.rowCount(QModelIndex{}) == 1);
  CHECK(toast_kind(rig.toasts, 0) == mov::app::Toast::Kind::success);
  CHECK(toast_title(rig.toasts, 0) == "The NDBC station list was updated");
}

TEST_CASE("a refused refresh keeps the layer", "[app][refresh]") {
  RefreshRig rig{one_station};
  const auto before = layer_of<
      Ndbc>(mov::test::app::catalog_of<Ndbc>(mov::test::app::catalog_text(
      "ndbc", "2026-10-01T00:00:00Z",
      R"({"id":"41002","name":"a","lon":-76.3382,"lat":33.3606,"ndbc":{"platform_type":"buoy"}},
{"id":"42040","name":"b","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}},
{"id":"SGOF1","name":"c","lon":-84.858,"lat":29.408,"ndbc":{"platform_type":"fixed"}})")));
  rig.layers.install<Ndbc>(before);

  SECTION("in the background: silent") {
    REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::background) ==
            RefreshStart::started);
    REQUIRE(mov::test::drive_until([&] { return not running(rig.refresher); },
                                   30s));
    CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
  }
  SECTION("requested: a warning toast") {
    REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
            RefreshStart::started);
    REQUIRE(mov::test::drive_until([&] { return not running(rig.refresher); },
                                   30s));
    REQUIRE(rig.toasts.rowCount(QModelIndex{}) == 1);
    CHECK(toast_kind(rig.toasts, 0) == mov::app::Toast::Kind::warning);
    CHECK(toast_title(rig.toasts, 0) ==
          "The NDBC station list was not updated");
  }
  const auto* kept = last_as<mov::app::RefreshKept>(rig.refresher);
  REQUIRE(kept != nullptr);
  CHECK(std::holds_alternative<mov::io::RefreshRefused>(kept->problem));
  CHECK(rig.layers.layer<Ndbc>() == before);
  CHECK(not std::filesystem::exists(rig.store.cache_path<Ndbc>()));
}

TEST_CASE("a refresh cancelled during its build", "[app][refresh]") {
  RefreshRig rig{hang};
  const auto before = layer_of<Ndbc>(mov::test::app::two_ndbc_stations());
  rig.layers.install<Ndbc>(before);
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.log->count(FakeLog::Kind::started) == 1; }, 30s));
  CHECK(not rig.refresher.stopping());

  rig.refresher.cancel();
  // Stopping until the settle says so: a new request is refused meanwhile.
  CHECK(running(rig.refresher));
  CHECK(rig.refresher.stopping());
  CHECK(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
        RefreshStart::stopping);
  CHECK(rig.refresher.state<Ndbc>().last_request == RefreshStart::stopping);
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  CHECK(last_as<mov::app::RefreshCancelled>(rig.refresher) != nullptr);
  CHECK(rig.fake.log->count(FakeLog::Kind::aborted) == 1);
  CHECK(rig.layers.layer<Ndbc>() == before);
  // The user cancelled it: no toast.
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
  REQUIRE(mov::test::drive_until(
      [] { return mov::providers::Network::live_jobs() == 0; }, 30s));

  CHECK(not rig.refresher.stopping());
  // A new refresh may start now.
  CHECK(rig.refresher.refresh<Ndbc>(RefreshTrigger::background) ==
        RefreshStart::started);
  CHECK(running(rig.refresher));
}

TEST_CASE("a refresh with no progress for two minutes is stopped",
          "[app][refresh]") {
  RefreshRig rig{hang};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.log->count(FakeLog::Kind::started) == 1; }, 30s));
  // The first progress, {0, 1}, restarts the timer.
  REQUIRE(mov::test::drive_until(
      [&] {
        const auto& run = rig.refresher.state<Ndbc>().running;
        return run.has_value() and run->progress.has_value();
      },
      30s));

  // Body bytes half-way: progress, though no request has finished.
  rig.time.advance(CatalogRefresher::stall_timeout / 2);
  REQUIRE(
      rig.fake.transport->receive(QStringLiteral("activestations"), 100'000));
  REQUIRE(mov::test::drive_until(
      [&] {
        const auto& run = rig.refresher.state<Ndbc>().running;
        return run.has_value() and run->progress.has_value();
      },
      30s));
  // The bytes are told on a later turn, and change nothing to show.
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  // Past the window from the start, not from the bytes: still running.
  rig.time.advance(CatalogRefresher::stall_timeout / 2 + 1s);
  CHECK(running(rig.refresher));
  CHECK(not rig.refresher.state<Ndbc>().last);
  // The window from the bytes: stalled.
  rig.time.advance(CatalogRefresher::stall_timeout / 2 - 1s);
  CHECK(rig.refresher.stopping());
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  const auto* stalled = last_as<mov::app::RefreshStalled>(rig.refresher);
  REQUIRE(stalled != nullptr);
  CHECK(stalled->rule == mov::app::StallRule::silent);
  CHECK(rig.fake.log->count(FakeLog::Kind::aborted) == 1);
  REQUIRE(rig.toasts.rowCount(QModelIndex{}) == 1);
  CHECK(toast_kind(rig.toasts, 0) == mov::app::Toast::Kind::warning);
}

TEST_CASE("a refresh whose server asks for pause after pause is stopped",
          "[app][refresh][stall]") {
  // The pause never ends here: the Network's clock stands still, and no sign
  // of life is missed during it.
  RefreshRig rig{[](const HttpRequest&) {
                   return FakeResponse{
                       .what = mov::test::providers::FakeAnswer{
                           .status = 429, .body = "", .retry_after = "60"}};
                 },
                 mov::test::app::test_now()};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.log->count(FakeLog::Kind::completed) == 1; }, 30s));
  // The pause is heard of on a later turn.
  std::ignore = mov::test::drive_until([] { return false; }, 50ms);
  rig.time.advance(CatalogRefresher::progress_timeout - 1s);
  CHECK(running(rig.refresher));
  CHECK_FALSE(rig.refresher.stopping());
  rig.time.advance(1s);
  CHECK(rig.refresher.stopping());
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  const auto* stalled = last_as<mov::app::RefreshStalled>(rig.refresher);
  REQUIRE(stalled != nullptr);
  CHECK(stalled->rule == mov::app::StallRule::no_progress);
}

TEST_CASE("a refresh waits for a busy host, and gives up on a silent one",
          "[app][refresh][stall]") {
  // Six buoys ahead of it at NDBC, which takes one request at a time.
  const std::optional<std::chrono::seconds> each =
      GENERATE(std::optional{10s}, std::optional{25s}, std::optional{35s},
               std::optional<std::chrono::seconds>{});  // nullopt: silent
  CAPTURE(each.has_value());
  RefreshRig rig{hang, mov::test::app::test_now()};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  mov::providers::NdbcProvider provider{*rig.fake.network};
  QObject context;
  std::vector<mov::providers::KeptChain> kept;
  for (int i = 1; i <= 6; ++i) {
    kept.push_back(mov::providers::keep(
        provider.fetch({.station = mov::test::providers::station<Ndbc>(
                            std::to_string(42000 + i)),
                        .range = mov::test::providers::span(
                            mov::test::app::test_now() - 24h * 40,
                            mov::test::app::test_now() - 24h)}),
        context, [](const auto&) {}));
  }
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  const auto begin = rig.time.now();
  while (running(rig.refresher)) {
    REQUIRE(mov::test::drive_until(
        [&] {
          return rig.fake.transport->hanging() > 0 or
                 not running(rig.refresher);
        },
        10s));
    rig.time.advance(each.value_or(30s));
    const HttpRequest latest = rig.fake.log->requests.back();
    const bool list =
        latest.url.toString().contains(QStringLiteral("activestations"));
    const std::size_t before = rig.fake.log->count(FakeLog::Kind::completed);
    if (rig.fake.transport->complete(
            QString{}, not each
                           ? FakeResponse{.what = mov::fetch::TransportErrc::
                                              inactivity_timeout}
                       : list ? mov::test::app::active_stations(latest)
                              : mov::test::providers::any_buoy(latest))) {
      REQUIRE(mov::test::drive_until(
          [&] {
            return rig.fake.log->count(FakeLog::Kind::completed) > before;
          },
          10s));
    }
    // The clock hears of it on a later turn.
    std::ignore = mov::test::drive_until(
        [&] { return not running(rig.refresher); }, 50ms);
  }
  if (each) {
    CHECK(last_as<mov::app::RefreshAccepted>(rig.refresher) != nullptr);
    if (*each >= 25s) {  // it waited longer than the timeout
      CHECK(rig.time.now() - begin > CatalogRefresher::stall_timeout);
    }
  } else {
    CHECK(last_as<mov::app::RefreshStalled>(rig.refresher) != nullptr);
    CHECK(rig.time.now() - begin == CatalogRefresher::stall_timeout);
  }
  for (auto& chain : kept) {
    chain.cancel();
  }
  REQUIRE(mov::test::drive_until(
      [] {
        mov::test::flush_deferred_deletes();
        return mov::providers::Network::live_jobs() == 0;
      },
      30s));
}

TEST_CASE("a cancel after the build finished: the outcome is installed",
          "[app][refresh]") {
  RefreshRig rig{mov::test::app::active_stations};
  const auto before = layer_of<Ndbc>(mov::test::app::two_ndbc_stations());
  rig.layers.install<Ndbc>(before);
  std::optional<RefreshStart> in_between;
  bool cancelled = false;
  QObject::connect(
      &rig.refresher, &CatalogRefresher::changed, &rig.refresher, [&] {
        if (installing(rig.refresher) and not cancelled) {
          // The build is done and accepted; the user cancels.
          cancelled = true;
          rig.refresher.cancel();
          in_between = rig.refresher.refresh<Ndbc>(RefreshTrigger::requested);
        }
      });
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  CHECK(in_between == RefreshStart::stopping);
  const auto* accepted = last_as<mov::app::RefreshAccepted>(rig.refresher);
  REQUIRE(accepted != nullptr);
  CHECK(accepted->stations == 15);
  REQUIRE(rig.layers.layer<Ndbc>() != before);
  CHECK(rig.layers.layer<Ndbc>()->catalog->size() == 15);
  REQUIRE(rig.toasts.rowCount(QModelIndex{}) == 1);
  CHECK(toast_kind(rig.toasts, 0) == mov::app::Toast::Kind::success);
  CHECK(not rig.refresher.stopping());
}

TEST_CASE("a request while a background refresh runs joins it",
          "[app][refresh]") {
  RefreshRig rig{hang};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  int changes = 0;
  QObject::connect(&rig.refresher, &CatalogRefresher::changed, &rig.refresher,
                   [&] { ++changes; });
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::background) ==
          RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.log->count(FakeLog::Kind::started) == 1; }, 30s));
  CHECK(not requested(rig.refresher));
  CHECK(not rig.refresher.refreshing());
  const int before = changes;

  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::joined);
  CHECK(requested(rig.refresher));
  CHECK(rig.refresher.refreshing());
  CHECK(changes == before + 1);
  // Joined again, or by a background one: nothing new.
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::joined);
  REQUIRE(rig.refresher.refresh<Ndbc>(RefreshTrigger::background) ==
          RefreshStart::joined);
  CHECK(changes == before + 1);

  // Still the one exchange; answered, it ends in the requested toast.
  REQUIRE(rig.fake.transport->complete(
      QStringLiteral("activestations"),
      mov::test::app::active_stations(HttpRequest{})));
  REQUIRE(
      mov::test::drive_until([&] { return not running(rig.refresher); }, 30s));
  CHECK(rig.fake.log->count(FakeLog::Kind::started) == 1);
  CHECK(last_as<mov::app::RefreshAccepted>(rig.refresher) != nullptr);
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 1);
}

TEST_CASE("nothing to refresh before a layer is installed", "[app][refresh]") {
  RefreshRig rig{hang};
  CHECK(rig.refresher.refresh<Ndbc>(RefreshTrigger::requested) ==
        RefreshStart::no_catalog);
  CHECK(rig.refresher.state<Ndbc>().last_request == RefreshStart::no_catalog);
  CHECK(not rig.refresher.refreshing());
  rig.refresher.cancel();  // nothing under way: nothing happens
  CHECK(rig.fake.log->requests.empty());
}

TEST_CASE("the refresher destroyed with a refresh under way",
          "[app][refresh]") {
  // Before the Network, as in AppState: the settle, cancelled when the
  // Network goes, reaches nothing of the refresher (it once ran a
  // then(this).onCanceled(this) handler on the object being destroyed).
  RefreshRig rig{hang};
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  {
    CatalogRefresher refresher{rig.store, rig.layers, rig.toasts, rig.time};
    REQUIRE(refresher.refresh<Ndbc>(RefreshTrigger::background) ==
            RefreshStart::started);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.log->count(FakeLog::Kind::started) == 1; }, 30s));
  }
  rig.fake.network.reset();
  mov::test::flush_deferred_deletes();
  CHECK(mov::providers::Network::live_jobs() == 0);
  CHECK(rig.fake.log->count(FakeLog::Kind::aborted) == 1);
  // Whatever was queued for the refresher finds nothing.
  CHECK(not mov::test::drive_until([] { return false; }, 50ms));
}

TEST_CASE("the refresher destroyed while its layer builds", "[app][refresh]") {
  RefreshRig rig{mov::test::app::active_stations};
  const auto before = layer_of<Ndbc>(mov::test::app::two_ndbc_stations());
  rig.layers.install<Ndbc>(before);
  auto refresher = std::make_unique<CatalogRefresher>(rig.store, rig.layers,
                                                      rig.toasts, rig.time);
  // The global pool's threads are held until the refresher is gone, so the
  // build cannot finish first. Without that, a build done before then()
  // attached ran its continuation at once (then(context) calls it directly
  // on the context's thread), and under load the layer went in before the
  // refresher was destroyed (the flake at the CHECKs below).
  PoolHold hold{*QThreadPool::globalInstance()};
  bool posted = false;
  QObject::connect(refresher.get(), &CatalogRefresher::changed, refresher.get(),
                   [&] {
                     if (not posted and installing(*refresher)) {
                       posted = true;
                       // Emitted before the build is queued: the pool is
                       // held before the build reaches it.
                       hold.take();
                       QMetaObject::invokeMethod(
                           &rig.layers, [&refresher] { refresher.reset(); },
                           Qt::QueuedConnection);
                     }
                   });
  REQUIRE(refresher->refresh<Ndbc>(RefreshTrigger::requested) ==
          RefreshStart::started);
  REQUIRE(mov::test::drive_until([&] { return refresher == nullptr; }, 30s));
  CHECK(rig.layers.layer<Ndbc>() == before);
  // The build runs now and finds no refresher (ASan: no use after free):
  // the old layer stays, and no toast is posted.
  hold.release();
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  CHECK(not mov::test::drive_until(
      [&] { return rig.layers.layer<Ndbc>() != before; }, 50ms));
  CHECK(rig.toasts.rowCount(QModelIndex{}) == 0);
}
