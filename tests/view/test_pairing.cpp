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
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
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
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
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
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using mov::test::view::Usgs;
using t::water_level;
using view::LayerId;
using view::PairedBy;
using view::Pairing;
using view::StationRef;
using namespace std::chrono_literals;

namespace {

const core::QuantityId wind_speed{Quantity::wind_speed};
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
/// What the rule makes of within_reach: its first, and whether that has the
/// run's datum where a nearer one of its step has not.
Pairing paired_with(const std::vector<view::Nearby>& reach,
                    const view::ComparedWith& against = water_level) {
  const view::Nearby& first = reach.front();
  const bool passed_nearer =
      std::ranges::any_of(reach, [&first](const view::Nearby& other) {
        return other.as == first.as and other.distance < first.distance;
      });
  return view::Paired{.station = first.station,
                      .distance = first.distance,
                      .by = std::get<PairedBy>(first.as),
                      .against = against,
                      .nearest_with = passed_nearer ? first.on : std::nullopt};
}
std::optional<Partner> partner(const view::PairingInputs& inputs,
                               const view::ProjectStationRef& run,
                               const core::QuantityId& quantity = water_level) {
  return partner_of(pair_of(inputs, run, quantity));
}

/// The `count` days from the one given on.
core::TimeRange days(int year, int month, int day, int count) {
  const std::chrono::sys_days first{std::chrono::year{year} / month / day};
  return core::TimeRange::make(first, first + std::chrono::days{count}).value();
}

/// What is named where the rule gives none.
std::optional<view::Nearby> beyond(const view::PairingInputs& inputs,
                                   const view::ProjectStationRef& run) {
  return view::nearest_beyond(inputs, run, water_level);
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
  const std::vector<view::Nearby> reach =
      view::within_reach(inputs, t::station(1), water_level);
  REQUIRE(reach.size() == 3);
  CHECK(pair_of(inputs, t::station(1)) == paired_with(reach));
  CHECK(reach[1].station == StationRef{t::coops("8729840")});
  CHECK(reach[2].station == StationRef{t::ndbc("PCLF1")});

  inputs.layers.pop_back();
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::coops("8729840"), .by = PairedBy::known_gauge});

  t::network<Coops>(inputs.gauges) = view::Unavailable{};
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
      .without = {{{.gauge = t::ndbc("PCLF1"), .series = Quantity::water_level},
                   {days(2020, 9, 1, 30)}}}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::ndbc("PNSF1"), .by = PairedBy::possible_gauge});
  // Of the one quantity.
  CHECK(partner(inputs, t::station(1), wind_speed) ==
        Partner{.station = t::ndbc("PCLF1"), .by = PairedBy::possible_gauge});
  CHECK(view::shown_runs_beside(inputs, t::ndbc("PCLF1"), water_level).empty());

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
                                 std::move(observed))},
        .gauges = t::none_installed()};
  };
  CHECK(partner(with(t::as_read(file)), t::station(1)) == std::nullopt);
  CHECK(partner(with(stated(Quantity::water_level)), t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(partner(with(stated(Quantity::air_pressure)), t::station(1)) ==
        std::nullopt);

  // The run's side as well.
  view::PairingInputs inputs{
      .layers = {t::layer(1, view::LayerRole::model, t::as_read(file)),
                 t::observations(2, {here()})},
      .gauges = t::none_installed()};
  CHECK(view::pairing_of(inputs, t::station(1), water_level) == std::nullopt);
  CHECK(view::pairing_of(inputs, t::station(1), unknown) == std::nullopt);
  CHECK(view::within_reach(inputs, t::station(1), unknown).empty());
  inputs.layers[0] =
      t::layer(1, view::LayerRole::model, stated(Quantity::water_level));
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

TEST_CASE("a file of the user's own without the run's time is passed over",
          "[view][pairing][own_time]") {
  const auto september = [](int year) {
    const std::chrono::sys_days day{std::chrono::year{year} / 9 / 13};
    return view::NotThen{
        .days = core::ValidRange::make({.first = day, .last = day}).value()};
  };
  view::PairingInputs inputs{
      .layers = {t::run_in(2020, 1, {here()}),
                 t::observations_in(2008, 2, {here()}),
                 t::observations_in(2020, 3, {t::north_of(here(), 60)})},
      .gauges = t::installed({.coops = {{.id = "8729840",
                                         .place = t::north_of(here(), 5),
                                         .says = t::observes_levels}}})};
  const auto without_layer = [&inputs](std::uint32_t id) {
    std::erase_if(inputs.layers, [id](const view::PairingLayer& layer) {
      return layer.id == LayerId{id};
    });
  };
  // The next own one, before a gauge that is nearer.
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(3), .by = PairedBy::own_file});
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).empty());
  CHECK(view::shown_runs_beside(inputs, t::station(3), water_level).size() ==
        1);
  const std::vector<view::Nearby> reach =
      view::within_reach(inputs, t::station(1), water_level);
  REQUIRE(reach.size() == 3);
  CHECK(reach.back() == view::Nearby{.station = t::station(2),
                                     .distance = t::meters(0),
                                     .as = september(2008)});

  SECTION("then for a gauge") {
    without_layer(3);
    CHECK(partner(inputs, t::station(1)) ==
          Partner{.station = t::coops("8729840"), .by = PairedBy::known_gauge});
  }
  SECTION("and with nobody left it is named") {
    without_layer(3);
    inputs.gauges = t::installed({});
    CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
    CHECK(must(beyond(inputs, t::station(1))).as ==
          std::variant<PairedBy, view::NotThen>{september(2008)});
  }
  SECTION("but not where the user chose it") {
    inputs.manual = {{t::station(1), t::station(2)}};
    CHECK(partner(inputs, t::station(1)) ==
          Partner{.station = t::station(2), .by = PairedBy::user});
    CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).size() ==
          1);
  }
  SECTION("nor once the user moves its times to the run's") {
    const auto file = t::table(
        std::array{here()}, {t::level()}, 1,
        core::Time{std::chrono::sys_days{std::chrono::year{2008} / 9 / 13}});
    const auto later = std::chrono::sys_days{std::chrono::year{2020} / 9 / 13} -
                       std::chrono::sys_days{std::chrono::year{2008} / 9 / 13};
    inputs.layers[1] = t::layer(
        2, view::LayerRole::observations,
        view::AdjustedTable{
            file, t::settings(*file, {.later = later, .columns = {{}}})});
    CHECK(partner(inputs, t::station(1)) ==
          Partner{.station = t::station(2), .by = PairedBy::own_file});
  }
}

