// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which gauge stands beside a run's station, and the inverse
// (mov/view/pairing.hpp; docs/phase6-design.md section 3.4): the steps of the
// rule, its ties, the user's pairs, and both sides against a scan of every
// station.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "pairing_support.hpp"
#include "view_test_support.hpp"

namespace core = mov::core;
namespace io = mov::io;
namespace t = mov::test::pairing;
namespace view = mov::view;

using Catch::Matchers::WithinAbs;
using core::Quantity;
using core::VerticalDatum;
using mov::test::must;
using t::water_level;
using view::PairedBy;
using view::Pairing;
using view::StationRef;
using namespace std::chrono_literals;

namespace {

constexpr core::QuantityId wind_speed{Quantity::wind_speed};
const core::QuantityId unknown{core::GenericQuantity::value()};

core::Location here() { return t::at(30.4, -87.2); }

Pairing pair_of(const view::PairingInputs& inputs,
                const view::ProjectStationRef& run,
                const core::QuantityId& quantity = water_level) {
  return must(view::pairing_of(inputs, run, quantity));
}

/// The partner, and by which step.
struct Partner {
  StationRef station;
  PairedBy by;
  friend bool operator==(const Partner&, const Partner&) = default;
};
std::optional<Partner> partner_of(const Pairing& pairing) {
  const auto* const pair = std::get_if<view::Paired>(&pairing);
  return pair != nullptr
             ? std::optional{Partner{.station = pair->station, .by = pair->by}}
             : std::nullopt;
}
std::optional<Partner> partner(const view::PairingInputs& inputs,
                               const view::ProjectStationRef& run,
                               const core::QuantityId& quantity = water_level) {
  return partner_of(pair_of(inputs, run, quantity));
}

}  // namespace

TEST_CASE("the user's file, then a gauge that has it, then one that may",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}),
                 t::observations(2, {t::north_of(here(), 90)})},
      .gauges = t::installed(
          {.coops = {{.id = "8729840",
                      .place = t::north_of(here(), 60),
                      .says = t::observes_levels}},
           .ndbc = {{.id = "PCLF1", .place = t::north_of(here(), 5)}}})};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  const std::vector<view::Paired> reach =
      view::within_reach(inputs, t::station(1), water_level);
  REQUIRE(reach.size() == 3);
  CHECK(pair_of(inputs, t::station(1)) == Pairing{reach[0]});
  CHECK(reach[1].station == t::coops("8729840"));
  CHECK(reach[2].station == t::ndbc("PCLF1"));

  inputs.layers.pop_back();
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::coops("8729840"), .by = PairedBy::known_gauge});

  std::get<view::SharedGauges<core::provider::Coops>>(inputs.gauges).reset();
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::ndbc("PCLF1"), .by = PairedBy::possible_gauge});
}

TEST_CASE("a gauge that was asked and has none leaves its place to the next",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}, {t::level(), {.quantity = wind_speed}})},
      .gauges = t::installed(
          {.ndbc = {{.id = "PCLF1", .place = t::north_of(here(), 5)},
                    {.id = "PNSF1", .place = t::north_of(here(), 50)}}}),
      .without = {
          {.gauge = t::ndbc("PCLF1"), .quantity = Quantity::water_level}}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::ndbc("PNSF1"), .by = PairedBy::possible_gauge});
  // Of the one quantity.
  CHECK(partner(inputs, t::station(1), wind_speed) ==
        Partner{.station = t::ndbc("PCLF1"), .by = PairedBy::possible_gauge});
  CHECK(view::runs_beside(inputs, t::ndbc("PCLF1"), water_level).empty());

  // The user's own choice stands.
  inputs.manual = {{t::station(1), t::ndbc("PCLF1")}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::ndbc("PCLF1"), .by = PairedBy::user});
}

