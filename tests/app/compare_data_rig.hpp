// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the tests of the compared stations' data share: Details' rig with a
// compare set, its fetches and answers from a FakeTransport.

#include <QObject>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <map>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace mov::test::app {

/// Details' rig with a compare set and its fetches. It notes in
/// told_inside_set whether a stateChanged or rangeChanged came while the set
/// was telling, which none may.
struct CompareDataRig : DetailsRig {
  explicit CompareDataRig(
      FakeTransport::Script script,
      fetch::RetryPolicy retry = fetch::RetryPolicy::defaults(),
      bool coops_catalog = true)
      : DetailsRig{std::move(script), coops_catalog, test_now(), retry},
        compare{make()} {
    QObject::connect(compare.get(), &mov::app::CompareData::stateChanged,
                     &context, [this](mov::app::MemberId id) {
                       told_inside_set |= set.notifying();
                       ++changes[id];
                     });
    QObject::connect(compare.get(), &mov::app::CompareData::rangeChanged,
                     &context, [this] {
                       told_inside_set |= set.notifying();
                       ++ranges;
                     });
  }

  [[nodiscard]] std::unique_ptr<mov::app::CompareData> make() {
    return std::make_unique<mov::app::CompareData>(
        mov::app::CompareDataSources{.set = set,
                                     .query = query,
                                     .display = display,
                                     .details = details,
                                     .projects = projects,
                                     .saved = saved},
        providers.refs(), time, time);
  }

  mov::app::MemberId add(const view::StationRef& station) {
    set.add(station);
    const auto slot = must(set.slot_of(station));
    return must(set.members()[slot.index()]).id;
  }
  /// The next turn of the event loop, for the timers.
  void turn() { time.advance(0ms); }
  /// Good until the next turn or change, as CompareData::state is.
  [[nodiscard]] const mov::app::MemberState& state(
      mov::app::MemberId id) const {
    const mov::app::MemberState* const s = compare->state(id);
    REQUIRE(s != nullptr);
    return *s;
  }
  /// Whether `id`'s row is an R.
  template <class R>
  [[nodiscard]] bool shows(
      mov::app::MemberId id,
      view::SeriesMeasure measure = view::SeriesMeasure::observed) const {
    return std::holds_alternative<R>(must(compare->standing_of(id, measure)));
  }
  /// Whether `id` is on its way to data.
  [[nodiscard]] bool on_its_way(mov::app::MemberId id) const {
    return compare->takes_cancel(id);
  }
  [[nodiscard]] mov::app::CompareRange range() const {
    const mov::app::CompareRange* const r = compare->range();
    REQUIRE(r != nullptr);
    return *r;
  }
  [[nodiscard]] mov::app::Ready ready(mov::app::MemberId id) const {
    const mov::app::MemberState s = state(id);
    REQUIRE(std::holds_alternative<mov::app::Ready>(s));
    return std::get<mov::app::Ready>(s);
  }
  /// What a fetch brought member `id`, which is Ready with it.
  [[nodiscard]] mov::app::FetchedArrival fetched(mov::app::MemberId id) const {
    const mov::app::Arrival arrival = ready(id).arrival;
    REQUIRE(std::holds_alternative<mov::app::FetchedArrival>(arrival));
    return std::get<mov::app::FetchedArrival>(arrival);
  }
  /// Whether `id` shows data of before while its newer ones are P: Waiting,
  /// Fetching or Displaying.
  template <class P>
  [[nodiscard]] bool refreshes(mov::app::MemberId id) const {
    const mov::app::OnItsWay* const progress = compare->refreshing(id);
    return progress != nullptr and std::holds_alternative<P>(*progress);
  }
  /// Runs the loop until no member is on its way.
  [[nodiscard]] bool land() const {
    return mov::test::drive_until(
        [this] {
          return std::ranges::none_of(set.members(), [this](const auto& m) {
            return m and compare->takes_cancel(m->id);
          });
        },
        30s);
  }
  /// Adds `station` and runs its fetch to its end.
  mov::app::MemberId landed(const view::StationRef& station) {
    const mov::app::MemberId id = add(station);
    turn();
    REQUIRE(land());
    return id;
  }
  /// Whether every job and exchange has gone.
  [[nodiscard]] bool idle() const {
    return mov::test::drive_until(
        [this] {
          mov::test::flush_deferred_deletes();
          return fake.log->live == 0 and
                 mov::providers::Network::live_jobs() == 0;
        },
        10s);
  }

  QObject context;
  mov::app::CompareSet set{
      query, {.catalogs = layers, .projects = projects, .answers = &saved}};
  std::map<mov::app::MemberId, int> changes;
  int ranges = 0;
  bool told_inside_set = false;
  std::unique_ptr<mov::app::CompareData> compare;
};

/// The first station of a project layer added to `rig`: of msl_small, 42
/// minutes of July 2015.
[[nodiscard]] inline view::ProjectStationRef project_station(
    DetailsRig& rig, std::string_view fixture = "io/imeds/msl_small.imeds") {
  return {.layer = add_project(rig.projects, fixture, QStringLiteral("run")),
          .station = 0};
}

}  // namespace mov::test::app