TEST_CASE("a file's gap over the run's time is none of its data",
          "[view][pairing][own_time]") {
  // Four hours each; the run is the second one's.
  const auto of_hours = [](std::vector<std::optional<double>> values) {
    return t::as_read(t::table(
        std::array{here()},
        {{.quantity = water_level, .values = {std::move(values)}}}, 4));
  };
  const auto run =
      t::table(std::array{here()}, {t::level()}, 1, t::first_time + 1h);
  const auto beside = [&](std::vector<std::optional<double>> values) {
    return pair_of(
        {.layers = {t::layer(1, view::LayerRole::model, t::as_read(run)),
                    t::layer(2, view::LayerRole::observations,
                             of_hours(std::move(values)))},
         .gauges = t::installed({})},
        t::station(1));
  };
  CHECK(std::holds_alternative<view::Paired>(
      beside({std::nullopt, 0.1, std::nullopt, std::nullopt})));
  CHECK(beside({0.1, std::nullopt, 0.1, 0.1}) == Pairing{view::NoneNear{}});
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
  CHECK(view::shown_runs_beside(inputs, far, water_level).size() == 1);
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).empty());
  // The list for the user is the rule's.
  CHECK(
      view::within_reach(inputs, t::station(1), water_level).front().station ==
      StationRef{t::station(2)});

  inputs.manual = {{t::station(1), std::nullopt}};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::UnpairedByUser{}});
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).empty());
}

TEST_CASE("a pair whose station is gone says so, and why", "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {here()}),
                 t::run(3, {here()})},
      .gauges = t::installed({})};
  t::network<Coops>(inputs.gauges) = view::Unavailable{};
  const auto why = [&inputs](const StationRef& chosen) {
    inputs.manual = {{t::station(1), chosen}};
    const auto gone = std::get<view::PairGone>(pair_of(inputs, t::station(1)));
    CHECK(gone.chosen == chosen);
    CHECK(view::shown_runs_beside(inputs, chosen, water_level).empty());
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
  CHECK(view::shown_runs_beside(inputs, t::station(1), water_level).empty());
}

TEST_CASE("the tolerance is inclusive, and what is beyond is named",
          "[view][pairing]") {
  const core::Location gauge = t::north_of(here(), 250);
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {gauge})},
      .gauges = t::none_installed(),
      .tolerance = core::distance(here(), gauge)};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});

  inputs.tolerance = t::meters(249);
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
  CHECK(beyond(inputs, t::station(1)) ==
        view::Nearby{.station = t::station(2),
                     .distance = core::distance(here(), gauge),
                     .as = PairedBy::own_file});

  inputs.layers.pop_back();
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
  CHECK(beyond(inputs, t::station(1)) == std::nullopt);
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
  CHECK(must(beyond(inputs, t::station(1))).station ==
        StationRef{t::coops("8729840")});
}

TEST_CASE("the nearest is found on the other side of the earth",
          "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {t::at(-30.4, 92.7)})},
      .gauges = t::none_installed(),
      .tolerance = t::meters(0)};
  CHECK(must(beyond(inputs, t::station(1))).station ==
        StationRef{t::station(2)});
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
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).size() ==
        1);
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
  // The order of the networks is the application's, and given.
  std::ranges::reverse(inputs.network_order);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::usgs("USGS-02378500"),
                .by = PairedBy::known_gauge});
  CHECK(view::shown_runs_beside(inputs, t::coops("8729840"), water_level)
            .empty());
}

TEST_CASE("a hidden layer of observations pairs, a hidden run is not listed",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {here()})}};
  inputs.layers[1].shown = false;
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).size() ==
        1);
  inputs.layers[0].shown = false;
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(view::shown_runs_beside(inputs, t::station(2), water_level).empty());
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
        view::shown_runs_beside(inputs, t::station(2), water_level)
            .at(run)
            .stations |
        std::views::transform(
            [](const view::RunStation& s) { return s.station.station; }));
  };
  const auto beside =
      view::shown_runs_beside(inputs, t::station(2), water_level);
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

  const auto now = view::shown_runs_beside(inputs, t::station(2), water_level);
  CHECK(view::drawn_station(now[0], std::nullopt).station == t::station(5, 3));
  CHECK(view::drawn_station(now[0], t::station(5, 0)).station ==
        t::station(5, 0));
  CHECK(view::drawn_station(now[0], t::station(5, 1)).station ==
        t::station(5, 3));
}

TEST_CASE("of stations at one place the first of the run comes first",
          "[view][pairing]") {
  // Enough of them that a sort which is not stable would show.
  const std::vector<core::Location> places(40, t::north_of(here(), 10));
  const view::PairingInputs inputs{
      .layers = {t::run(1, places), t::observations(2, {here()})},
      .manual = {{t::station(1, 39), t::station(2)}}};
  const auto beside =
      view::shown_runs_beside(inputs, t::station(2), water_level);
  REQUIRE(beside.size() == 1);
  const std::vector<view::RunStation>& stations = beside[0].stations;
  REQUIRE(stations.size() == places.size());
  const core::Length distance = core::distance(places[0], here());
  CHECK(stations[0] == view::RunStation{.station = t::station(1, 39),
                                        .distance = distance,
                                        .by = PairedBy::user});
  CHECK(std::ranges::equal(
      stations | std::views::drop(1), std::views::iota(0U, 39U), {},
      std::identity{}, [distance](std::uint32_t i) {
        return view::RunStation{.station = t::station(1, i),
                                .distance = distance,
                                .by = PairedBy::own_file};
      }));
}

TEST_CASE("a run of currents is compared by its speed first",
          "[view][pairing]") {
  // No network observes a current's speed.
  const core::Unit speed{core::SpeedUnit::meter_per_second};
  const auto tokens = [](const view::PairingLayer& run) {
    return core::to_vector(view::compared_quantities(run.stations()) |
                           std::views::transform([](const core::QuantityId& q) {
                             return std::string{core::token(q)};
                           }));
  };
  const t::TestColumn u{.quantity = Quantity::current_u, .unit = speed};
  const t::TestColumn v{.quantity = Quantity::current_v, .unit = speed};
  CHECK(tokens(t::run(1, {here()}, {u, v})) ==
        std::vector<std::string>{"current_speed", "current_u", "current_v"});
  // Without the other there is no speed.
  CHECK(tokens(t::run(1, {here()}, {v})) ==
        std::vector<std::string>{"current_v"});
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
  CHECK(view::compared_quantities(inputs.layers[0].stations()) ==
        std::vector<core::QuantityId>{water_level, wind_speed, Quantity::wind_u,
                                      Quantity::wind_v});
  CHECK(view::quantities_beside(inputs, t::station(2)) ==
        std::vector<core::QuantityId>{water_level, Quantity::wind_v});
  std::ranges::reverse(inputs.layers);
  CHECK(view::quantities_beside(inputs, t::station(2)) ==
        std::vector<core::QuantityId>{water_level, Quantity::wind_v});
}

namespace {

/// What is asked at Pensacola's gauge, which is on `datums`, of runs on
/// `on` beside it.
view::CoopsWish asked_beside(
    std::string_view datums,
    const std::vector<std::optional<VerticalDatum>>& on,
    const std::optional<core::coops::Datum>& picked = std::nullopt) {
  const std::string says =
      std::format(R"({{"observed":["six_minute"],{}}})", datums);
  view::PairingInputs inputs{
      .gauges = t::installed(
          {.coops = {{.id = "8729840", .place = here(), .says = says}}})};
  std::ranges::transform(on, std::back_inserter(inputs.layers),
                         [id = 1U](std::optional<VerticalDatum> d) mutable {
                           return t::run(id++, {here()}, {t::level(d)});
                         });
  REQUIRE(view::shown_runs_beside(inputs, t::coops("8729840"), water_level)
              .size() == on.size());
  return std::get<view::CoopsChoice>(
             must(view::observed_choice(inputs, t::coops("8729840"),
                                        water_level, days(2020, 9, 1, 30),
                                        picked))
                 .first)
      .wish();
}

}  // namespace

