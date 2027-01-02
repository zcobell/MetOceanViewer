// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Project layers from IMEDS fixtures, built as Add data builds them, for
// the tests of the layers and of what reads them (search, Details).

#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::test::app {

/// The table of IMEDS fixture `fixture`.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> imeds_table(
    std::string_view fixture) {
  auto read = io::read_imeds(test::fixture(fixture), io::ReadContext{});
  REQUIRE(read);
  return std::make_shared<const core::StationTable>(
      std::move(read->value.table));
}

/// Two gauges of one file that says nothing of their values: neither what they
/// are, nor the unit, nor the datum. Four hours of 2020 each.
[[nodiscard]] inline std::shared_ptr<const core::StationTable>
gauges_without_a_word() {
  auto read = io::parse_imeds(
      "% heights\n% as measured\nus UTC\n"
      "East 30.25 -88.075\n"
      "2020 09 16 00 00 1.0\n2020 09 16 04 00 2.0\n"
      "West 30.40 -87.211\n"
      "2020 09 16 00 00 1.5\n2020 09 16 04 00 0.5\n",
      io::ReadContext{});
  REQUIRE(read);
  return std::make_shared<const core::StationTable>(
      std::move(read->value.table));
}

/// The series of station `station` of `content`, as they were read.
[[nodiscard]] inline mov::app::ProjectSeries series_as_read(
    std::shared_ptr<const mov::app::StationContent> content,
    std::uint32_t station) {
  core::SeriesSettings settings =
      core::SeriesSettings::as_read(content->table->schema());
  return {.layer = std::move(content),
          .station = station,
          .settings = std::move(settings),
          .role = mov::view::LayerRole::observations};
}

