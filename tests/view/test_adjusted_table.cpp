// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A layer's series as the user has them (mov/view/adjusted_table.hpp): what is
// stated and shifted counts, not what the file says.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/series_origin.hpp"
#include "pairing_support.hpp"

namespace core = mov::core;
namespace view = mov::view;
namespace t = mov::test::pairing;

using Catch::Matchers::WithinAbs;
using mov::test::must;
using namespace std::chrono_literals;

namespace {

constexpr core::StationIndex pensacola{0};
constexpr core::StationIndex dauphin{1};
const core::QuantityId unknown{core::GenericQuantity::value()};
constexpr core::QuantityId wind_speed{core::Quantity::wind_speed};

std::vector<core::Location> two_places() {
  return {t::at(30.4, -87.2), t::at(30.3, -88.1)};
}

}  // namespace

TEST_CASE("a series is found by the quantity that the user states",
          "[view][adjusted]") {
  const auto table =
      t::table(two_places(), {{.quantity = unknown, .values = {{1.0}, {2.0}}}});
  const view::AdjustedTable read = t::as_read(table);
  CHECK(read.find(t::water_level) == nullptr);

  const view::AdjustedTable stated{
      table,
      t::settings(
          *table,
          {.later = 1h,
           .columns = {
               {.stated = {.quantity = core::Quantity::water_level,
                           .unit = core::Unit{core::LengthUnit::meter},
                           .datum = core::VerticalDatum::ngvd29},
                .shift = core::Rebase{.from = core::VerticalDatum::ngvd29,
                                      .by = t::meters(0.25),
                                      .onto = core::VerticalDatum::navd88}}}})};
  const view::AdjustedSeries* const level = stated.find(t::water_level);
  REQUIRE(level != nullptr);
  CHECK(level->column() == core::ColumnIndex{0});
  CHECK(level->origin() ==
        view::SeriesOrigin{view::FromColumn{core::ColumnIndex{0}}});
  CHECK(level->meta().datum() == core::VerticalDatum::navd88);
  CHECK(stated.find(unknown) == nullptr);

  const core::TimeSeries values = stated.values(dauphin, *level);
  CHECK(values.meta() == level->meta());
  REQUIRE(values.size() == 1);
  CHECK(values.times().front() == t::first_time + 1h);
  CHECK_THAT(must(values.samples().front().value()), WithinAbs(2.25, 1e-12));
}

TEST_CASE("a computed series is one of the layer's", "[view][adjusted]") {
  const core::Unit speed{core::SpeedUnit::meter_per_second};
  const auto table =
      t::table(two_places(), {{.quantity = core::Quantity::wind_u,
                               .unit = speed,
                               .values = {{3.0}, {std::nullopt}}},
                              {.quantity = core::Quantity::wind_v,
                               .unit = speed,
                               .values = {{4.0}, {4.0}}}});
  const view::AdjustedTable wind{
      table, t::settings(*table, {.later = -2h, .columns = {{}, {}}})};
  const view::AdjustedSeries* const computed = wind.find(wind_speed);
  REQUIRE(computed != nullptr);
  CHECK(computed->column() == std::nullopt);
  CHECK(computed->origin() ==
        view::SeriesOrigin{view::FromComponents{
            {core::ColumnIndex{0}, core::ColumnIndex{1}}}});

  const core::TimeSeries values = wind.values(pensacola, *computed);
  CHECK(values.meta().quantity() == wind_speed);
  CHECK_THAT(must(values.samples().front().value()), WithinAbs(5.0, 1e-12));
  CHECK(values.times().front() == t::first_time - 2h);

  CHECK(wind.has_value(pensacola, *computed));
  CHECK_FALSE(wind.has_value(dauphin, *computed));
}

TEST_CASE("a station without a measured value has none", "[view][adjusted]") {
  const view::AdjustedTable read = t::as_read(t::table(
      two_places(),
      {{.quantity = t::water_level,
        .values = {{std::nullopt, 0.5}, {std::nullopt, std::nullopt}}}},
      2));
  const view::AdjustedSeries* const level = read.find(t::water_level);
  REQUIRE(level != nullptr);
  CHECK(read.has_value(pensacola, *level));
  CHECK_FALSE(read.has_value(dauphin, *level));
}

TEST_CASE("whether a station has a value in a range", "[view][adjusted]") {
  // At each hour from first_time on, moved by a day: none, a value, none, none.
  const auto table = t::table(
      two_places(),
      {{.quantity = t::water_level,
        .values = {{std::nullopt, 0.5, std::nullopt, std::nullopt},
                   {0.1, 0.2, 0.3, 0.4}}},
       {.quantity = core::Quantity::wind_u,
        .unit = core::Unit{core::SpeedUnit::meter_per_second},
        .values = {{std::nullopt, 3.0, 3.0, std::nullopt},
                   {3.0, 3.0, 3.0, 3.0}}},
       {.quantity = core::Quantity::wind_v,
        .unit = core::Unit{core::SpeedUnit::meter_per_second},
        .values = {{4.0, 4.0, std::nullopt, 4.0}, {4.0, 4.0, 4.0, 4.0}}}},
      4);
  const view::AdjustedTable moved{
      table, t::settings(*table, {.later = 24h, .columns = {{}, {}, {}}})};
  const auto has = [&moved](core::StationIndex station,
                            const core::QuantityId& quantity,
                            std::chrono::hours from, std::chrono::hours to) {
    const view::AdjustedSeries* const series = moved.find(quantity);
    REQUIRE(series != nullptr);
    return moved.has_value(
        station, *series,
        core::TimeRange::make(t::first_time + from, t::first_time + to)
            .value());
  };
  for (const core::QuantityId& quantity : {t::water_level, wind_speed}) {
    CAPTURE(core::token(quantity));
    CHECK(has(pensacola, quantity, 24h, 28h));
    CHECK(has(pensacola, quantity, 25h, 26h));
    CHECK_FALSE(has(pensacola, quantity, 24h, 25h));  // the end is not in it
    CHECK_FALSE(has(pensacola, quantity, 26h, 28h));
    CHECK_FALSE(has(pensacola, quantity, 0h, 4h));  // as the file has them
    CHECK_FALSE(has(pensacola, quantity, 28h, 99h));
    CHECK(has(dauphin, quantity, 27h, 99h));
  }
}

TEST_CASE("a station's times move with the layer", "[view][adjusted]") {
  const auto table = t::table(two_places(), {t::level()}, 3);
  const view::AdjustedTable moved{
      table, t::settings(*table, {.later = 30min, .columns = {{}}})};
  const core::TimeRange range = must(moved.times(pensacola));
  CHECK(range.begin() == t::first_time + 30min);
  CHECK(range.end() == t::first_time + 2h + 30min + 1ms);

  CHECK(t::as_read(t::table(two_places(), {t::level()}, 0)).times(pensacola) ==
        std::nullopt);
}

TEST_CASE("two are equal for one table and equal settings",
          "[view][adjusted]") {
  const auto table = t::table(two_places(), {t::level()});
  const view::AdjustedTable read = t::as_read(table);
  CHECK(read == t::as_read(table));
  CHECK_FALSE(read == t::as_read(t::table(two_places(), {t::level()})));
  CHECK_FALSE(read ==
              view::AdjustedTable{
                  table, t::settings(*table, {.later = 1h, .columns = {{}}})});
}