TEST_CASE("a gauge that does not offer the quantity is none",
          "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()})},
      .gauges = t::installed({.coops = {{.id = "8729840",
                                         .place = here(),
                                         .says = t::predicts_only}},
                              .usgs = {{.id = "USGS-02378500", .place = here()},
                                       {.id = "USGS-02378501",
                                        .place = t::north_of(here(), 40),
                                        .says = t::gage_height}}})};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::usgs("USGS-02378501"),
                .by = PairedBy::known_gauge});
}

TEST_CASE("pairs are of the series as the user states them",
          "[view][pairing]") {
  const auto file = t::table(std::array{here()}, {{.quantity = unknown}});
  const auto stated = [&file](Quantity quantity) {
    return view::AdjustedTable{
        file,
        t::settings(*file, {.columns = {{.stated = {.quantity = quantity}}}})};
  };
  const view::PairingLayer run = t::run(1, {here()});
  const auto with = [&run](view::AdjustedTable observed) {
    return view::PairingInputs{
        .layers = {run, t::layer(2, view::LayerRole::observations,
                                 std::move(observed))}};
  };
  CHECK(partner(with(t::as_read(file)), t::station(1)) == std::nullopt);
  CHECK(partner(with(stated(Quantity::water_level)), t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(partner(with(stated(Quantity::air_pressure)), t::station(1)) ==
        std::nullopt);

  // The run's side as well.
  view::PairingInputs inputs{
      .layers = {t::layer(1, view::LayerRole::model, t::as_read(file)),
                 t::observations(2, {here()})}};
  CHECK(view::pairing_of(inputs, t::station(1), water_level) == std::nullopt);
  CHECK(view::pairing_of(inputs, t::station(1), unknown) == std::nullopt);
  CHECK(view::within_reach(inputs, t::station(1), unknown).empty());
  inputs.layers[0].stations = stated(Quantity::water_level);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
}

TEST_CASE("a station whose column is all missing has not the quantity",
          "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}),
                 t::observations(2, {here(), t::north_of(here(), 30)},
                                 {{.quantity = water_level,
                                   .values = {{std::nullopt}, {0.2}}}})}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2, 1), .by = PairedBy::own_file});
}

TEST_CASE("the user's pair, and None, are over the rule", "[view][pairing]") {
  const StationRef far = t::station(2, 1);
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}),
                 t::observations(2, {here(), t::north_of(here(), 5000)})},
      .manual = {{t::station(1), far}}};
  const auto pair = std::get<view::Paired>(pair_of(inputs, t::station(1)));
  CHECK(pair.station == far);
  CHECK(pair.by == PairedBy::user);
  CHECK_THAT(pair.distance.as(core::LengthUnit::meter),
             WithinAbs(5000.0, 0.01));
  // Both sides, however far.
  CHECK(view::runs_beside(inputs, far, water_level).size() == 1);
  CHECK(view::runs_beside(inputs, t::station(2), water_level).empty());
  // The list for the user is the rule's.
  CHECK(
      view::within_reach(inputs, t::station(1), water_level).front().station ==
      StationRef{t::station(2)});

  inputs.manual = {{t::station(1), std::nullopt}};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::UnpairedByUser{}});
  CHECK(view::runs_beside(inputs, t::station(2), water_level).empty());
}

TEST_CASE("a pair whose station is gone says so, and why", "[view][pairing]") {
  view::PairingInputs inputs{.layers = {t::run(1, {here()}),
                                        t::observations(2, {here()}),
                                        t::run(3, {here()})}};
  std::get<view::SharedGauges<core::provider::Ndbc>>(inputs.gauges) =
      std::get<view::SharedGauges<core::provider::Ndbc>>(t::installed({}));
  const auto why = [&inputs](const StationRef& chosen) {
    inputs.manual = {{t::station(1), chosen}};
    const auto gone = std::get<view::PairGone>(pair_of(inputs, t::station(1)));
    CHECK(gone.chosen == chosen);
    CHECK(view::runs_beside(inputs, chosen, water_level).empty());
    return gone.why;
  };
  CHECK(why(t::station(9)) == view::WhyGone::layer_removed);
  CHECK(why(t::station(2, 7)) == view::WhyGone::layer_removed);
  CHECK(why(t::station(3)) == view::WhyGone::used_as_run);
  CHECK(why(t::coops("8729840")) == view::WhyGone::no_catalog);
  CHECK(why(t::ndbc("PCLF1")) == view::WhyGone::not_in_catalog);
}