TEST_CASE("the first datum of the runs that the gauge has leads",
          "[view][pairing]") {
  using enum VerticalDatum;
  using core::coops::Datum;
  constexpr std::string_view with_navd88 =
      R"("datums_offered":["MSL","MLLW","NAVD88"],"datums":{"MLLW":-0.2,"NAVD88":-0.09})";
  const auto of = [](const view::CoopsWish& wish) {
    return std::pair{wish.datum, wish.datum_by};
  };
  using view::DatumBy;
  // Not stated, a station's own zero: they leave it to the next.
  CHECK(of(asked_beside(with_navd88, {std::nullopt, stnd, navd88, mllw})) ==
        std::pair{Datum::navd88, DatumBy::follows_run});
  // CO-OPS has no NGVD29.
  CHECK(of(asked_beside(with_navd88, {ngvd29, navd88})) ==
        std::pair{Datum::navd88, DatumBy::follows_run});
  CHECK(of(asked_beside(R"("datums_offered":["MSL","MLLW"],
                           "datums":{"MLLW":-0.2})",
                        {navd88, mllw})) ==
        std::pair{Datum::mllw, DatumBy::follows_run});
  CHECK(of(asked_beside(with_navd88, {stnd, ngvd29})) ==
        std::pair{Datum::msl, DatumBy::by_default});
  CHECK(of(asked_beside(with_navd88, {navd88}, Datum::mllw)) ==
        std::pair{Datum::mllw, DatumBy::user});
}

TEST_CASE("what is asked of a partner", "[view][pairing]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}), t::observations(2, {here()})}};
  const auto asked = [&inputs](const StationRef& of,
                               const core::QuantityId& quantity) {
    return view::observed_choice(inputs, of, quantity, days(2020, 9, 1, 30),
                                 std::nullopt);
  };
  CHECK(asked(t::station(2), water_level) ==
        view::ObservedChoice{.first =
                                 view::ProjectStation{.ref = t::station(2)}});
  CHECK(asked(t::station(2), wind_speed) == std::nullopt);
  CHECK(asked(t::station(1), water_level) == std::nullopt);
  CHECK(asked(t::coops("8729840"), water_level) == std::nullopt);
}

namespace {

constexpr std::string_view heights_on_navd88 =
    R"({"series":[{"id":"00000000000000000000000000000001",
    "parameter":"62620","statistic":"00011","primary":true,
    "first":"2001-01-01","last":"2026-10-14"}]})";

}  // namespace

TEST_CASE("a gauge starts on the datum of the run beside it",
          "[view][pairing]") {
  using enum VerticalDatum;
  using core::coops::Datum;
  const auto starts_on = [](std::string_view says,
                            const std::vector<std::optional<VerticalDatum>>& on,
                            view::RunsAgainstTide against_tide = {}) {
    view::PairingInputs inputs{
        .gauges = t::installed(
            {.coops = {{.id = "8729840", .place = here(), .says = says}}}),
        .against_tide = std::move(against_tide)};
    std::ranges::transform(
        on, std::back_inserter(inputs.layers),
        [id = std::uint32_t{0}](std::optional<VerticalDatum> datum) mutable {
          return t::run(++id, {here()}, {t::level(datum)});
        });
    return view::datum_beside(inputs, t::coops("8729840"),
                              days(2020, 9, 1, 30));
  };
  constexpr std::string_view levels =
      R"({"observed":["six_minute"],"predictions":"any_interval",
          "datums_offered":["MSL","MLLW","NAVD88"],
          "datums":{"MLLW":-0.2,"NAVD88":-0.09}})";
  CHECK(starts_on(levels, {navd88}) == view::DatumBeside{Datum::navd88});
  CHECK(starts_on(levels, {std::nullopt, mllw, navd88}) ==
        view::DatumBeside{Datum::mllw});
  // The gauge's own default, which nobody chose.
  CHECK(starts_on(levels, {std::nullopt, stnd}) ==
        view::DatumBeside{view::NoDatumBeside{}});
  CHECK(starts_on(levels, {}) == view::DatumBeside{view::NoDatumBeside{}});
  // Beside its tide it is the water level's, too.
  CHECK(starts_on(levels, {navd88}, {LayerId{1}}) ==
        view::DatumBeside{Datum::navd88});

  // A run of wind has no datum, and no other network has the choice.
  const view::PairingInputs others{
      .layers = {t::run(
          1, {here()},
          {{.quantity = wind_speed,
            .unit = core::Unit{core::SpeedUnit::meter_per_second}},
           t::level(navd88)})},
      .gauges = t::installed({.usgs = {{.id = "USGS-08474395",
                                        .place = here(),
                                        .says = heights_on_navd88}}})};
  CHECK(view::datum_beside(others, t::usgs("USGS-08474395"),
                           days(2020, 9, 1, 30)) ==
        view::DatumBeside{view::NoDatumBeside{}});
}

TEST_CASE("a gauge can be led by one run, shown or hidden", "[view][pairing]") {
  constexpr std::string_view levels =
      R"({"observed":["six_minute"],"datums_offered":["MSL","MLLW","NAVD88"],
          "datums":{"MLLW":-0.2,"NAVD88":-0.09}})";
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}, {t::level(VerticalDatum::navd88)}),
                 t::run(2, {here()}, {t::level(VerticalDatum::mllw)})},
      .gauges = t::installed(
          {.coops = {{.id = "8729840", .place = here(), .says = levels}}})};
  inputs.layers[1].shown = GENERATE(true, false);
  const auto starts_on = [](const view::PairingInputs& with) {
    return view::datum_beside(with, t::coops("8729840"), days(2020, 9, 1, 30));
  };
  CHECK(starts_on(inputs) == view::DatumBeside{core::coops::Datum::navd88});
  CHECK(starts_on(view::led_by(inputs, LayerId{2})) ==
        view::DatumBeside{core::coops::Datum::mllw});
  CHECK(starts_on(view::led_by(inputs, LayerId{9})) ==
        view::DatumBeside{view::NoDatumBeside{}});
}

TEST_CASE("a gauge's datum is undecided while a run near it has no pair yet",
          "[view][pairing][pending]") {
  constexpr std::string_view levels =
      R"({"observed":["six_minute"],"datums_offered":["MSL","NAVD88"],
          "datums":{"NAVD88":-0.09}})";
  const auto starts_on = [levels](const core::Location& run) {
    view::PairingInputs inputs{
        .layers = {t::run(1, {run}, {t::level(VerticalDatum::navd88)})},
        .gauges = t::installed(
            {.coops = {{.id = "8729840", .place = here(), .says = levels}}})};
    // A site of theirs can be nearer to the run.
    t::network<Usgs>(inputs.gauges) = view::Pending{};
    return view::datum_beside(inputs, t::coops("8729840"),
                              days(2020, 9, 1, 30));
  };
  CHECK(starts_on(here()) == view::DatumBeside{view::Undecided{}});
  CHECK(starts_on(t::north_of(here(), 5000.0)) ==
        view::DatumBeside{view::NoDatumBeside{}});
}

