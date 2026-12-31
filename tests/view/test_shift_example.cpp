// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a shift comes to (mov/view/shift_example.hpp).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <optional>
#include <utility>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/shift_example.hpp"

namespace core = mov::core;
namespace view = mov::view;
using Catch::Matchers::WithinRel;
using mov::test::must;

namespace {

constexpr auto metric = core::UnitSystem::metric;
constexpr auto english = core::UnitSystem::english;

const view::ColumnExtremes extremes{
    .lowest = {.value = -0.5, .station = core::StationIndex{0}},
    .highest = {.value = 1.5, .station = core::StationIndex{3}}};

core::SeriesMeta level() {
  return core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                 .unit = core::LengthUnit::meter})
      .assume_datum(core::VerticalDatum::navd88)
      .value();
}

core::SeriesMeta of(core::Quantity quantity, core::Unit unit) {
  return core::SeriesMeta::make(
      {.quantity = quantity, .unit = std::move(unit)});
}

core::ColumnSettings moved(core::ColumnShift by) {
  return {.shift = std::move(by)};
}

}  // namespace

TEST_CASE("a shift's example is the highest value, in the display units",
          "[view][settings]") {
  const auto by = core::Length::in(0.5, core::LengthUnit::meter);
  const auto example = must(
      view::shift_example(extremes, level(), moved(core::Raise{by}), english));
  CHECK(example.station == core::StationIndex{3});
  CHECK_THAT(example.before, WithinRel(1.5 / 0.3048));
  CHECK_THAT(example.after, WithinRel(2.0 / 0.3048));
  CHECK(example.unit == std::optional<core::Unit>{core::LengthUnit::foot});
  // The datum stays, so it is nothing to tell.
  CHECK_FALSE(example.datums.has_value());
}

TEST_CASE("a shift's example names the two datums", "[view][settings]") {
  const core::Rebase rebase{
      .from = core::VerticalDatum::navd88,
      .by = core::Length::in(0.0, core::LengthUnit::meter),
      .onto = core::VerticalDatum::msl};
  const auto example =
      must(view::shift_example(extremes, level(), moved(rebase), metric));
  CHECK(example.before == example.after);
  CHECK(example.datums == std::optional{view::ShiftExample::Datums{
                              .before = core::VerticalDatum::navd88,
                              .after = core::VerticalDatum::msl}});
}

TEST_CASE("what is no height has its own unit in a shift's example",
          "[view][settings]") {
  const core::Unit knot{core::SpeedUnit::knot};
  const auto example = must(view::shift_example(
      extremes, of(core::Quantity::wind_speed, knot),
      moved(core::PlainOffset{.by = 2.0, .unit = knot}), metric));
  CHECK(example.before == 1.5);
  CHECK(example.after == 3.5);
  CHECK(example.unit == knot);
}

TEST_CASE("a scale has an example too", "[view][settings]") {
  const auto example =
      must(view::shift_example(extremes, level(), {.scale = 1.5}, metric));
  CHECK(example.before == 1.5);
  CHECK(example.after == 2.25);
  CHECK_FALSE(example.datums.has_value());
}

TEST_CASE("there is not always an example of a shift", "[view][settings]") {
  CHECK_FALSE(view::shift_example(extremes, level(), {}, metric));
  // No direction is the highest.
  CHECK_FALSE(view::shift_example(
      extremes, of(core::Quantity::wind_direction, core::degree()),
      moved(core::PlainOffset{.by = 2.0, .unit = core::degree()}), metric));
}