TEST_CASE("only a run's station has a partner, and never of a run",
          "[view][pairing]") {
  const view::PairingInputs inputs{.layers = {t::run(1, {here()}),
                                              t::run(2, {here()}),
                                              t::observations(3, {here()})}};
  CHECK(view::pairing_of(inputs, t::station(3), water_level) == std::nullopt);
  CHECK(view::pairing_of(inputs, t::station(4), water_level) == std::nullopt);
  CHECK(view::pairing_of(inputs, t::station(1, 1), water_level) ==
        std::nullopt);
  CHECK(view::pairing_of(inputs, t::station(1), wind_speed) == std::nullopt);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(3), .by = PairedBy::own_file});
  CHECK(view::runs_beside(inputs, t::station(1), water_level).empty());
}

TEST_CASE("the tolerance is inclusive, and what is beyond is named",
          "[view][pairing]") {
  const core::Location gauge = t::north_of(here(), 250);
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {gauge})},
      .tolerance = core::distance(here(), gauge)};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});

  inputs.tolerance = t::meters(249);
  const auto none = std::get<view::NoneNear>(pair_of(inputs, t::station(1)));
  CHECK(must(none.nearest) ==
        view::Paired{.station = t::station(2),
                     .distance = core::distance(here(), gauge),
                     .by = PairedBy::own_file});

  inputs.layers.pop_back();
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
}

TEST_CASE("the nearest beyond the tolerance follows the rule too",
          "[view][pairing]") {
  // NDBC's record of a gauge is a little nearer than the gauge.
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()})},
      .gauges = t::installed(
          {.coops = {{.id = "8729840",
                      .place = t::north_of(here(), 3050),
                      .says = t::observes_levels}},
           .ndbc = {{.id = "PCLF1", .place = t::north_of(here(), 3000)}}})};
  const auto none = std::get<view::NoneNear>(pair_of(inputs, t::station(1)));
  CHECK(must(none.nearest).station == t::coops("8729840"));
}

TEST_CASE("the nearest is found on the other side of the earth",
          "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {t::at(-30.4, 92.7)})},
      .tolerance = t::meters(0)};
  const auto none = std::get<view::NoneNear>(pair_of(inputs, t::station(1)));
  CHECK(must(none.nearest).station == StationRef{t::station(2)});
}

TEST_CASE("a pair across the antimeridian, and at a pole", "[view][pairing]") {
  const auto [run, gauge] =
      GENERATE(std::pair{std::pair{52.0, 179.9999}, std::pair{52.0, -179.9999}},
               std::pair{std::pair{52.0, -180.0}, std::pair{52.0, 180.0}},
               std::pair{std::pair{89.9999, 10.0}, std::pair{89.9999, -170.0}});
  const auto place = [](const std::pair<double, double>& p) {
    return t::at(p.first, p.second);
  };
  const view::PairingInputs inputs{
      .layers = {t::run(1, {place(run)}), t::observations(2, {place(gauge)})}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(view::runs_beside(inputs, t::station(2), water_level).size() == 1);
}

TEST_CASE("of equally near ones the first added layer, network, station",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(7, {here(), here()}),
                 t::observations(4, {here(), here()})},
      .gauges = t::installed(
          {.coops =
               {{.id = "8729840", .place = here(), .says = t::observes_levels},
                {.id = "8729841", .place = here(), .says = t::observes_levels}},
           .usgs = {{.id = "USGS-02378500",
                     .place = here(),
                     .says = t::gage_height}}})};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(4), .by = PairedBy::own_file});
  std::ranges::reverse(inputs.layers);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(4), .by = PairedBy::own_file});

  std::erase_if(inputs.layers, [](const view::PairingLayer& l) {
    return l.role == view::LayerRole::observations;
  });
  static_assert(view::display_order.front() ==
                view::network_of<core::provider::Coops>);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::coops("8729840"), .by = PairedBy::known_gauge});
}