// ---- The time of the run ----------------------------------------------------

namespace {

/// A site with gage heights in the days given.
constexpr std::string_view since_2013 =
    R"({"series":[{"id":"00000000000000000000000000000001",
    "parameter":"00065","statistic":"00011","primary":true,
    "first":"2013-05-01","last":"2026-10-14"}]})";
constexpr std::string_view until_2014 =
    R"({"series":[{"id":"00000000000000000000000000000001",
    "parameter":"00065","statistic":"00011","primary":true,
    "first":"2007-10-01","last":"2014-01-31"}]})";

/// Two sites 26 m from each other, as USGS-02291001 and USGS-02291000 are; the
/// first is where the run's station is.
view::PairingInputs beside_two_sites(int year) {
  return {.layers = {t::run_in(year, 1, {here()})},
          .gauges = t::installed({.usgs = {{.id = "USGS-02291000",
                                            .place = t::north_of(here(), 26),
                                            .says = until_2014},
                                           {.id = "USGS-02291001",
                                            .place = here(),
                                            .says = since_2013}}})};
}

const view::NotThen from_2013{
    .days =
        core::ValidRange::make(
            {.first = std::chrono::sys_days{std::chrono::year{2013} / 5 / 1},
             .last = std::nullopt})
            .value()};

}  // namespace

TEST_CASE("a gauge without data at the run's time is no partner",
          "[view][pairing][time]") {
  const view::PairingInputs inputs = beside_two_sites(2008);
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::usgs("USGS-02291000"),
                .by = PairedBy::known_gauge});
  CHECK(view::shown_runs_beside(inputs, t::usgs("USGS-02291001"), water_level)
            .empty());
  // It is named, last, with its days: the user may still pick it.
  const auto reach = view::within_reach(inputs, t::station(1), water_level);
  REQUIRE(reach.size() == 2);
  CHECK(pair_of(inputs, t::station(1)) == paired_with(reach));
  CHECK(reach[1] == view::Nearby{.station = t::usgs("USGS-02291001"),
                                 .distance = core::Length{},
                                 .as = from_2013});

  view::PairingInputs picked = inputs;
  picked.manual = {{t::station(1), t::usgs("USGS-02291001")}};
  CHECK(partner(picked, t::station(1)) ==
        Partner{.station = t::usgs("USGS-02291001"), .by = PairedBy::user});
  CHECK(view::observed_choice(picked, t::usgs("USGS-02291001"), water_level,
                              must(view::run_times(picked, t::station(1))),
                              std::nullopt)
            .has_value());
}

TEST_CASE("each station of a run is paired by its own time",
          "[view][pairing][time]") {
  view::PairingInputs inputs = beside_two_sites(2008);
  inputs.layers.push_back(t::run_in(2020, 2, {here()}));
  // It is newer than the catalog, and the site still reported then.
  inputs.layers.push_back(t::run_in(2027, 3, {here()}));
  const Partner newer{.station = t::usgs("USGS-02291001"),
                      .by = PairedBy::known_gauge};
  CHECK(partner(inputs, t::station(1)) != newer);
  CHECK(partner(inputs, t::station(2)) == newer);
  CHECK(partner(inputs, t::station(3)) == newer);
  CHECK(view::shown_runs_beside(inputs, newer.station, water_level).size() ==
        2);
}

TEST_CASE("with none at the run's time the nearest is named with its days",
          "[view][pairing][time]") {
  const view::PairingInputs inputs = beside_two_sites(1999);
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
  CHECK(beyond(inputs, t::station(1)) ==
        view::Nearby{.station = t::usgs("USGS-02291001"),
                     .distance = core::Length{},
                     .as = from_2013});
}

TEST_CASE("none at one time is not none ever", "[view][pairing][time]") {
  const auto buoys = t::installed(
      {.ndbc = {{.id = "42040", .place = here()},
                {.id = "42041", .place = t::north_of(here(), 50)}}});
  view::PairingInputs inputs{
      .layers = {t::run_in(2005, 1, {here()}), t::run_in(2024, 2, {here()})},
      .gauges = buoys};
  auto& without = inputs.without[{.gauge = t::ndbc("42040"),
                                  .series = Quantity::water_level}];
  without.push_back(days(2005, 9, 1, 30));
  CHECK(must(partner(inputs, t::station(1))).station ==
        StationRef{t::ndbc("42041")});
  CHECK(must(partner(inputs, t::station(2))).station ==
        StationRef{t::ndbc("42040")});
  // A part of the time: there may be some in the rest of it.
  without = {days(2005, 9, 14, 30)};
  CHECK(must(partner(inputs, t::station(1))).station ==
        StationRef{t::ndbc("42040")});
}

// ---- The datum of the run (decision 157) ------------------------------------

namespace {

constexpr std::string_view levels_on_navd88 =
    R"({"observed":["six_minute"],"datums_offered":["MSL","NAVD88"],
        "datums":{"NAVD88":0.109}})";

const view::RunDatum on_navd88 =
    must(view::RunDatum::of(VerticalDatum::navd88));

/// A run on `datum` at a site that says `site`, 7 m from a CO-OPS gauge with
/// NAVD88.
view::PairingInputs at_brazos_santiago(std::optional<VerticalDatum> datum,
                                       std::string_view site) {
  return {
      .layers = {t::run(1, {here()},
                        {t::level(datum), {.quantity = wind_speed}})},
      .gauges = t::installed(
          {.coops = {{.id = "8779749",
                      .place = t::north_of(here(), 7),
                      .says = levels_on_navd88}},
           .usgs = {{.id = "USGS-08474395", .place = here(), .says = site}}})};
}

view::Paired pair_at(const view::PairingInputs& inputs) {
  return std::get<view::Paired>(pair_of(inputs, t::station(1)));
}

}  // namespace

TEST_CASE("a gauge on the run's datum goes before a nearer one without",
          "[view][pairing][datum]") {
  const view::PairingInputs inputs =
      at_brazos_santiago(VerticalDatum::navd88, t::gage_height);
  const view::Paired pair = pair_at(inputs);
  CHECK(pair.station == StationRef{t::coops("8779749")});
  CHECK(pair.by == PairedBy::known_gauge);
  CHECK(pair.nearest_with == on_navd88);
  // The list and the other side say the same, and it is asked for on that
  // datum.
  const auto reach = view::within_reach(inputs, t::station(1), water_level);
  REQUIRE(reach.size() == 2);
  CHECK(reach[0].station == pair.station);
  CHECK(reach[0].on == on_navd88);
  CHECK(reach[1].on == std::nullopt);
  CHECK(view::shown_runs_beside(inputs, pair.station, water_level).size() == 1);
  CHECK(view::shown_runs_beside(inputs, t::usgs("USGS-08474395"), water_level)
            .empty());
  const view::ObservedChoice asked = must(view::observed_choice(
      inputs, pair.station, water_level, days(2020, 9, 1, 30), std::nullopt));
  CHECK(std::get<view::CoopsChoice>(asked.first).wish().datum ==
        core::coops::Datum::navd88);
}

