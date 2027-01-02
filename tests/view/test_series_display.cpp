// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the Details panel shows of fetched series (mov/view/series_display.hpp;
// docs/gui-design.md §4.4, §4.7): the series in the display units, the
// residual of a pair, the tiles, the count and the interval, and the labels.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "view_test_support.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Approx;
using mov::test::must;
using view::InputRole;
using view::SeriesRole;
using view::TileKind;

namespace {

const core::Time t0{std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};

/// A series of `values` every six minutes from t0; nullopt is Missing.
core::TimeSeries series(
    core::QuantityId quantity, const std::vector<std::optional<double>>& values,
    std::optional<core::Unit> unit = core::LengthUnit::meter,
    std::string label = {}) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < values.size(); ++i) {
    times.push_back(t0 + 6min * static_cast<int>(i));
    samples.push_back(
        values[i]
            .and_then([](double v) { return core::Sample::of(v); })
            .value_or(core::Sample{core::Missing{}}));
  }
  auto made = core::TimeSeries::make(
      std::move(times), std::move(samples),
      core::SeriesMeta::make({.quantity = std::move(quantity),
                              .label = std::move(label),
                              .unit = std::move(unit)}));
  REQUIRE(made.has_value());
  return *std::move(made);
}

core::TimeSeries at_mllw(core::TimeSeries s) {
  auto shifted = std::move(s).assume_datum(core::VerticalDatum::mllw);
  REQUIRE(shifted.has_value());
  return *std::move(shifted);
}

/// Column `k` of a file, with one value of `quantity`.
view::SeriesInput column(std::size_t k, core::QuantityId quantity, double value,
                         InputRole role = InputRole::other) {
  return {.series = series(std::move(quantity), {value},
                           core::SpeedUnit::meter_per_second),
          .role = role,
          .surface = std::nullopt,
          .origin = view::FromColumn{core::ColumnIndex{k}}};
}

/// `quantity` as it is computed from columns `u` and `v` of the file.
view::SeriesInput computed(core::QuantityId quantity, std::size_t u,
                           std::size_t v, double value) {
  return {.series = series(std::move(quantity), {value},
                           core::SpeedUnit::meter_per_second),
          .role = InputRole::other,
          .surface = std::nullopt,
          .origin = view::FromComponents{
              {core::ColumnIndex{u}, core::ColumnIndex{v}}}};
}

std::vector<core::QuantityId> quantities(const view::DisplayedSeries& shown) {
  return core::to_vector(shown.series |
                         std::views::transform([](const view::ShownSeries& s) {
                           return s.series().meta().quantity();
                         }));
}

std::vector<bool> visible(const view::DisplayedSeries& shown) {
  return core::to_vector(shown.series |
                         std::views::transform(&view::ShownSeries::visible));
}

}  // namespace