TEST_CASE("a hidden layer of observations pairs, a hidden run is not listed",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {here()})}};
  inputs.layers[1].shown = false;
  CHECK(view::runs_beside(inputs, t::station(2), water_level).size() == 1);
  inputs.layers[0].shown = false;
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(view::runs_beside(inputs, t::station(2), water_level).empty());
  CHECK(view::quantities_beside(inputs, t::station(2)).empty());
}

TEST_CASE(
    "the runs beside a gauge: in the layers' order, its stations by "
    "distance",
    "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {
          t::run(5, {t::north_of(here(), 60), t::north_of(here(), 20),
                     t::north_of(here(), -20), t::north_of(here(), 9000)}),
          t::observations(2, {here()}), t::run(1, {here()}),
          t::run(6, {t::north_of(here(), 400)})}};
  const auto stations_of = [&inputs](std::size_t run) {
    return core::to_vector(
        view::runs_beside(inputs, t::station(2), water_level).at(run).stations |
        std::views::transform(
            [](const view::RunStation& s) { return s.station.station; }));
  };
  const auto beside = view::runs_beside(inputs, t::station(2), water_level);
  REQUIRE(beside.size() == 2);
  CHECK(beside[0].layer == view::LayerId{5});
  CHECK(beside[1].layer == view::LayerId{1});
  const auto near = stations_of(0);
  REQUIRE(near.size() == 3);
  CHECK(near.back() == 0);

  // The user's first, however far; and one that they put elsewhere is gone.
  inputs.manual = {{t::station(5, 3), t::station(2)},
                   {t::station(5, 1), std::nullopt},
                   {t::station(5, 99), t::station(2)}};
  CHECK(stations_of(0) == std::vector<std::uint32_t>{3, 2, 0});

  const auto now = view::runs_beside(inputs, t::station(2), water_level);
  CHECK(view::drawn_station(now[0], std::nullopt).station == t::station(5, 3));
  CHECK(view::drawn_station(now[0], t::station(5, 0)).station ==
        t::station(5, 0));
  CHECK(view::drawn_station(now[0], t::station(5, 1)).station ==
        t::station(5, 3));
}

TEST_CASE("what is compared: no direction, what a network observes first",
          "[view][pairing]") {
  const core::Unit speed{core::SpeedUnit::meter_per_second};
  const std::vector<t::TestColumn> columns{
      {.quantity = Quantity::wind_u, .unit = speed},
      {.quantity = Quantity::wind_v, .unit = speed},
      {.quantity = unknown},
      t::level()};
  view::PairingInputs inputs{
      .layers = {
          t::run(1, {here()}, columns), t::run(3, {here()}),
          t::observations(2, {here()},
                          {{.quantity = Quantity::wind_v}, t::level()})}};
  CHECK(view::compared_quantities(inputs.layers[0].stations) ==
        std::vector<core::QuantityId>{water_level, wind_speed, Quantity::wind_u,
                                      Quantity::wind_v});
  CHECK(view::quantities_beside(inputs, t::station(2)) ==
        std::vector<core::QuantityId>{water_level, Quantity::wind_v});
  std::ranges::reverse(inputs.layers);
  CHECK(view::quantities_beside(inputs, t::station(2)) ==
        std::vector<core::QuantityId>{water_level, Quantity::wind_v});
}