TEST_CASE("without a datum in common, or with one at both, the nearest",
          "[view][pairing][datum]") {
  const auto site = [](const view::PairingInputs& inputs) {
    const view::Paired pair = pair_at(inputs);
    CHECK(pair.nearest_with == std::nullopt);
    return pair.station == StationRef{t::usgs("USGS-08474395")};
  };
  CHECK(site(at_brazos_santiago(std::nullopt, t::gage_height)));
  CHECK(site(at_brazos_santiago(VerticalDatum::stnd, t::gage_height)));
  // CO-OPS has no NGVD29 either.
  CHECK(site(at_brazos_santiago(VerticalDatum::ngvd29, t::gage_height)));
  CHECK(site(at_brazos_santiago(VerticalDatum::navd88, heights_on_navd88)));
}

TEST_CASE("the user's file goes before a gauge on the run's datum",
          "[view][pairing][datum]") {
  view::PairingInputs inputs =
      at_brazos_santiago(VerticalDatum::navd88, t::gage_height);
  inputs.layers.push_back(
      t::observations(2, {t::north_of(here(), 20), t::north_of(here(), 30)}));
  CHECK(pair_at(inputs).station == StationRef{t::station(2, 0)});
}

// ---- Against the predicted tide (decision 160) ------------------------------

namespace {

const view::ComparedWith the_tide{view::PredictedTide{}};
constexpr std::string_view level_and_tide_on_navd88 =
    R"({"observed":["six_minute","hourly"],"predictions":"any_interval",
        "datums_offered":["MSL","MLLW","NAVD88"],
        "datums":{"MLLW":-0.2,"NAVD88":0.109}})";

/// Two runs at one place, the second against the tide. The gauge near by
/// measures, and one farther only predicts. NDBC may have a level.
view::PairingInputs one_against_the_tide(int year = 2020) {
  const std::vector<t::TestColumn> columns{t::level(),
                                           {.quantity = wind_speed}};
  return {.layers = {t::run_in(year, 1, {here()}, columns),
                     t::run_in(year, 2, {here()}, columns)},
          .gauges = t::installed(
              {.coops = {{.id = "8729840",
                          .place = t::north_of(here(), 10),
                          .says = R"({"observed":["six_minute"],"met":["wind"],
                                  "predictions":"hilo_only"})"},
                         {.id = "8729841",
                          .place = t::north_of(here(), 50),
                          .says = t::predicts_only}},
               .usgs = {{.id = "USGS-02378500",
                         .place = t::north_of(here(), 20),
                         .says = t::gage_height}},
               .ndbc = {{.id = "PCLF1", .place = here()}}}),
          .against_tide = {LayerId{2}}};
}
Partner the_predictor() {
  return {.station = t::coops("8729841"), .by = PairedBy::known_gauge};
}

}  // namespace

TEST_CASE("a run against the tide pairs with a gauge that predicts it",
          "[view][pairing][tide]") {
  // Of any time: a prediction exists before the gauge did.
  const view::PairingInputs inputs = one_against_the_tide(GENERATE(1950, 2020));
  const auto measured = std::get<view::Paired>(pair_of(inputs, t::station(1)));
  CHECK(measured.station == StationRef{t::coops("8729840")});
  CHECK(measured.against == view::ComparedWith{water_level});
  const auto tide = std::get<view::Paired>(pair_of(inputs, t::station(2)));
  CHECK(partner_of(tide) == the_predictor());
  CHECK(tide.against == the_tide);
  // Its wind is still compared with the wind.
  const auto wind =
      std::get<view::Paired>(pair_of(inputs, t::station(2), wind_speed));
  CHECK(wind.station == StationRef{t::coops("8729840")});
  CHECK(wind.against == view::ComparedWith{wind_speed});

  const auto beside = [&inputs](std::string_view id) {
    return view::shown_runs_beside(inputs, t::coops(id), water_level);
  };
  REQUIRE(beside("8729841").size() == 1);
  CHECK(beside("8729841").front().layer == LayerId{2});
  CHECK(beside("8729841").front().against == the_tide);
  REQUIRE(beside("8729840").size() == 1);
  CHECK(beside("8729840").front().layer == LayerId{1});
  CHECK(view::quantities_beside(inputs, t::coops("8729841")) ==
        std::vector<core::QuantityId>{water_level});
}

TEST_CASE("a station that only predicts is the partner for the tide alone",
          "[view][pairing][tide]") {
  view::PairingInputs inputs = one_against_the_tide();
  inputs.against_tide.clear();
  const auto reach = view::within_reach(inputs, t::station(2), water_level);
  CHECK_FALSE(std::ranges::contains(reach, StationRef{t::coops("8729841")},
                                    &view::Nearby::station));
  inputs.manual = {{t::station(2), t::coops("8729841")}};
  CHECK(must(partner(inputs, t::station(2))).station ==
        StationRef{t::coops("8729840")});
}

TEST_CASE("neither files nor a chosen gauge without predictions have the tide",
          "[view][pairing][tide]") {
  view::PairingInputs inputs = one_against_the_tide();
  inputs.layers.push_back(t::observations_in(2020, 3, {here()}));
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(3), .by = PairedBy::own_file});
  CHECK(partner(inputs, t::station(2)) == the_predictor());
  inputs.manual = {{t::station(2), t::usgs("USGS-02378500")}};
  CHECK(partner(inputs, t::station(2)) == the_predictor());
  inputs.manual = {{t::station(2), t::station(3)}};
  CHECK(partner(inputs, t::station(2)) == the_predictor());
  inputs.manual = {{t::station(2), t::coops("8729841")}};
  CHECK(partner(inputs, t::station(2)) ==
        Partner{.station = t::coops("8729841"), .by = PairedBy::user});
  inputs.manual = {{t::station(2), std::nullopt}};
  CHECK(pair_of(inputs, t::station(2)) == Pairing{view::UnpairedByUser{}});
}

TEST_CASE("the tide waits for CO-OPS alone, and names the next that has it",
          "[view][pairing][tide]") {
  view::PairingInputs inputs = one_against_the_tide();
  t::network<Usgs>(inputs.gauges) = view::Pending{};
  t::network<Ndbc>(inputs.gauges) = view::Pending{};
  CHECK(partner(inputs, t::station(2)) == the_predictor());
  inputs.tolerance = t::meters(30);
  CHECK(pair_of(inputs, t::station(2)) == Pairing{view::NoneNear{}});
  CHECK(must(beyond(inputs, t::station(2))).station == the_predictor().station);
  t::network<Coops>(inputs.gauges) = view::Pending{};
  CHECK(pair_of(inputs, t::station(2)) == Pairing{view::Undecided{}});
}

