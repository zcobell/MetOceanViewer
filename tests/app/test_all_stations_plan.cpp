// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What to ask for to compare all stations of a run
// (mov/app/all_stations_plan.hpp).

#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "all_stations_rig.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/station_ref.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::AllStationsPlan;
using app::GaugeTask;
using app::PairQuestion;
using mov::test::must;
using mov::test::app::AllStationsRig;
using mov::test::app::at_gauge;
using mov::test::app::five_days;
using mov::test::app::gauge_lat;
using mov::test::app::test_now;
using Places = std::vector<std::size_t>;
using namespace std::chrono_literals;

[[nodiscard]] app::AllStationsAsked asked(const AllStationsRig& rig,
                                          app::TimeToCompare time = {}) {
  return {.inputs = rig.pairs.inputs(),
          .run = rig.coast,
          .time = time,
          .now = test_now()};
}

}  // namespace

TEST_CASE("the stations that have a gauge, and what is asked of it",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0),
                      {.name = "Far", .lat = 45.0},
                      at_gauge(1),
                      {.name = "Beside it", .lat = gauge_lat(0) - 0.0002}},
                     2};
  const AllStationsPlan plan = must(app::all_stations_plan(asked(rig)));
  CHECK(plan.quantity == core::QuantityId{core::Quantity::water_level});
  CHECK(plan.title == "Water level");
  CHECK(plan.datum == core::VerticalDatum::navd88);
  CHECK(plan.stations == 4);
  CHECK(not plan.lists_awaited);
  CHECK((plan.covers ==
         std::optional{must(view::run_times(
             rig.pairs.inputs(), {.layer = rig.coast, .station = 0}))}));
  // In the run's order, each with the pair that Details has.
  REQUIRE(plan.pairs.size() == 3);
  CHECK(std::ranges::all_of(plan.pairs, [&](const app::StationPair& pair) {
    return view::pairing_of(rig.pairs.inputs(), pair.run, plan.quantity) ==
           view::Pairing{pair.gauge};
  }));
  // Two stations at one gauge are one question.
  REQUIRE(plan.tasks.size() == 2);
  CHECK(plan.tasks[0].pairs == Places{0, 2});
  CHECK(plan.tasks[1].pairs == Places{1});
  CHECK(plan.tasks[0].requests == 1);
  const auto* const question = std::get_if<PairQuestion>(&plan.tasks[0].data);
  REQUIRE(question != nullptr);
  CHECK((question->range == plan.tasks[0].within));

  SECTION("less of the time") {
    const core::Time from = five_days().begin() + 24h;
    const AllStationsPlan part = must(
        app::all_stations_plan(asked(rig, {.from = from, .to = from + 24h})));
    CHECK(app::same_pairs(plan, part));
    CHECK((part.tasks[0].within.begin() == from));
    CHECK((part.tasks[0].within.end() == from + 24h + 1ms));
    const auto* const asks = std::get_if<PairQuestion>(&part.tasks[0].data);
    REQUIRE(asks != nullptr);
    CHECK((asks->range == part.tasks[0].within));
    CHECK(app::same_series(*asks, *question));
    // No pair is looked for again.
    CHECK(app::over_another_time(plan,
                                 asked(rig, {.from = from, .to = from + 24h}))
              .tasks == part.tasks);
  }
  SECTION("a time that the run does not have") {
    const core::Time from = five_days().end() + 24h;
    const AllStationsPlan none = must(
        app::all_stations_plan(asked(rig, {.from = from, .to = from + 24h})));
    CHECK(std::ranges::all_of(none.tasks, [](const GaugeTask& task) {
      return std::holds_alternative<app::NothingModeled>(task.data) and
             task.requests == 0;
    }));
  }
  SECTION("a gauge that is known to have none keeps its stations") {
    auto later = asked(rig);
    app::note_without(later.inputs,
                      {.series = question->series, .range = question->range});
    const AllStationsPlan known = must(app::all_stations_plan(later));
    CHECK(app::same_pairs(plan, known));
    CHECK(known.tasks[0].data == app::GaugeData{app::KnownToHaveNone{}});
    CHECK(known.tasks[0].requests == 0);
    // Unless another one is near.
    later.inputs.tolerance = must(view::PairingTolerance::make(2'000)).length();
    const AllStationsPlan next = must(app::all_stations_plan(later));
    REQUIRE(next.pairs.size() == 3);
    CHECK(next.pairs[0].gauge.station == plan.pairs[1].gauge.station);
    CHECK(next.tasks.size() == 1);
  }
  SECTION("another shift, or another datum picked, is another comparison") {
    auto picked = asked(rig);
    picked.picked = core::coops::Datum::mllw;
    CHECK(not app::same_pairs(plan, must(app::all_stations_plan(picked))));
    mov::test::app::shift(rig.projects, rig.coast, 0.5, 0h);
    CHECK(not app::same_pairs(plan, must(app::all_stations_plan(asked(rig)))));
  }
}

TEST_CASE("a gauge of a file asks nothing", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  const view::LayerId loggers = mov::test::app::add_table(
      rig.projects, mov::test::app::run_at({at_gauge(0)}),
      QStringLiteral("My gauges"));
  const AllStationsPlan plan = must(app::all_stations_plan(asked(rig)));
  REQUIRE(plan.tasks.size() == 1);
  CHECK(plan.tasks[0].data == app::GaugeData{app::InFile{}});
  CHECK(plan.tasks[0].requests == 0);
  REQUIRE(plan.layers.size() == 2);
  CHECK(plan.layers[1].first == loggers);
}

TEST_CASE("there is no plan without a run", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  auto of_gauges = asked(rig);
  of_gauges.run = mov::test::app::add_table(
      rig.projects, mov::test::app::run_at({at_gauge(0)}),
      QStringLiteral("My gauges"));
  of_gauges.inputs = rig.pairs.inputs();
  CHECK(not app::all_stations_plan(of_gauges).has_value());
  rig.projects.remove(1);
  auto gone = asked(rig);
  CHECK(not app::all_stations_plan(gone).has_value());
}

TEST_CASE("a list that is to come can change the pairs",
          "[app][all_stations]") {
  const AllStationsRig rig{{at_gauge(0)}, 1};
  auto early = asked(rig);
  std::get<view::NetworkGauges<mov::test::app::Usgs>>(early.inputs.gauges) =
      view::Pending{};
  CHECK(must(app::all_stations_plan(early)).lists_awaited);
}