TEST_CASE("a series' label says how it was moved", "[view][series_display]") {
  const view::DisplayedSeries shown = view::display_series(
      {{.series = at_mllw(series(core::Quantity::water_level, {0.5, 1.25})),
        .role = view::InputRole::observed,
        .surface = std::nullopt,
        .note = {.moved = "raised 0.12 m"}},
       {.series =
            at_mllw(series(core::Quantity::water_level_prediction, {0.5, 1.0})),
        .role = view::InputRole::predicted,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  REQUIRE(shown.series.size() == 3);
  CHECK(shown.series[0].note() == view::SeriesNote{.moved = "raised 0.12 m"});
  CHECK(view::series_label(shown.series[0]) == "Observed");
  CHECK(shown.series[1].note().empty());
  // The residual is as wrong or right as the two it is made of.
  CHECK(shown.series[2].note() ==
        view::SeriesNote{.moved = "observed raised 0.12 m"});
}

TEST_CASE("the series of a run are not measured, and take colors in turn",
          "[view][series_display]") {
  const auto level =
      at_mllw(series(core::Quantity::water_level, {0.5, 1.25, 0.75}));
  const auto waves = series(core::Quantity::wave_height, {1.0, 2.0, 3.0});
  const view::DisplayedSeries shown = view::display_series(
      {{.series = level, .role = InputRole::model, .surface = std::nullopt},
       {.series = waves, .role = InputRole::model, .surface = std::nullopt}},
      core::UnitSystem::metric);
  REQUIRE(shown.series.size() == 2);
  CHECK(shown.series[0].role() == SeriesRole::model);
  CHECK(view::series_label(shown.series[0]) == "Water level");
  // Behind the colors of what is observed, predicted and their difference.
  CHECK(shown.series[0].color() == view::SeriesColor{3});
  CHECK(shown.series[1].color() == view::SeriesColor{4});
  REQUIRE_FALSE(shown.tiles.empty());
  CHECK(shown.tiles[0].kind != TileKind::peak_observed);
}

TEST_CASE("a gauge: observed, predicted, the residual and the pair's tiles",
          "[view][series_display]") {
  const auto observed = at_mllw(
      series(core::Quantity::water_level, {0.5, 1.25, std::nullopt, 0.75}));
  const auto predicted = at_mllw(
      series(core::Quantity::water_level_prediction, {0.5, 1.0, 1.0, 1.5}));
  const view::DisplayedSeries shown =
      view::display_series({{.series = observed,
                             .role = InputRole::observed,
                             .surface = std::nullopt},
                            {.series = predicted,
                             .role = InputRole::predicted,
                             .surface = std::nullopt}},
                           core::UnitSystem::metric);

  REQUIRE(shown.series.size() == 3);
  CHECK(shown.series[0].series() == observed);
  CHECK(shown.series[1].series() == predicted);
  CHECK(shown.series[2].role() == SeriesRole::residual);
  CHECK_FALSE(shown.series[2].visible());
  CHECK(shown.series[0].visible());
  CHECK(view::series_label(shown.series[2]) == "Residual");
  CHECK(shown.values == 3);
  CHECK(shown.interval == core::Time::duration{6min});

  REQUIRE(shown.tiles.size() == 3);
  CHECK(shown.tiles[0].kind == TileKind::peak_observed);
  CHECK(shown.tiles[0].value == 1.25);
  CHECK(shown.tiles[0].at == t0 + 6min);
  CHECK(shown.tiles[0].series == 0);
  CHECK(shown.tiles[2].series == 2);
  CHECK(shown.tiles[1].kind == TileKind::peak_predicted);
  CHECK(shown.tiles[1].value == 1.5);
  // Residuals 0, 0.25, Missing, -0.75: the largest is the negative one.
  CHECK(shown.tiles[2].kind == TileKind::largest_residual);
  CHECK(shown.tiles[2].value == Approx(-0.75));
  CHECK(shown.tiles[2].at == t0 + 18min);
  CHECK(shown.tiles[2].unit == core::Unit{core::LengthUnit::meter});
  CHECK(shown.tiles[0].notation == shown.series[0].notation());
  CHECK(shown.tiles[2].notation == shown.series[2].notation());
  CHECK(view::unit_line(shown.series[0].series().meta()) == "m above MLLW");
  CHECK(view::quantity_title(shown.series[0].series().meta()) == "Water level");
}

TEST_CASE("English units convert the series and their tiles",
          "[view][series_display]") {
  const auto observed =
      at_mllw(series(core::Quantity::water_level, {0.3048, 0.6096}));
  const view::DisplayedSeries shown =
      view::display_series({{.series = observed,
                             .role = InputRole::observed,
                             .surface = std::nullopt}},
                           core::UnitSystem::english);
  REQUIRE(shown.series.size() == 1);
  CHECK(shown.series[0].series().meta().unit() ==
        core::Unit{core::LengthUnit::foot});
  CHECK(view::unit_line(shown.series[0].series().meta()) == "ft above MLLW");
  REQUIRE(shown.tiles.size() == 3);
  CHECK(shown.tiles[0].kind == TileKind::highest);
  CHECK(shown.tiles[0].value == Approx(2.0));
  CHECK(shown.tiles[1].kind == TileKind::lowest);
  CHECK(shown.tiles[1].value == Approx(1.0));
  CHECK(shown.tiles[2].kind == TileKind::mean);
  CHECK(shown.tiles[2].value == Approx(1.5));
  CHECK_FALSE(shown.tiles[2].at.has_value());
}

TEST_CASE("a direction has no highest, lowest or mean",
          "[view][series_display]") {
  // 350 and 10 degrees: their mean is not south, nor is 350 a peak.
  const auto tiles = [](const core::QuantityId& quantity) {
    return view::display_series(
               {{.series = series(quantity, {350.0, 10.0}, core::degree()),
                 .role = InputRole::other,
                 .surface = std::nullopt}},
               core::UnitSystem::metric)
        .tiles;
  };
  CHECK(tiles(core::Quantity::wind_direction).empty());
  CHECK(tiles(core::Quantity::wave_direction).empty());
  CHECK(tiles(mov::test::must(core::GenericQuantity::parse(
                  {.token = "dir",
                   .standard_name = "sea_water_velocity_to_direction"})))
            .empty());
  // Another angle, which has all three.
  CHECK(tiles(mov::test::must(core::GenericQuantity::parse(
                  {.token = "spread",
                   .standard_name = "sea_surface_wave_directional_spread"})))
            .size() == 3);
}

TEST_CASE("the tiles of a part of the time", "[view][series_display]") {
  const auto within = [](int first, int end) {
    return mov::test::must(
        core::TimeRange::make(t0 + 6min * first, t0 + 6min * end));
  };
  SECTION("of a pair") {
    const view::DisplayedSeries shown = view::display_series(
        {{.series = at_mllw(
              series(core::Quantity::water_level, {9.0, 1.0, 2.0, 9.0})),
          .role = InputRole::observed,
          .surface = std::nullopt},
         {.series = at_mllw(series(core::Quantity::water_level_prediction,
                                   {0.0, 1.5, 1.0, 0.0})),
          .role = InputRole::predicted,
          .surface = std::nullopt}},
        core::UnitSystem::metric);
    CHECK(view::tiles_of(shown.series, std::nullopt) == shown.tiles);
    const auto tiles = view::tiles_of(shown.series, within(1, 3));
    REQUIRE(tiles.size() == 3);
    CHECK(tiles[0].value == 2.0);
    CHECK(tiles[0].at == t0 + 12min);
    CHECK(tiles[1].value == 1.5);
    CHECK(tiles[2].value == 1.0);
    // Written as those of the whole time are.
    CHECK(tiles[0].notation == shown.tiles[0].notation);
  }
  SECTION("of one series") {
    const view::DisplayedSeries shown = view::display_series(
        {{.series = series(core::Quantity::water_level, {9.0, 1.0, 2.0, 9.0}),
          .role = InputRole::other,
          .surface = std::nullopt}},
        core::UnitSystem::metric);
    CHECK(view::tiles_of(shown.series, std::nullopt) == shown.tiles);
    const auto tiles = view::tiles_of(shown.series, within(1, 3));
    REQUIRE(tiles.size() == 3);
    CHECK(tiles[0].value == 2.0);
    CHECK(tiles[1].value == 1.0);
    CHECK(tiles[2].value == 1.5);
    CHECK(view::tiles_of(shown.series, within(10, 20)).empty());
  }
  CHECK(view::tiles_of({}, std::nullopt).empty());
}

TEST_CASE("a value too large in feet is no value there",
          "[view][series_display][chart]") {
  // 1e308 m overflows a double in feet and converts to Missing, so a unit
  // change can change which samples the drawing holds, and its runs.
  const auto level =
      series(core::Quantity::water_level, {1.0, 2.0, 1e308, 3.0, 4.0});
  const auto drawn = [&level](core::UnitSystem units) {
    return view::display_series({{.series = level,
                                  .role = InputRole::observed,
                                  .surface = std::nullopt}},
                                units)
        .series.front()
        .plot();
  };
  const view::PlotSeries metres = drawn(core::UnitSystem::metric);
  CHECK(metres.size() == 5);
  CHECK(metres.runs().size() == 1);
  const view::PlotSeries feet = drawn(core::UnitSystem::english);
  CHECK(feet.size() == 4);
  CHECK(feet.runs().size() == 2);
}

TEST_CASE("the interval counts the rows, not the values",
          "[view][series_display][chart]") {
  // Wave heights every 30 minutes in 10-minute rows: one line but for the
  // lost report, and still the footer's 10-minute interval.
  const auto waves = mov::test::view::stdmet_column(
      mov::test::fixture("io/ndbc/4100212026.txt.gz"),
      core::Quantity::wave_height);
  const view::DisplayedSeries shown = view::display_series(
      {{.series = waves, .role = InputRole::observed, .surface = std::nullopt}},
      core::UnitSystem::metric);
  CHECK(shown.interval == std::chrono::minutes{10});
  CHECK(shown.series.front().plot().runs().size() == 2);
}

TEST_CASE("a series that does not convert is shown in its own unit",
          "[view][series_display]") {
  // A water level in degrees Celsius: IncompatibleUnits.
  const auto odd = series(core::Quantity::water_level, {1.0, 2.0},
                          core::TemperatureUnit::celsius);
  const view::DisplayedSeries shown = view::display_series(
      {{.series = odd, .role = InputRole::other, .surface = std::nullopt}},
      core::UnitSystem::english);
  REQUIRE(shown.series.size() == 1);
  CHECK(shown.series[0].series() == odd);
  CHECK(view::unit_line(odd.meta()) == "°C");
}

TEST_CASE("a pair whose residual is not defined has no residual tile",
          "[view][series_display]") {
  // No datum on the observations: datum_unknown.
  const auto observed = series(core::Quantity::water_level, {1.0});
  const auto predicted =
      at_mllw(series(core::Quantity::water_level_prediction, {std::nullopt}));
  const view::DisplayedSeries shown =
      view::display_series({{.series = observed,
                             .role = InputRole::observed,
                             .surface = std::nullopt},
                            {.series = predicted,
                             .role = InputRole::predicted,
                             .surface = std::nullopt}},
                           core::UnitSystem::metric);
  CHECK(shown.series.size() == 2);
  // The predictions have no value: no tile.
  REQUIRE(shown.tiles.size() == 1);
  CHECK(shown.tiles[0].kind == TileKind::peak_observed);
  CHECK_FALSE(shown.interval.has_value());
  CHECK(shown.residual_error == core::ResidualErrc::datum_unknown);
}

TEST_CASE("the reason a pair has no residual is kept",
          "[view][series_display]") {
  const auto observed = series(core::Quantity::water_level, {1.0, 2.0});
  const auto predicted =
      series(core::Quantity::water_level_prediction, {1.0, 1.0});
  const auto error_of = [](const core::TimeSeries& o,
                           const core::TimeSeries& p) {
    return view::display_series({{.series = o,
                                  .role = InputRole::observed,
                                  .surface = std::nullopt},
                                 {.series = p,
                                  .role = InputRole::predicted,
                                  .surface = std::nullopt}},
                                core::UnitSystem::metric)
        .residual_error;
  };
  CHECK(error_of(observed, at_mllw(predicted)) ==
        core::ResidualErrc::datum_unknown);
  auto at_msl =
      core::TimeSeries{observed}.assume_datum(core::VerticalDatum::msl);
  REQUIRE(at_msl.has_value());
  CHECK(error_of(*at_msl, at_mllw(predicted)) ==
        core::ResidualErrc::datums_differ);
  // Defined: the residual is among the series instead.
  CHECK_FALSE(error_of(at_mllw(observed), at_mllw(predicted)).has_value());
  // No pair: no residual to miss.
  CHECK_FALSE(view::display_series({{.series = observed,
                                     .role = InputRole::observed,
                                     .surface = std::nullopt}},
                                   core::UnitSystem::metric)
                  .residual_error.has_value());
}

TEST_CASE("each series carries the drawing of the values shown",
          "[view][series_display][chart]") {
  const auto observed = at_mllw(series(core::Quantity::water_level,
                                       {0.3048, std::nullopt, 0.6096, 0.9144}));
  const auto predicted = at_mllw(series(core::Quantity::water_level_prediction,
                                        {0.3048, 0.3048, 0.3048, 0.3048}));
  const core::UnitSystem units =
      GENERATE(core::UnitSystem::metric, core::UnitSystem::english);
  const view::DisplayedSeries shown =
      view::display_series({{.series = observed,
                             .role = InputRole::observed,
                             .surface = std::nullopt},
                            {.series = predicted,
                             .role = InputRole::predicted,
                             .surface = std::nullopt}},
                           units);
  REQUIRE(shown.series.size() == 3);  // the residual too
  for (const view::ShownSeries& s : shown.series) {
    CAPTURE(view::series_label(s));
    CHECK(s.plot() == view::PlotSeries::make(s.series()));
  }
  // The Missing sample breaks the line, and the values are in the units.
  const view::PlotSeries& plot = shown.series[0].plot();
  CHECK(plot.runs().size() == 2);
  REQUIRE(plot.size() == 3);
  CHECK(plot.values().front() ==
        Approx(units == core::UnitSystem::english ? 1.0 : 0.3048));

  // The drawing is made from the series, never given.
  STATIC_REQUIRE_FALSE(std::is_aggregate_v<view::ShownSeries>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<view::ShownSeries>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::ShownSeries, core::TimeSeries,
                              view::PlotSeries, SeriesRole, view::SeriesColor>);
}

TEST_CASE("a shown series' color follows its role", "[view][series_display]") {
  const auto level = series(core::Quantity::water_level, {1.0});
  const auto color = [&level](SeriesRole role, std::size_t others) {
    return view::ShownSeries::make(level, role, others).color();
  };
  CHECK(color(SeriesRole::observed, 5) == view::SeriesColor{0});
  CHECK(color(SeriesRole::residual, 5) == view::SeriesColor{2});
  CHECK(color(SeriesRole::other, 1) == view::SeriesColor{4});
}

TEST_CASE("an assigned shown series has its own drawing",
          "[view][series_display][chart]") {
  const view::ShownSeries one = view::ShownSeries::make(
      series(core::Quantity::water_level, {1.0, 2.0}), SeriesRole::observed, 0);
  view::ShownSeries assigned = view::ShownSeries::make(
      series(core::Quantity::wind_speed, {std::nullopt}), SeriesRole::other, 0);
  assigned = one;
  CHECK(assigned == one);
  CHECK(assigned.plot() == view::PlotSeries::make(assigned.series()));
}

TEST_CASE("one value among Missing samples keeps its interval",
          "[view][series_display][chart]") {
  const view::DisplayedSeries shown = view::display_series(
      {{.series = series(core::Quantity::water_level,
                         {std::nullopt, 1.0, std::nullopt, std::nullopt}),
        .role = InputRole::observed,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  CHECK(shown.values == 1);
  CHECK(shown.interval == core::Time::duration{6min});
  // Which the line's step does not have.
  REQUIRE(shown.series.size() == 1);
  CHECK_FALSE(shown.series[0].plot().step().has_value());
}

TEST_CASE("the interval of times 2^63 ms apart saturates",
          "[view][series_display]") {
  // TimeSeries admits any increasing times; the step between the lowest
  // and the highest does not fit a duration. Subtracting them overflowed
  // (undefined behavior, a negative interval in practice); the step
  // saturates instead (view::median_step).
  using Ms = std::chrono::milliseconds;
  auto made = core::TimeSeries::make(
      {core::Time{Ms{std::numeric_limits<std::int64_t>::min()}},
       core::Time{Ms{std::numeric_limits<std::int64_t>::max()}}},
      {core::Sample{core::Missing{}}, core::Sample{core::Missing{}}},
      core::SeriesMeta{});
  REQUIRE(made.has_value());
  const view::DisplayedSeries shown =
      view::display_series({{.series = *std::move(made),
                             .role = InputRole::other,
                             .surface = std::nullopt}},
                           core::UnitSystem::metric);
  CHECK(shown.interval == core::Time::duration::max());
}

TEST_CASE("nothing to show", "[view][series_display]") {
  const view::DisplayedSeries none =
      view::display_series({}, core::UnitSystem::metric);
  CHECK(none == view::DisplayedSeries{});
  const view::DisplayedSeries empty = view::display_series(
      {{.series = series(core::Quantity::wind_speed, {std::nullopt},
                         core::SpeedUnit::meter_per_second),
        .role = InputRole::other,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  CHECK(empty.values == 0);
  CHECK(empty.tiles.empty());
}

TEST_CASE("each series has its color; the others differ",
          "[view][series_display]") {
  // CO-OPS wind: speed, gust and direction, three other series.
  const view::DisplayedSeries wind = view::display_series(
      {{.series = series(core::Quantity::wind_speed, {1.0},
                         core::SpeedUnit::meter_per_second),
        .role = InputRole::other,
        .surface = std::nullopt},
       {.series = series(core::Quantity::wind_gust, {2.0},
                         core::SpeedUnit::meter_per_second),
        .role = InputRole::other,
        .surface = std::nullopt},
       {.series = series(core::Quantity::wind_direction, {3.0}, std::nullopt),
        .role = InputRole::other,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  REQUIRE(wind.series.size() == 3);
  CHECK(wind.series[0].color() == view::SeriesColor{3});
  CHECK(wind.series[1].color() == view::SeriesColor{4});
  CHECK(wind.series[2].color() == view::SeriesColor{5});
  CHECK(wind.tiles.front().series == 0);

  STATIC_REQUIRE(view::is_measured(SeriesRole::observed));
  STATIC_REQUIRE(view::is_measured(SeriesRole::other));
  STATIC_REQUIRE_FALSE(view::is_measured(SeriesRole::predicted));
  STATIC_REQUIRE_FALSE(view::is_measured(SeriesRole::model));
  STATIC_REQUIRE(view::series_color(SeriesRole::observed, 5) ==
                 view::SeriesColor{0});
  STATIC_REQUIRE(view::series_color(SeriesRole::predicted, 0) ==
                 view::SeriesColor{1});
  // Past the last color, around again.
  STATIC_REQUIRE(view::series_color(SeriesRole::other, 4) ==
                 view::SeriesColor{3});
}

TEST_CASE("labels and titles", "[view][series_display]") {
  const auto speed = series(core::Quantity::wind_speed, {1.0},
                            core::SpeedUnit::meter_per_second, "Wind speed");
  const auto shown = [&speed](SeriesRole role) {
    return view::ShownSeries::make(speed, role, 0);
  };
  CHECK(view::series_label(shown(SeriesRole::other)) == "Wind speed");
  CHECK(view::series_label(shown(SeriesRole::observed)) == "Observed");
  CHECK(view::series_label(shown(SeriesRole::predicted)) == "Predicted");
  const view::ShownSeries unlabelled = view::ShownSeries::make(
      series(core::Quantity::air_pressure, {1.0}, std::nullopt),
      SeriesRole::other, 0);
  CHECK(view::series_label(unlabelled) ==
        core::info(core::Quantity::air_pressure).long_name);
  CHECK(view::unit_line(unlabelled.series().meta()).empty());

  const core::SeriesMeta generic = core::SeriesMeta::make({.label = "Gauge"});
  CHECK(view::quantity_title(generic) == "Gauge");
  CHECK(view::quantity_title(core::SeriesMeta{}) == "Values");
  CHECK(view::unit_line(core::SeriesMeta{}).empty());
  CHECK(view::unit_line(
            core::SeriesMeta{}.assume_datum(core::VerticalDatum::cd).value()) ==
        "above Chart datum");
  CHECK(
      view::unit_line(
          core::SeriesMeta{}.assume_datum(core::VerticalDatum::mllw).value()) ==
      "above MLLW");

  CHECK(view::label(TileKind::peak_observed) == "Peak observed");
  CHECK(view::label(TileKind::peak_predicted) == "Peak predicted");
  CHECK(view::label(TileKind::largest_residual) == "Largest residual");
  CHECK(view::label(TileKind::highest) == "Highest");
  CHECK(view::label(TileKind::lowest) == "Lowest");
  CHECK(view::label(TileKind::mean) == "Mean");
}

TEST_CASE("the footer's interval", "[view][series_display]") {
  CHECK(view::interval_label(6min) == "6-min");
  CHECK(view::interval_label(1h) == "1-h");
  CHECK(view::interval_label(std::chrono::days{1}) == "1-day");
  CHECK(view::interval_label(30s) == "30-s");
  CHECK(view::interval_label(1500ms) == "1.5-s");
  CHECK(view::interval_label(0ms) == "0-s");
}

TEST_CASE("a direction has no peak", "[view][series_display]") {
  const auto has_peak = [](const core::QuantityId& quantity) {
    const auto shown =
        view::display_series({{.series = series(quantity, {350.0, 10.0}),
                               .role = InputRole::other,
                               .surface = std::nullopt}},
                             core::UnitSystem::metric);
    return view::peak_of(shown.series.at(0), std::nullopt).has_value();
  };
  CHECK_FALSE(has_peak(core::Quantity::wind_direction));
  CHECK_FALSE(has_peak(core::Quantity::wave_direction));
  CHECK(has_peak(core::Quantity::wind_speed));
}

TEST_CASE("a series is told by its highest value, a residual by its largest",
          "[view][series_display]") {
  const auto shown = view::display_series(
      {{.series =
            at_mllw(series(core::Quantity::water_level, {1.0, 3.0, 3.0, -5.0})),
        .role = InputRole::observed,
        .surface = std::nullopt},
       {.series = at_mllw(series(core::Quantity::water_level_prediction,
                                 {2.0, 1.0, 2.0, 1.0})),
        .role = InputRole::predicted,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  REQUIRE(shown.series.size() == 3);
  const auto observed =
      mov::test::must(view::peak_of(shown.series[0], std::nullopt));
  CHECK(observed.value == 3.0);
  // The first of equal ones, as the tiles have it.
  CHECK(observed.time == shown.series[0].plot().times()[1]);
  CHECK(shown.tiles[0].at == observed.time);
  const auto residual =
      mov::test::must(view::peak_of(shown.series[2], std::nullopt));
  CHECK(residual.value == -6.0);
  CHECK(shown.tiles[2].value == -6.0);

  // In a range, of the values in it.
  const auto times = shown.series[0].plot().times();
  const auto last = mov::test::must(
      view::peak_of(shown.series[0],
                    core::TimeRange::make(times[3], times[3] + 1ms).value()));
  CHECK(last.value == -5.0);
  CHECK_FALSE(view::peak_of(
      shown.series[0],
      core::TimeRange::make(times[3] + 1ms, times[3] + 2ms).value()));
}

TEST_CASE("a computed speed is shown for its components",
          "[view][series_display]") {
  using enum core::Quantity;
  const core::QuantityId current_speed =
      mov::test::must(core::GenericQuantity::parse(
          {.token = "current_speed", .standard_name = "sea_water_speed"}));
  using Quantities = std::vector<core::QuantityId>;
  const auto shown = [](std::vector<view::SeriesInput> inputs) {
    return view::display_series(std::move(inputs), core::UnitSystem::metric);
  };

  SECTION("a current") {
    const view::DisplayedSeries current =
        shown({column(0, current_u, 3.0), column(1, current_v, -4.0),
               computed(current_speed, 0, 1, 5.0)});
    CHECK(quantities(current) ==
          Quantities{current_speed, current_u, current_v});
    CHECK(visible(current) == std::vector{true, false, false});
    // What the panel says is the speed's.
    REQUIRE(current.tiles.size() == 3);
    CHECK(current.tiles.front().value == 5.0);
    CHECK(current.tiles.front().series == 0);
  }
  SECTION("a wind has its direction below the speed") {
    const view::DisplayedSeries wind =
        shown({column(0, wind_u, 3.0), column(1, wind_v, -4.0),
               computed(wind_speed, 0, 1, 5.0),
               computed(wind_direction, 0, 1, 323.0)});
    CHECK(quantities(wind) ==
          Quantities{wind_speed, wind_direction, wind_u, wind_v});
    CHECK(visible(wind) == std::vector{true, true, false, false});
  }
  SECTION("beside other columns it stands where its first component stood") {
    const view::DisplayedSeries many = shown(
        {column(0, air_pressure, 1.0), column(1, wind_v, -4.0),
         column(2, wind_u, 3.0), column(3, wind_gust, 7.0),
         column(4, current_u, 0.3), column(5, current_v, 0.4),
         computed(wind_speed, 2, 1, 5.0), computed(wind_direction, 2, 1, 323.0),
         computed(current_speed, 4, 5, 0.5)});
    CHECK(quantities(many) ==
          Quantities{air_pressure, wind_speed, wind_direction, wind_gust,
                     current_speed, wind_v, wind_u, current_u, current_v});
    CHECK(visible(many) == std::vector{true, true, true, true, true, false,
                                       false, false, false});
  }
}

TEST_CASE("components that give no speed stay as they are",
          "[view][series_display]") {
  using enum core::Quantity;
  using Quantities = std::vector<core::QuantityId>;
  const auto shown = [](std::vector<view::SeriesInput> inputs) {
    return view::display_series(std::move(inputs), core::UnitSystem::metric);
  };
  const view::DisplayedSeries alone =
      shown({column(0, wind_u, 3.0), column(1, wind_v, -4.0)});
  CHECK(quantities(alone) == Quantities{wind_u, wind_v});
  CHECK(visible(alone) == std::vector{true, true});

  // The file has a speed of its own, so that only the direction is computed.
  const view::DisplayedSeries own = shown(
      {column(0, wind_u, 3.0), column(1, wind_v, -4.0),
       column(2, wind_speed, 5.0), computed(wind_direction, 0, 1, 323.0)});
  CHECK(quantities(own) ==
        Quantities{wind_u, wind_v, wind_speed, wind_direction});
  CHECK(visible(own) == std::vector{true, true, true, true});
}

TEST_CASE("two zeros of one station have no residual",
          "[view][series_display]") {
  namespace cg = core::gauge;
  const auto at = [](core::Quantity quantity, core::VerticalDatum datum) {
    return must(series(quantity, {1.0, 2.0}).assume_datum(datum));
  };
  const auto error_of = [&](core::VerticalDatum datum,
                            std::optional<cg::Surface> observed,
                            std::optional<cg::Surface> predicted) {
    return view::display_series(
               {{.series = at(core::Quantity::water_level, datum),
                 .role = InputRole::observed,
                 .surface = std::move(observed)},
                {.series = at(core::Quantity::water_level_prediction, datum),
                 .role = InputRole::predicted,
                 .surface = std::move(predicted)}},
               core::UnitSystem::english)
        .residual_error;
  };
  const auto unknown = [](std::string_view key, core::VerticalDatum shown) {
    return cg::surface_of(must(cg::SeriesKey::make(std::string{key})),
                          cg::Zero::unknown(core::VerticalDatum::stnd), shown);
  };
  constexpr auto stnd = core::VerticalDatum::stnd;
  CHECK(error_of(stnd, unknown("obs", stnd), unknown("pre", stnd)) ==
        core::ResidualErrc::datums_differ);
  CHECK_FALSE(error_of(stnd, unknown("obs", stnd), unknown("obs", stnd)));
  // A gauge's, one of which does not say where it is measured from.
  CHECK(error_of(stnd, unknown("obs", stnd), std::nullopt) ==
        core::ResidualErrc::datums_differ);
  CHECK(error_of(stnd, std::nullopt, unknown("pre", stnd)) ==
        core::ResidualErrc::datums_differ);
  // Of a network whose stations have one zero each.
  CHECK_FALSE(error_of(stnd, std::nullopt, std::nullopt));
  for (const auto shown : {core::VerticalDatum::msl, core::VerticalDatum::cd}) {
    CHECK_FALSE(error_of(shown, unknown("obs", shown), unknown("pre", shown)));
  }
}