TEST_CASE("the level and the tide of a gauge are asked for on one datum",
          "[view][pairing][tide]") {
  const view::PairingInputs inputs{
      .layers = {t::run(1, {here()}, {t::level(VerticalDatum::mllw)}),
                 t::run(2, {here()}, {t::level(VerticalDatum::navd88)})},
      .gauges = t::installed({.coops = {{.id = "8729840",
                                         .place = here(),
                                         .says = level_and_tide_on_navd88}}}),
      .against_tide = {LayerId{2}}};
  const auto asked = [&inputs](const view::ComparedWith& what) {
    return must(view::observed_choice(inputs, t::coops("8729840"), what,
                                      days(2020, 9, 1, 30), std::nullopt));
  };
  const auto beside =
      view::shown_runs_beside(inputs, t::coops("8729840"), water_level);
  REQUIRE(beside.size() == 2);
  const view::ObservedChoice level = asked(beside[0].against);
  const view::ObservedChoice tide = asked(beside[1].against);
  const auto wish = [](const view::ObservedChoice& c) {
    return std::get<view::CoopsChoice>(c.first).wish();
  };
  CHECK(wish(level).product ==
        core::coops::ProductChoice{core::coops::ObservedVsPredicted{
            .grid = core::coops::PairedGrid::six_minute}});
  CHECK(wish(tide).product ==
        core::coops::ProductChoice{core::coops::PredictedLevel{
            .interval = core::coops::PredictionInterval::six}});
  CHECK(tide.if_none == std::nullopt);
  CHECK(wish(level).datum == core::coops::Datum::mllw);
  CHECK(wish(tide).datum == core::coops::Datum::mllw);
}

// ---- Catalogs that are still to come ----------------------------------------

TEST_CASE("a catalog that is still to come can decide a pair",
          "[view][pairing][pending]") {
  const view::PairingInputs all{
      .layers = {t::run(1, {here()})},
      .gauges = t::installed({.coops = {{.id = "8729840",
                                         .place = here(),
                                         .says = t::observes_levels}},
                              .ndbc = {{.id = "PCLF1", .place = here()}}})};
  const Partner gauge{.station = t::coops("8729840"),
                      .by = PairedBy::known_gauge};
  view::PairingInputs inputs = all;
  REQUIRE(partner(inputs, t::station(1)) == gauge);

  // A site can be nearer.
  t::network<Usgs>(inputs.gauges) = view::Pending{};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::Undecided{}});
  CHECK(view::shown_runs_beside(inputs, gauge.station, water_level).empty());
  CHECK(inputs != all);
  t::network<Usgs>(inputs.gauges) = view::Unavailable{};
  CHECK(partner(inputs, t::station(1)) == gauge);

  // One of NDBC never goes before a gauge that is known to have it.
  t::network<Ndbc>(inputs.gauges) = view::Pending{};
  CHECK(partner(inputs, t::station(1)) == gauge);
  t::network<Coops>(inputs.gauges) = view::Unavailable{};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::Undecided{}});
  t::network<Ndbc>(inputs.gauges) = view::Unavailable{};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::NoneNear{}});
}

TEST_CASE("the user's files and None wait for no catalog",
          "[view][pairing][pending]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}, {t::level(), {.quantity = wind_speed}}),
                 t::observations(2, {here()})}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2), .by = PairedBy::own_file});
  CHECK(pair_of(inputs, t::station(1), wind_speed) ==
        Pairing{view::Undecided{}});
  inputs.manual = {{t::station(1), std::nullopt}};
  CHECK(pair_of(inputs, t::station(1), wind_speed) ==
        Pairing{view::UnpairedByUser{}});
  // The one that the user chose may be in it.
  inputs.manual = {{t::station(1), t::coops("8729840")}};
  CHECK(pair_of(inputs, t::station(1)) == Pairing{view::Undecided{}});
}

TEST_CASE("the user's partner leaves what it does not have to the rule",
          "[view][pairing]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()}, {t::level(), {.quantity = wind_speed}}),
                 t::observations(2, {here(), here()},
                                 {{.quantity = water_level,
                                   .values = {{0.1}, {std::nullopt}}}})},
      .gauges = t::installed(
          {.coops = {{.id = "8729840",
                      .place = t::north_of(here(), 60),
                      .says = R"({"observed":["six_minute"],"met":["wind"]})"}},
           .usgs = {{.id = "USGS-02378500",
                     .place = t::north_of(here(), 5000),
                     .says = t::gage_height}}}),
      .manual = {{t::station(1), t::usgs("USGS-02378500")}}};
  const Partner wind_gauge{.station = t::coops("8729840"),
                           .by = PairedBy::known_gauge};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::usgs("USGS-02378500"), .by = PairedBy::user});
  CHECK(partner(inputs, t::station(1), wind_speed) == wind_gauge);
  CHECK(view::quantities_beside(inputs, t::usgs("USGS-02378500")) ==
        std::vector<core::QuantityId>{water_level});
  CHECK(view::quantities_beside(inputs, t::coops("8729840")) ==
        std::vector<core::QuantityId>{wind_speed});

  // A station of a file too, by its values.
  inputs.manual = {{t::station(1), t::station(2, 0)}};
  CHECK(partner(inputs, t::station(1), wind_speed) == wind_gauge);
  inputs.manual = {{t::station(1), t::station(2, 1)}};
  CHECK(partner(inputs, t::station(1)) ==
        Partner{.station = t::station(2, 0), .by = PairedBy::own_file});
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
    i.layers[0] =
        t::layer(1, view::LayerRole::model,
                 view::AdjustedTable{
                     file, t::settings(*file, {.later = 1h, .columns = {{}}})});
  }));
  CHECK(changed([](auto& i) { i.tolerance = t::meters(50); }));
  CHECK(
      changed([](auto& i) { i.manual.emplace(t::station(1), std::nullopt); }));
  CHECK(changed([](auto& i) { i.against_tide.insert(LayerId{1}); }));
  CHECK(changed([](auto& i) { i.gauges = {}; }));
  CHECK(changed([](auto& i) {
    i.without[{.gauge = t::ndbc("PCLF1"), .series = Quantity::water_level}]
        .push_back(days(2020, 9, 1, 30));
  }));
  CHECK(changed([](auto& i) { std::ranges::reverse(i.network_order); }));
}

// ---- Against a scan of every station ----------------------------------------