/// A run's table: Pensacola and Dauphin Island, four hours of 2020 each, of
/// a water level in metres above NAVD88 (highest 1.82 at Pensacola, lowest
/// -0.4 at Dauphin Island), a wind speed in m/s and a series that the file
/// calls nothing, without unit or datum.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_table(
    core::VerticalDatum datum = core::VerticalDatum::navd88) {
  using namespace std::chrono_literals;
  const auto column = [](std::initializer_list<double> values) {
    core::Column out;
    std::ranges::transform(values, std::back_inserter(out),
                           core::finite_or_missing);
    return out;
  };
  const auto station = [](const char* name, double lat, double lon) {
    return core::StationRow{
        .station = {.id = core::StationKey::make(name).value(),
                    .name = core::StationText::make(name).value(),
                    .location =
                        core::Location::make({.lat = lat, .lon = lon}).value(),
                    .native = std::nullopt,
                    .source = std::nullopt},
        .axis = 0};
  };
  const core::Time start{
      std::chrono::sys_days{std::chrono::year{2020} / 9 / 16}};
  auto table = core::StationTable::make(
      {{.meta = core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                        .unit = core::LengthUnit::meter})
                    .assume_datum(datum)
                    .value(),
        .per_station = {column({0.5, 1.82, 1.1, 0.2}),
                        column({0.1, 0.9, -0.4, 0.3})}},
       {.meta =
            core::SeriesMeta::make({.quantity = core::Quantity::wind_speed,
                                    .unit = core::SpeedUnit::meter_per_second}),
        .per_station = {column({10.0, 31.5, 22.0, 12.0}),
                        column({11.0, 28.0, 20.0, 9.0})}},
       {.meta = core::SeriesMeta::make(
            {.quantity = core::GenericQuantity::value()}),
        .per_station = {column({1.0, 2.0, 3.0, 4.0}),
                        column({4.0, 3.0, 2.0, 1.0})}}},
      {{start, start + 1h, start + 2h, start + 3h}},
      {station("Pensacola", 30.4044, -87.2112),
       station("Dauphin Island", 30.2503, -88.075)});
  REQUIRE(table.has_value());
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// A gauge whose file names a datum, MSL, and neither a quantity nor a unit, as
/// an IMEDS file can.
[[nodiscard]] inline std::shared_ptr<const core::StationTable>
table_of_values_above_msl() {
  auto table = core::StationTable::make(
      {{.meta =
            core::SeriesMeta::make({.quantity = core::GenericQuantity::value()})
                .assume_datum(core::VerticalDatum::msl)
                .value(),
        .per_station = {{core::finite_or_missing(1.5)}}}},
      {{core::Time{std::chrono::sys_days{std::chrono::year{2020} / 9 / 16}}}},
      {{.station = {.id = core::StationKey::make("1").value(),
                    .name = {},
                    .location =
                        core::Location::make({.lat = 29, .lon = -90}).value(),
                    .native = {},
                    .source = {}},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// Where a run has its station.
struct RunPlace {
  const char* name = "Pensacola";
  double lat = 30.4044;
  double lon = -87.2112;
};

/// The level in meters `hours` after the start of a storm that is highest on
/// its third day, to a millimeter, as files have it.
[[nodiscard]] inline double storm_level(double hours, double higher = 0.0) {
  const double surge = 1.6 * std::exp(-std::pow((hours - 54.0) / 16.0, 2));
  const double tide = 0.35 * std::sin(2.0 * std::numbers::pi * hours / 12.42);
  return std::round((higher + surge + tide) * 1000.0) / 1000.0;
}

/// A run with the one series `of` at `place`: five days of September 2020,
/// hourly, with `level`'s value so many hours after the start.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_of_hours(
    const core::SeriesMeta& of, const std::function<double(double)>& level,
    const RunPlace& place = {}) {
  using namespace std::chrono_literals;
  constexpr std::int64_t samples = 121;
  const core::Time start{
      std::chrono::sys_days{std::chrono::year{2020} / 9 / 14}};
  const auto sample = [&level](std::int64_t hour) {
    return core::finite_or_missing(level(static_cast<double>(hour)));
  };
  const auto hours = std::views::iota(std::int64_t{0}, samples);
  auto table = core::StationTable::make(
      {{.meta = of,
        .per_station = {core::to_vector(hours |
                                        std::views::transform(sample))}}},
      {core::to_vector(hours |
                       std::views::transform([start](std::int64_t hour) {
                         return start + (hour * 1h);
                       }))},
      {{.station = {.id = core::StationKey::make(place.name).value(),
                    .name = core::StationText::make(place.name).value(),
                    .location = core::Location::make(
                                    {.lat = place.lat, .lon = place.lon})
                                    .value(),
                    .native = std::nullopt,
                    .source = std::nullopt},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// The same with a water level above NAVD88, in meters.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_of_level(
    const std::function<double(double)>& level, const RunPlace& place = {}) {
  return run_of_hours(
      core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                              .unit = core::LengthUnit::meter})
          .assume_datum(core::VerticalDatum::navd88)
          .value(),
      level, place);
}

/// The storm's air pressure: lowest on its third day, `later` hours later and
/// `deeper` hectopascals lower.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_of_pressure(
    double later = 0.0, double deeper = 0.0) {
  return run_of_hours(
      core::SeriesMeta::make({.quantity = core::Quantity::air_pressure,
                              .unit = core::PressureUnit::hectopascal}),
      [later, deeper](double hours) {
        const double low =
            std::exp(-std::pow((hours - later - 54.0) / 16.0, 2));
        return std::round(10.0 * (1013.0 - ((38.0 + deeper) * low))) / 10.0;
      });
}

/// The storm's level, `later` hours later and `higher` meters higher.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_of_five_days(
    double later = 0.0, double higher = 0.0, const RunPlace& place = {}) {
  return run_of_level(
      [later, higher](double hours) {
        return storm_level(hours - later, higher);
      },
      place);
}

/// A run of `series` at `place`, hourly over `range`. Each series is one
/// higher than the one before it.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> run_of(
    const std::vector<core::SeriesMeta>& series, const RunPlace& place,
    const core::TimeRange& range) {
  using namespace std::chrono_literals;
  const auto hours = std::views::iota(std::int64_t{0},
                                      ((range.end() - range.begin()) / 1h) + 1);
  std::vector<core::Variable> columns;
  std::ranges::transform(
      series, std::back_inserter(columns), [&](const core::SeriesMeta& meta) {
        const auto place_of = static_cast<double>(columns.size());
        return core::Variable{
            .meta = meta,
            .per_station = {core::to_vector(
                hours | std::views::transform([place_of](std::int64_t hour) {
                  return core::finite_or_missing(
                      1.0 + place_of + (0.1 * static_cast<double>(hour % 6)));
                }))}};
      });
  auto table = core::StationTable::make(
      std::move(columns),
      {core::to_vector(hours | std::views::transform([&](std::int64_t hour) {
                         return range.begin() + (hour * 1h);
                       }))},
      {{.station = {.id = core::StationKey::make(place.name).value(),
                    .name = core::StationText::make(place.name).value(),
                    .location = core::Location::make(
                                    {.lat = place.lat, .lon = place.lon})
                                    .value(),
                    .native = std::nullopt,
                    .source = std::nullopt},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// Adds `table` to `projects` as a layer named `name`; its id.
inline view::LayerId add_table(mov::app::ProjectLayerListModel& projects,
                               std::shared_ptr<const core::StationTable> table,
                               const QString& name) {
  const view::LayerId id = projects.reserve_id();
  auto built = mov::app::build_station_content(id, io::FileType::station_netcdf,
                                               std::move(table));
  REQUIRE(built);
  projects.add(name, *std::move(built));
  return id;
}

/// A station with one series: a predicted tide in metres, or one of which the
/// file does not say what it is.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> prediction_table(
    core::QuantityId quantity = core::Quantity::water_level_prediction,
    double value = 0.25) {
  auto table = core::StationTable::make(
      {core::Variable{
          .meta = core::SeriesMeta::make({.quantity = std::move(quantity),
                                          .unit = core::LengthUnit::meter}),
          .per_station = {{core::finite_or_missing(value)}}}},
      {{core::Time{std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}}}},
      {{.station = {.id = core::StationKey::make("1").value(),
                    .name = {},
                    .location =
                        core::Location::make({.lat = 30, .lon = -88}).value(),
                    .native = {},
                    .source = {}},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// A station with a wind of 5 m/s at one time, as a model file has it: its
/// components, 3 to the east and 4 to the south, in `unit` as the file says.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> wind_table(
    const std::optional<core::Unit>& unit = core::SpeedUnit::meter_per_second) {
  const auto component = [&unit](core::Quantity q, double value) {
    return core::Variable{
        .meta = core::SeriesMeta::make({.quantity = q, .unit = unit}),
        .per_station = {{core::finite_or_missing(value)}}};
  };
  auto table = core::StationTable::make(
      {component(core::Quantity::wind_u, 3.0),
       component(core::Quantity::wind_v, -4.0)},
      {{core::Time{std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}}}},
      {{.station = {.id = core::StationKey::make("1").value(),
                    .name = {},
                    .location =
                        core::Location::make({.lat = 29, .lon = -90}).value(),
                    .native = {},
                    .source = {}},
        .axis = 0}});
  REQUIRE(table);
  return std::make_shared<const core::StationTable>(*std::move(table));
}

/// Adds IMEDS fixture `fixture` to `projects` as a layer named `name`;
/// its id.
inline view::LayerId add_project(mov::app::ProjectLayerListModel& projects,
                                 std::string_view fixture,
                                 const QString& name) {
  const view::LayerId id = projects.reserve_id();
  auto built = mov::app::build_station_content(id, io::FileType::imeds,
                                               imeds_table(fixture));
  REQUIRE(built);
  projects.add(name, *std::move(built));
  return id;
}

/// Raises the first series of `layer`, a height, by `metres` and makes it
/// `later`.
inline void shift(mov::app::ProjectLayerListModel& projects,
                  view::LayerId layer, double metres,
                  std::chrono::milliseconds later = {}) {
  const mov::app::StationLayer& of = *stations_of(*projects.find(layer));
  auto fields = of.set().series.fields();
  fields.columns[0].shift =
      metres == 0.0
          ? std::optional<core::ColumnShift>{}
          : core::Raise{core::Length::in(metres, core::LengthUnit::meter)};
  fields.later = later;
  const auto accepted = projects.set_series(layer, std::move(fields));
  REQUIRE(accepted);
}

}  // namespace mov::test::app