TEST_CASE("the first run on a datum of more than one station leads",
          "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}),
                 t::run(2, {here()}, {t::level(VerticalDatum::stnd)}),
                 t::run(3, {here()}, {t::level(VerticalDatum::navd88)}),
                 t::run(4, {here()}, {t::level(VerticalDatum::msl)})},
      .gauges = t::installed({.coops = {{.id = "8729840",
                                         .place = here(),
                                         .says = R"({"observed":["six_minute"],
          "datums_offered":["MSL","NAVD88"],"datums":{"NAVD88":-0.09}})"}}})};
  const auto beside =
      view::runs_beside(inputs, t::coops("8729840"), water_level);
  REQUIRE(beside.size() == 4);
  const auto run_datum = view::datum_to_follow(inputs, beside, water_level);
  CHECK(run_datum == VerticalDatum::navd88);
  CHECK(view::datum_to_follow(inputs, std::span{beside}.first(2),
                              water_level) == std::nullopt);

  const view::MemberChoice asked = must(view::observed_choice(
      inputs, t::coops("8729840"), water_level, {.run = run_datum}));
  CHECK(std::get<view::CoopsChoice>(asked).wish().datum ==
        core::coops::Datum::navd88);
}

TEST_CASE("what is asked of a partner", "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {here()})}};
  const auto asked = [&inputs](const StationRef& of,
                               const core::QuantityId& quantity) {
    return view::observed_choice(inputs, of, quantity, {});
  };
  CHECK(asked(t::station(2), water_level) ==
        view::MemberChoice{view::ProjectStation{.ref = t::station(2)}});
  CHECK(asked(t::station(2), wind_speed) == std::nullopt);
  CHECK(asked(t::station(1), water_level) == std::nullopt);
  CHECK(asked(t::coops("8729840"), water_level) == std::nullopt);
}

TEST_CASE("the time to ask for is the station's, moved", "[view][pairing]") {
  const auto file = t::table(std::array{here()}, {t::level()}, 5);
  const view::PairingInputs inputs{
      .layers = {t::layer(
          1, view::LayerRole::model,
          {file, t::settings(*file, {.later = 6h, .columns = {{}}})})}};
  const core::TimeRange range = must(view::run_times(inputs, t::station(1)));
  CHECK(range.begin() == t::first_time + 6h);
  CHECK(range.end() == t::first_time + 10h + 1ms);
  CHECK(view::run_times(inputs, t::station(1, 1)) == std::nullopt);
  CHECK(view::run_times(inputs, t::station(2)) == std::nullopt);
}

TEST_CASE("equal inputs are those that make equal pairs", "[view][pairing]") {
  const auto file = t::table(std::array{here()}, {t::level()});
  const view::PairingInputs inputs{
      .layers = {t::layer(1, view::LayerRole::model, t::as_read(file))},
      .gauges = t::installed({})};
  CHECK(inputs == view::PairingInputs{inputs});
  const auto changed = [&inputs](auto change) {
    view::PairingInputs other = inputs;
    change(other);
    return other != inputs;
  };
  CHECK(changed(
      [](auto& i) { i.layers[0].role = view::LayerRole::observations; }));
  CHECK(changed([](auto& i) { i.layers[0].shown = false; }));
  CHECK(changed([&file](auto& i) {
    i.layers[0].stations = view::AdjustedTable{
        file, t::settings(*file, {.later = 1h, .columns = {{}}})};
  }));
  CHECK(changed([](auto& i) { i.tolerance = t::meters(50); }));
  CHECK(
      changed([](auto& i) { i.manual.emplace(t::station(1), std::nullopt); }));
  CHECK(changed([](auto& i) { i.gauges = {}; }));
  CHECK(changed([](auto& i) {
    i.without.insert(
        {.gauge = t::ndbc("PCLF1"), .quantity = Quantity::water_level});
  }));
}

// ---- Against a scan of every station ----------------------------------------

namespace {

/// Every partner that the rule allows for a station at `from`, whatever its
/// distance, by going through all of them.
std::vector<view::Paired> scan(const view::PairingInputs& inputs,
                               core::Location from, Quantity quantity) {
  using Ranked = std::pair<view::Paired, std::size_t>;
  std::vector<Ranked> all;
  for (const view::PairingLayer& layer : inputs.layers) {
    const auto* const series = layer.stations.find(quantity);
    if (layer.role != view::LayerRole::observations or series == nullptr) {
      continue;
    }
    for (std::uint32_t i = 0; i < layer.stations.size(); ++i) {
      if (layer.stations.has_value(core::StationIndex{i}, *series)) {
        all.push_back(
            {{.station =
                  view::ProjectStationRef{.layer = layer.id, .station = i},
              .distance = core::distance(
                  from, layer.stations.location(core::StationIndex{i})),
              .by = PairedBy::own_file},
             0});
      }
    }
  }
  std::size_t rank = 0;
  view::for_each_listed_provider([&]<class P>() {
    ++rank;
    const auto& network = std::get<view::SharedGauges<P>>(inputs.gauges);
    for (const auto& gauge : network->catalog().entries()) {
      const view::Offer offer =
          view::ObservedOf<P>::offer(gauge.caps, quantity);
      const StationRef ref = view::CatalogRef<P>{.id = gauge.station.id};
      if (offer != view::Offer::no and
          not inputs.without.contains({.gauge = ref, .quantity = quantity})) {
        all.push_back(
            {{.station = ref,
              .distance = core::distance(from, gauge.station.location),
              .by = offer == view::Offer::yes ? PairedBy::known_gauge
                                              : PairedBy::possible_gauge},
             rank});
      }
    }
  });
  std::ranges::sort(all, [](const Ranked& a, const Ranked& b) {
    return std::tie(a.first.by, a.first.distance, a.second, a.first.station) <
           std::tie(b.first.by, b.first.distance, b.second, b.first.station);
  });
  return core::to_vector(all | std::views::keys);
}

/// Runs, observations and gauges on a grid of 40 m around a place, so that
/// distances repeat and stations stand on each other.
view::PairingInputs random_inputs(mov::test::view::SplitMix& random) {
  const std::array centers{t::at(30.0, -88.0), t::at(52.0, 180.0),
                           t::at(-77.0, 0.0)};
  const core::Location center = centers.at(random.below(centers.size()));
  const auto place = [&random, center] {
    const auto steps = [&random] {
      return 40.0 * static_cast<double>(random.between(-6, 6));
    };
    const double cos_lat = 0.5;  // near enough for a grid
    const double east = steps() * t::degrees_per_meter / cos_lat;
    const double lon = center.lon() + east;
    return t::at(center.lat() + (steps() * t::degrees_per_meter),
                 lon > 180.0 ? lon - 360.0 : lon);
  };
  const auto places = [&] {
    std::vector<core::Location> out;
    std::ranges::generate_n(std::back_inserter(out),
                            static_cast<std::ptrdiff_t>(1 + random.below(12)),
                            place);
    return out;
  };
  const auto level_with_gaps = [&random](std::size_t n) {
    t::TestColumn column = t::level();
    std::ranges::generate_n(
        std::back_inserter(column.values), static_cast<std::ptrdiff_t>(n),
        [&random] {
          return std::vector<std::optional<double>>{
              random.below(3) == 0 ? std::nullopt : std::optional{1.0}};
        });
    return column;
  };
  view::PairingInputs inputs;
  for (std::uint32_t id = 1; id <= 5; ++id) {
    const std::vector<core::Location> at = places();
    inputs.layers.push_back(
        id <= 2 ? t::run(id, at)
                : t::observations(id, at, {level_with_gaps(at.size())}));
    inputs.layers.back().shown = random.below(4) != 0;
  }
  const auto gauges = [&](std::string_view prefix, std::string_view says) {
    std::vector<t::TestGauge> out;
    for (const core::Location& at : places()) {
      out.push_back({.id = std::format("{}{}", prefix, 10 + out.size()),
                     .place = at,
                     .says = random.below(3) == 0 ? "{}" : says});
    }
    return out;
  };
  inputs.gauges = t::installed({.coops = gauges("87298", t::observes_levels),
                                .usgs = gauges("USGS-023785", t::gage_height),
                                .ndbc = gauges("420", "{}")});
  inputs.tolerance = t::meters(static_cast<double>(random.below(300)));
  // Some observations stay out, so that the gauges' turn comes.
  if (random.below(2) == 0) {
    std::erase_if(inputs.layers, [](const view::PairingLayer& l) {
      return l.role == view::LayerRole::observations;
    });
  }
  if (random.below(2) == 0) {
    inputs.without = {
        {.gauge = t::ndbc("42010"), .quantity = Quantity::water_level}};
  }
  inputs.manual = {{t::station(1, 0), std::nullopt},
                   {t::station(2, 0), t::ndbc("42010")}};
  return inputs;
}

/// Runs, and a few stations that can be their partners, anywhere on the earth:
/// most of what is asked does not offer the quantity, and the nearest that does
/// may be beyond a pole or the antimeridian.
view::PairingInputs random_wide_inputs(mov::test::view::SplitMix& random) {
  const auto place = [&random] {
    const auto up_to = [&random](std::int64_t limit) {
      return static_cast<double>(random.between(-limit * 1000, limit * 1000)) /
             1000.0;
    };
    // One in four is within a degree of a pole, one in four of 180 degrees.
    switch (random.below(4)) {
      case 0:
        return t::at(random.below(2) == 0 ? 89.5 : -89.5, up_to(180));
      case 1:
        return t::at(up_to(80), random.below(2) == 0 ? 179.8 : -179.8);
      default:
        return t::at(up_to(80), up_to(180));
    }
  };
  const auto places = [&place](std::size_t n) {
    std::vector<core::Location> out;
    std::ranges::generate_n(std::back_inserter(out),
                            static_cast<std::ptrdiff_t>(n), place);
    return out;
  };
  const auto gauges = [&](std::string_view prefix, std::string_view says) {
    return core::to_vector(
        std::views::iota(std::size_t{10}, 10 + (5 * random.below(9))) |
        std::views::transform([&](std::size_t i) {
          return t::TestGauge{.id = std::format("{}{}", prefix, i),
                              .place = place(),
                              .says = random.below(4) == 0 ? says : "{}"};
        }));
  };
  view::PairingInputs inputs{
      .layers = {t::run(1, places(8))},
      .gauges = t::installed({.coops = gauges("87298", t::observes_levels),
                              .usgs = gauges("USGS-023785", t::gage_height),
                              // Every one of them may have the quantity.
                              .ndbc = random.below(3) == 0
                                          ? gauges("420", "{}")
                                          : std::vector<t::TestGauge>{}}),
      .tolerance = t::meters(static_cast<double>(random.below(300'000)))};
  if (random.below(3) == 0) {
    inputs.layers.push_back(t::observations(2, places(1 + random.below(3))));
  }
  return inputs;
}

/// Every station of the runs of `inputs`.
std::vector<view::ProjectStationRef> run_stations(
    const view::PairingInputs& inputs) {
  std::vector<view::ProjectStationRef> out;
  for (const view::PairingLayer& layer : inputs.layers) {
    if (layer.role == view::LayerRole::model) {
      std::ranges::copy(layer.places->refs(), std::back_inserter(out));
    }
  }
  return out;
}

core::Location place_of(const view::PairingInputs& inputs,
                        const view::ProjectStationRef& ref) {
  const auto layer =
      std::ranges::find(inputs.layers, ref.layer, &view::PairingLayer::id);
  REQUIRE(layer != inputs.layers.end());
  return layer->stations.location(core::StationIndex{ref.station});
}

}  // namespace

TEST_CASE("pairs are those of a scan, in any order of the layers",
          "[view][pairing][property]") {
  mov::test::view::SplitMix random{20261229};
  std::array<std::size_t, 4> by_step{};
  for (int round = 0; round < 120; ++round) {
    CAPTURE(round);
    const view::PairingInputs inputs =
        round % 2 == 0 ? random_inputs(random) : random_wide_inputs(random);
    view::PairingInputs reversed = inputs;
    std::ranges::reverse(reversed.layers);
    for (const view::ProjectStationRef& run : run_stations(inputs)) {
      const Pairing pairing = pair_of(inputs, run);
      REQUIRE(pair_of(reversed, run) == pairing);

      const std::vector<view::Paired> all =
          scan(inputs, place_of(inputs, run), Quantity::water_level);
      const auto within = [&all](core::Length radius) {
        return core::filter_map(all, [radius](const view::Paired& p) {
          return p.distance <= radius ? std::optional{p} : std::nullopt;
        });
      };
      const std::vector<view::Paired> reach = within(inputs.tolerance);
      REQUIRE(view::within_reach(inputs, run, water_level) == reach);
      if (const auto* const pair = std::get_if<view::Paired>(&pairing)) {
        ++by_step.at(static_cast<std::size_t>(pair->by));
      }
      if (inputs.manual.contains(run)) {
        continue;
      }
      if (not reach.empty()) {
        REQUIRE(pairing == Pairing{reach.front()});
      } else {
        const auto nearest =
            std::ranges::min_element(all, {}, &view::Paired::distance);
        REQUIRE(pairing ==
                Pairing{view::NoneNear{
                    .nearest = nearest != all.end()
                                   ? std::optional{within(nearest->distance +
                                                          inputs.tolerance)
                                                       .front()}
                                   : std::nullopt}});
      }
    }
  }
  // The worlds were rich enough to try every step.
  CHECK(std::ranges::all_of(by_step, [](std::size_t n) { return n > 5; }));
}

TEST_CASE("a gauge has the runs' stations that have it, and no other",
          "[view][pairing][property]") {
  mov::test::view::SplitMix random{42};
  std::size_t pairs = 0;
  for (int round = 0; round < 120; ++round) {
    CAPTURE(round);
    const view::PairingInputs inputs =
        round % 2 == 0 ? random_inputs(random) : random_wide_inputs(random);
    // From the runs' side: station by partner, of the runs that are shown.
    std::vector<std::pair<StationRef, view::ProjectStationRef>> forward;
    std::vector<std::pair<StationRef, view::ProjectStationRef>> inverse;
    std::set<StationRef> observed;
    for (const view::ProjectStationRef& run : run_stations(inputs)) {
      const std::vector<view::Paired> all =
          scan(inputs, place_of(inputs, run), Quantity::water_level);
      std::ranges::transform(all, std::inserter(observed, observed.end()),
                             &view::Paired::station);
      const auto layer =
          std::ranges::find(inputs.layers, run.layer, &view::PairingLayer::id);
      const auto partner_here = partner(inputs, run);
      if (layer->shown and partner_here) {
        forward.emplace_back(partner_here->station, run);
      }
    }
    for (const StationRef& gauge : observed) {
      for (const view::RunBeside& run :
           view::runs_beside(inputs, gauge, water_level)) {
        REQUIRE_FALSE(run.stations.empty());
        std::ranges::transform(run.stations, std::back_inserter(inverse),
                               [&gauge](const view::RunStation& s) {
                                 return std::pair{gauge, s.station};
                               });
      }
    }
    // A pair by hand can be with a gauge that the rule leaves out.
    std::erase_if(forward, [&observed](const auto& pair) {
      return not observed.contains(pair.first);
    });
    std::ranges::sort(forward);
    std::ranges::sort(inverse);
    REQUIRE(inverse == forward);
    pairs += forward.size();
  }
  CHECK(pairs > 100);
}