namespace {

/// Every station that has the quantity in the rule's order, whatever its
/// distance from `from`, by going through all of them.
std::vector<view::Nearby> scan(const view::PairingInputs& inputs,
                               core::Location from,
                               const view::ComparedWith& what,
                               const core::TimeRange& time,
                               std::optional<VerticalDatum> datum) {
  using Ranked = std::pair<view::Nearby, std::size_t>;
  std::vector<Ranked> all;
  const bool tide = std::holds_alternative<view::PredictedTide>(what);
  for (const view::PairingLayer& layer : inputs.layers) {
    const auto* const series =
        tide ? nullptr : layer.stations().find(water_level);
    if (layer.role != view::LayerRole::observations or series == nullptr) {
      continue;
    }
    for (std::uint32_t i = 0; i < layer.stations().size(); ++i) {
      const core::StationIndex station{i};
      const core::TimeSeries values = layer.stations().values(station, *series);
      if (not std::ranges::any_of(values.samples(), &core::Sample::is_value)) {
        continue;
      }
      // Each has one sample in these worlds.
      REQUIRE(values.size() == 1);
      const core::Time at = values.times().front();
      const auto day = std::chrono::floor<std::chrono::days>(at);
      all.push_back(
          {{.station = view::ProjectStationRef{.layer = layer.id, .station = i},
            .distance =
                core::distance(from, layer.stations().location(station)),
            .as =
                time.contains(at)
                    ? std::variant<PairedBy, view::NotThen>{PairedBy::own_file}
                    : std::variant<PairedBy, view::NotThen>{view::NotThen{
                          .days = core::ValidRange::make(
                                      {.first = day, .last = day})
                                      .value()}}},
           0});
    }
  }
  const view::GaugeSeries asked =
      tide ? view::GaugeSeries{view::PredictedTide{}}
           : view::GaugeSeries{Quantity::water_level};
  std::size_t rank = 0;
  view::for_each_listed_provider([&]<class P>() {
    ++rank;
    const io::Catalog<P>& catalog = t::installed_of<P>(inputs.gauges).catalog();
    for (const auto& gauge : catalog.entries()) {
      const view::Offer offer = view::ObservedOf<P>::offer(
          gauge.caps, asked,
          {.range = time, .listed = catalog.header().generated});
      const view::CatalogRef<P> ref{.id = gauge.station.id};
      if (std::holds_alternative<view::NotOffered>(offer) or
          inputs.without.contains({.gauge = ref, .series = asked})) {
        continue;
      }
      const auto* const then = std::get_if<view::NotThen>(&offer);
      const bool has_navd88 = [&] {
        if constexpr (std::same_as<P, Coops>) {
          return gauge.caps.datums_offered.contains(core::coops::Datum::navd88);
        } else if constexpr (std::same_as<P, Usgs>) {
          return std::ranges::any_of(
              gauge.caps.series.items(), [](const auto& series) {
                return series.parameter.view() == "62620";
              });
        } else {
          return false;
        }
      }();
      const PairedBy step = std::same_as<P, Ndbc> ? PairedBy::possible_gauge
                                                  : PairedBy::known_gauge;
      all.push_back(
          {{.station = ref,
            .distance = core::distance(from, gauge.station.location),
            .as = then != nullptr ? std::variant<PairedBy, view::NotThen>{*then}
                                  : std::variant<PairedBy, view::NotThen>{step},
            .on = datum == VerticalDatum::navd88 and has_navd88 and
                          then == nullptr
                      ? std::optional{on_navd88}
                      : std::nullopt},
           rank});
    }
  });
  const auto key = [](const Ranked& r) {
    const auto* const step = std::get_if<PairedBy>(&r.first.as);
    return std::tuple{step != nullptr ? static_cast<int>(*step) : 99,
                      r.first.on ? 0 : 1, r.first.distance, r.second,
                      r.first.station};
  };
  std::ranges::sort(all, {}, key);
  return core::to_vector(all | std::views::keys);
}

/// What the gauges of the worlds say: the one has no level, others none at the
/// run's time, or none on its datum; some predict the tide.
const std::vector<std::string_view> some_coops{
    "{}", t::observes_levels, levels_on_navd88, t::predicts_only,
    level_and_tide_on_navd88};
const std::vector<std::string_view> some_usgs{"{}", until_2014, t::gage_height,
                                              heights_on_navd88};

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
        id <= 2
            ? t::run(id, at,
                     {t::level(id == 1 ? std::optional{VerticalDatum::navd88}
                                       : std::nullopt)})
        : random.below(3) == 0
            ? t::observations_in(2008, id, at, {level_with_gaps(at.size())})
            : t::observations(id, at, {level_with_gaps(at.size())}));
    inputs.layers.back().shown = random.below(4) != 0;
  }
  const auto gauges = [&](std::string_view prefix,
                          const std::vector<std::string_view>& says) {
    std::vector<t::TestGauge> out;
    for (const core::Location& at : places()) {
      out.push_back({.id = std::format("{}{}", prefix, 10 + out.size()),
                     .place = at,
                     .says = says.at(random.below(says.size()))});
    }
    return out;
  };
  inputs.gauges = t::installed({.coops = gauges("87298", some_coops),
                                .usgs = gauges("USGS-023785", some_usgs),
                                .ndbc = gauges("420", {"{}"})});
  inputs.tolerance = t::meters(static_cast<double>(random.below(300)));
  // Some observations stay out, so that the gauges' turn comes.
  if (random.below(2) == 0) {
    std::erase_if(inputs.layers, [](const view::PairingLayer& l) {
      return l.role == view::LayerRole::observations;
    });
  }
  if (random.below(2) == 0) {
    inputs.without = {
        {{.gauge = t::ndbc("42010"), .series = Quantity::water_level},
         {days(2020, 9, 1, 30)}}};
  }
  inputs.manual = {{t::station(1, 0), std::nullopt},
                   {t::station(2, 0), t::ndbc("42010")}};
  if (random.below(3) == 0) {
    inputs.against_tide = {LayerId{random.below(2) == 0 ? 1U : 2U}};
  }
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
  const auto gauges = [&](std::string_view prefix,
                          const std::vector<std::string_view>& says) {
    return core::to_vector(
        std::views::iota(std::size_t{10}, 10 + (5 * random.below(9))) |
        std::views::transform([&](std::size_t i) {
          return t::TestGauge{.id = std::format("{}{}", prefix, i),
                              .place = place(),
                              .says = random.below(3) == 0
                                          ? says.at(random.below(says.size()))
                                          : "{}"};
        }));
  };
  view::PairingInputs inputs{
      .layers = {t::run(1, places(8), {t::level(VerticalDatum::navd88)})},
      .gauges = t::installed({.coops = gauges("87298", some_coops),
                              .usgs = gauges("USGS-023785", some_usgs),
                              // Every one of them may have the quantity.
                              .ndbc = random.below(3) == 0
                                          ? gauges("420", {"{}"})
                                          : std::vector<t::TestGauge>{}}),
      .tolerance = t::meters(static_cast<double>(random.below(300'000)))};
  if (random.below(3) == 0) {
    inputs.layers.push_back(t::observations(2, places(1 + random.below(3))));
  }
  if (random.below(3) == 0) {
    inputs.against_tide = {LayerId{1}};
  }
  return inputs;
}

/// What the water level of `run` is compared with.
view::ComparedWith what_of(const view::PairingInputs& inputs,
                           const view::ProjectStationRef& run) {
  return inputs.against_tide.contains(run.layer)
             ? view::ComparedWith{view::PredictedTide{}}
             : view::ComparedWith{water_level};
}

/// The datum of the run's water level.
std::optional<VerticalDatum> datum_of(const view::PairingInputs& inputs,
                                      const view::ProjectStationRef& run) {
  const auto layer =
      std::ranges::find(inputs.layers, run.layer, &view::PairingLayer::id);
  REQUIRE(layer != inputs.layers.end());
  const auto* const series = layer->stations().find(water_level);
  REQUIRE(series != nullptr);
  return series->meta().datum();
}

/// Every station of the runs of `inputs`.
std::vector<view::ProjectStationRef> run_stations(
    const view::PairingInputs& inputs) {
  std::vector<view::ProjectStationRef> out;
  for (const view::PairingLayer& layer : inputs.layers) {
    if (layer.role == view::LayerRole::model) {
      std::ranges::copy(layer.placed.places().refs(), std::back_inserter(out));
    }
  }
  return out;
}

core::Location place_of(const view::PairingInputs& inputs,
                        const view::ProjectStationRef& ref) {
  const auto layer =
      std::ranges::find(inputs.layers, ref.layer, &view::PairingLayer::id);
  REQUIRE(layer != inputs.layers.end());
  return layer->stations().location(core::StationIndex{ref.station});
}

}  // namespace

TEST_CASE("pairs are those of a scan, in any order of the layers",
          "[view][pairing][property]") {
  mov::test::view::SplitMix random{20261229};
  std::array<std::size_t, 4> by_step{};
  std::size_t not_then = 0;       // near, and at another time
  std::size_t passed_nearer = 0;  // for one on the run's datum
  std::size_t tides = 0;          // compared with the tide
  for (int round = 0; round < 120; ++round) {
    CAPTURE(round);
    const view::PairingInputs inputs =
        round % 2 == 0 ? random_inputs(random) : random_wide_inputs(random);
    view::PairingInputs reversed = inputs;
    std::ranges::reverse(reversed.layers);
    for (const view::ProjectStationRef& run : run_stations(inputs)) {
      const Pairing pairing = pair_of(inputs, run);
      REQUIRE(pair_of(reversed, run) == pairing);

      const std::vector<view::Nearby> all =
          scan(inputs, place_of(inputs, run), what_of(inputs, run),
               must(view::run_times(inputs, run)), datum_of(inputs, run));
      const auto within = [&all](core::Length radius) {
        return core::filter_map(all, [radius](const view::Nearby& p) {
          return p.distance <= radius ? std::optional{p} : std::nullopt;
        });
      };
      const std::vector<view::Nearby> reach = within(inputs.tolerance);
      REQUIRE(view::within_reach(inputs, run, water_level) == reach);
      if (const auto* const pair = std::get_if<view::Paired>(&pairing)) {
        ++by_step.at(static_cast<std::size_t>(pair->by));
      }
      if (inputs.manual.contains(run)) {
        continue;
      }
      const bool some = not reach.empty() and
                        std::holds_alternative<PairedBy>(reach.front().as);
      REQUIRE(pairing == (some ? paired_with(reach, what_of(inputs, run))
                               : Pairing{view::NoneNear{}}));
      if (some) {
        passed_nearer +=
            std::get<view::Paired>(pairing).nearest_with.has_value();
        tides += inputs.against_tide.contains(run.layer) ? 1U : 0U;
      }
      const auto nearest =
          std::ranges::min_element(all, {}, &view::Nearby::distance);
      REQUIRE(beyond(inputs, run) ==
              (nearest != all.end()
                   ? std::optional{within(nearest->distance + inputs.tolerance)
                                       .front()}
                   : std::nullopt));
      not_then += not reach.empty() and not some ? 1U : 0U;
    }
  }
  // The worlds were rich enough to try every step.
  CHECK(std::ranges::all_of(by_step, [](std::size_t n) { return n > 5; }));
  CHECK(not_then > 5);
  CHECK(passed_nearer > 5);
  CHECK(tides > 5);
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
      const std::vector<view::Nearby> all =
          scan(inputs, place_of(inputs, run), what_of(inputs, run),
               must(view::run_times(inputs, run)), datum_of(inputs, run));
      std::ranges::transform(all, std::inserter(observed, observed.end()),
                             &view::Nearby::station);
      const auto layer =
          std::ranges::find(inputs.layers, run.layer, &view::PairingLayer::id);
      const auto partner_here = partner(inputs, run);
      if (layer->shown and partner_here) {
        forward.emplace_back(partner_here->station, run);
      }
    }
    for (const StationRef& gauge : observed) {
      for (const view::RunBeside& run :
           view::shown_runs_beside(inputs, gauge, water_level)) {
        REQUIRE_FALSE(run.stations.empty());
        REQUIRE(run.against == what_of(inputs, run.stations.front().station));
        std::ranges::transform(run.stations, std::back_inserter(inverse),
                               [&gauge](const view::RunStation& s) {
                                 return std::pair{gauge, s.station};
                               });
      }
    }
    // A pair by hand can be with a gauge that had none when asked.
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

TEST_CASE("one run beside a gauge, whether it is shown or hidden",
          "[view][pairing][run_beside]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here(), t::north_of(here(), 30)}),
                 t::run(3, {t::north_of(here(), 9000)}),
                 t::observations(2, {here()})},
      .gauges = t::installed({})};
  const StationRef gauge = t::station(2);
  const auto beside = [&](std::uint32_t run) {
    return view::run_beside(inputs, LayerId{run}, gauge, water_level);
  };
  const view::BesideInRun near = beside(1);
  REQUIRE(std::holds_alternative<view::RunBeside>(near));
  CHECK(std::get<view::RunBeside>(near) ==
        view::shown_runs_beside(inputs, gauge, water_level).front());
  inputs.layers[0].shown = false;
  CHECK(view::shown_runs_beside(inputs, gauge, water_level).empty());
  CHECK(beside(1) == near);

  CHECK(beside(3) == view::BesideInRun{view::NoneNear{}});
  // Neither a run nor there.
  CHECK(beside(2) == view::BesideInRun{view::NoneNear{}});
  CHECK(beside(9) == view::BesideInRun{view::NoneNear{}});
  CHECK(
      view::run_beside(inputs, LayerId{1}, gauge, core::Quantity::wind_speed) ==
      view::BesideInRun{view::NoneNear{}});
  // Not of a run's own station.
  CHECK(view::run_beside(inputs, LayerId{1}, t::station(3), water_level) ==
        view::BesideInRun{view::NoneNear{}});
}

TEST_CASE("a run beside a gauge is undecided while a catalog is to come",
          "[view][pairing][run_beside]") {
  view::PairingInputs inputs{
      .layers = {t::run(1, {here()})},
      .gauges = t::installed({.usgs = {{.id = "USGS-02378501",
                                        .place = t::north_of(here(), 40),
                                        .says = t::gage_height}}})};
  const StationRef gauge = t::usgs("USGS-02378501");
  const auto beside = [&] {
    return view::run_beside(inputs, LayerId{1}, gauge, water_level);
  };
  CHECK(std::holds_alternative<view::RunBeside>(beside()));
  t::network<Coops>(inputs.gauges) = view::Pending{};
  CHECK(beside() == view::BesideInRun{view::Undecided{}});
  inputs.layers.front().shown = false;
  CHECK(beside() == view::BesideInRun{view::Undecided{}});
}
