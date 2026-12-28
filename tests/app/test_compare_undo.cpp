// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Clearing the comparison, and the Undo of it (mov/app/compare_undo.hpp;
// docs/chart-design.md §6.3, decision 152): what comes back, how long it is
// offered, and what happens to the offer meanwhile. What the set tells is
// test_compare_set.cpp's.

#include <QObject>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <variant>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::asked_of;
using mov::app::ClearedCompare;
using mov::app::CompareData;
using mov::app::CompareSet;
using mov::app::CompareUndo;
using mov::app::instants_of;
using mov::app::KeptMembers;
using mov::app::Member;
using mov::test::must;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::project_station;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::providers::any_buoy;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

// There is no cleared comparison without a station.
static_assert(not std::default_initializable<ClearedCompare>);

/// The latest 5 days, which no session starts at.
[[nodiscard]] core::QueryRange last_5_days() {
  return view::range_of(view::RangePreset::last_5_days);
}
/// Hours that ended 3 h before now.
[[nodiscard]] core::QueryRange a_past_day() {
  return core::Between{
      .range = mov::test::providers::span(test_now() - 27h, test_now() - 3h)};
}

struct Rig : mov::test::app::CompareDataRig {
  explicit Rig(bool coops_catalog = true)
      : CompareDataRig{any_buoy, mov::fetch::RetryPolicy::defaults(),
                       coops_catalog} {
    QObject::connect(&undo, &CompareUndo::offerChanged, &context,
                     [this] { ++told; });
  }

  [[nodiscard]] std::size_t members() const {
    return static_cast<std::size_t>(std::ranges::count_if(
        set.members(), [](const auto& member) { return member.has_value(); }));
  }

  CompareUndo undo{
      set, *compare, {.catalogs = layers, .projects = projects}, nullptr};
  int told = 0;
};

}  // namespace

TEST_CASE("there is no cleared comparison without a station",
          "[app][compare_undo]") {
  CHECK_FALSE(ClearedCompare::make(KeptMembers{}, last_5_days()).has_value());

  Rig rig;
  const view::ProjectStationRef file = project_station(rig);
  rig.add(file);
  rig.add(buoy(1));
  const auto cleared =
      must(ClearedCompare::make(rig.set.clear(), last_5_days()));
  CHECK(cleared.taken_out() == 2);
  CHECK(cleared.left() == 2);
  // The layer's leave; how many there were stays.
  const auto rest = must(cleared.without(file.layer));
  CHECK(rest.taken_out() == 2);
  CHECK(rest.left() == 1);
  CHECK_FALSE(rest.members()[0].has_value());
  CHECK(rest.asked() == last_5_days());

  rig.add(file);
  const auto file_alone =
      must(ClearedCompare::make(rig.set.clear(), std::nullopt));
  CHECK_FALSE(file_alone.without(file.layer).has_value());
}

TEST_CASE("Undo brings the stations back over the range that was asked for",
          "[app][compare_undo]") {
  Rig rig;
  rig.landed(buoy(1));
  rig.landed(pensacola());
  rig.compare->set_range(last_5_days());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  const CompareSet::Members before = rig.set.members();
  rig.set.set_shown(must(before[0]).id, false);

  rig.undo.clear();
  CHECK(rig.members() == 0);
  CHECK(rig.compare->range() == nullptr);
  CHECK(rig.told == 1);
  CHECK(must(rig.undo.offer()).taken_out() == 2);
  // Details' range is another meanwhile, and the clock goes on.
  rig.query.chooseRange(0);
  rig.time.advance(1h);

  rig.undo.undo();
  CHECK(rig.told == 2);
  CHECK_FALSE(rig.undo.offer().has_value());
  REQUIRE(rig.members() == 2);
  const Member first = must(rig.set.members()[0]);
  const Member second = must(rig.set.members()[1]);
  CHECK(first.choice == must(before[0]).choice);
  CHECK(second.choice == must(before[1]).choice);
  CHECK_FALSE(first.shown);
  CHECK(second.shown);
  CHECK(asked_of(rig.range()) == last_5_days());

  // Nothing is asked over another range before it has settled.
  const std::size_t sent = rig.sent();
  rig.turn();
  CHECK(rig.sent() == sent);
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  const auto now = core::range_at(last_5_days(), rig.time.now());
  CHECK(instants_of(rig.range()) == now);
  CHECK(rig.fetched(second.id).requested == now);
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("a custom range comes back as it was", "[app][compare_undo]") {
  Rig rig;
  rig.landed(buoy(1));
  rig.landed(buoy(2));
  rig.compare->set_range(a_past_day());
  rig.undo.clear();  // before it has settled
  rig.undo.undo();
  CHECK(asked_of(rig.range()) == a_past_day());
}

TEST_CASE("a comparison cleared before it had a range starts as a new one",
          "[app][compare_undo]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  REQUIRE(rig.compare->range() == nullptr);
  rig.undo.clear();
  CHECK_FALSE(must(rig.undo.offer()).asked().has_value());
  rig.undo.undo();
  rig.turn();
  CHECK(asked_of(rig.range()) == rig.query.request().range);
}

TEST_CASE("the first station added ends the offer", "[app][compare_undo]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.undo.clear();
  rig.add(buoy(3));
  CHECK(rig.told == 2);
  CHECK_FALSE(rig.undo.offer().has_value());
  rig.undo.undo();
  CHECK(rig.members() == 1);
  // Taken out again it is not back.
  rig.set.toggle(buoy(3));
  CHECK_FALSE(rig.undo.offer().has_value());
}

TEST_CASE("clearing an empty set leaves the offer that stands",
          "[app][compare_undo]") {
  Rig rig;
  rig.undo.clear();
  rig.undo.undo();
  CHECK(rig.told == 0);
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.undo.clear();
  rig.undo.clear();
  CHECK(rig.told == 1);
  rig.undo.undo();
  CHECK(rig.members() == 2);
}

TEST_CASE("a project layer removed meanwhile does not come back",
          "[app][compare_undo]") {
  Rig rig;
  const view::ProjectStationRef file = project_station(rig);
  SECTION("beside another station") {
    rig.add(file);
    rig.add(buoy(1));
    rig.undo.clear();
    rig.projects.remove(0);
    CHECK(rig.told == 2);
    CHECK(must(rig.undo.offer()).left() == 1);
    rig.undo.undo();
    CHECK_FALSE(rig.set.members()[0].has_value());
    CHECK(view::station_of(must(rig.set.members()[1]).choice) == buoy(1));
  }
  SECTION("with none left there is nothing to undo") {
    rig.add(file);
    rig.undo.clear();
    rig.projects.remove(0);
    CHECK_FALSE(rig.undo.offer().has_value());
  }
}

TEST_CASE("a catalog that lands meanwhile lists the choices again",
          "[app][compare_undo]") {
  Rig rig{false};
  rig.add(pensacola());
  rig.add(buoy(1));
  REQUIRE(std::holds_alternative<view::CoopsUnlisted>(
      must(rig.set.members()[0]).choice));
  rig.undo.clear();
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.undo.undo();
  CHECK(std::holds_alternative<view::CoopsChoice>(
      must(rig.set.members()[0]).choice));
  CHECK(view::station_of(must(rig.set.members()[1]).choice) == buoy(1));
}
