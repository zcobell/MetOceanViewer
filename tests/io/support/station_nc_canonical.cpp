// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "station_nc_canonical.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"

namespace mov::test::station_nc {

namespace {

template <class T>
T must(std::optional<T> value, const char* what) {
  if (not value) {
    throw std::runtime_error{what};
  }
  return *std::move(value);
}

template <class T, class E>
T must(std::expected<T, E> value, const char* what) {
  if (not value) {
    throw std::runtime_error{what};
  }
  return *std::move(value);
}

core::Sample v(double x) { return must(core::Sample::of(x), "sample"); }
const core::Sample dry{core::Dry{}};
const core::Sample missing{};

core::Time ms(std::int64_t t) {
  return core::Time{std::chrono::milliseconds{t}};
}

core::Unit unit(std::string_view text) {
  return must(core::parse_unit(text), "unit");
}

core::FileStation station(std::string id, std::string name, double lat,
                          double lon) {
  return {.id = must(core::StationKey::make(std::move(id)), "id"),
          .name = must(core::StationText::make(std::move(name)), "name"),
          .location =
              must(core::Location::make({.lat = lat, .lon = lon}), "location"),
          .native = std::nullopt,
          .source = core::DataSource::noaa_coops};
}

core::SeriesMeta meta(core::QuantityId q, std::string label,
                      std::optional<std::string_view> unit_text,
                      std::optional<core::VerticalDatum> datum = {}) {
  core::SeriesMeta m = core::SeriesMeta::make(
      {.quantity = std::move(q),
       .label = std::move(label),
       .unit = unit_text ? std::optional{unit(*unit_text)} : std::nullopt});
  if (datum) {
    m = must(m.assume_datum(*datum), "datum");
  }
  return m;
}

core::SeriesMeta water_level() {
  return meta(core::Quantity::water_level, "water level", "m",
              core::VerticalDatum::mllw);
}

core::SeriesMeta water_temperature() {
  return meta(core::Quantity::water_temperature, "water temperature", "degC");
}

std::vector<core::StationRow> two_stations(std::size_t axis_a,
                                           std::size_t axis_b) {
  return {{.station = station("8761724", "Grand Isle, LA", 29.2633, -89.9567),
           .axis = axis_a},
          {.station = station("8760922", "Pilots Station East, SW Pass",
                              28.9322, -89.4067),
           .axis = axis_b}};
}

io::StationNcWriteOptions example_options() {
  return {.title = "Example",
          .institution = "X",
          .source = "NOAA CO-OPS API",
          .references = std::nullopt,
          .comment = std::nullopt};
}

core::StationTable table(std::vector<core::Variable> variables,
                         std::vector<core::TimeAxis> axes,
                         std::vector<core::StationRow> rows) {
  return must(core::StationTable::make(std::move(variables), std::move(axes),
                                       std::move(rows)),
              "table");
}

core::FileStation usgs_site(std::string id, std::string name, double lat,
                            double lon) {
  core::FileStation s = station(std::move(id), std::move(name), lat, lon);
  s.source = core::DataSource::usgs;
  return s;
}

/// The day `n` days after 2024-01-01.
std::chrono::local_days day(int n) {
  return std::chrono::local_days{std::chrono::year{2024} /
                                 std::chrono::January / 1} +
         std::chrono::days{n};
}

io::DailyAtStation daily(core::FileStation where, core::SeriesMeta m,
                         const std::vector<int>& days,
                         std::vector<core::Sample> values,
                         core::usgs::StatisticId statistic,
                         std::optional<std::string> sublocation = {}) {
  std::vector<std::chrono::local_days> axis;
  axis.reserve(days.size());
  for (const int n : days) {
    axis.push_back(day(n));
  }
  std::optional<core::usgs::Sublocation> sub;
  if (sublocation) {
    sub = must(core::usgs::Sublocation::make(*sublocation), "sublocation");
  }
  return {.station = std::move(where),
          .data = must(core::DailySeries::make(std::move(m), std::move(axis),
                                               std::move(values), statistic),
                       "daily series"),
          .sublocation = std::move(sub)};
}

io::StationNcWriteOptions usgs_options(std::string title) {
  return {.title = std::move(title),
          .institution = "U.S. Geological Survey",
          .source = "USGS Water Data API (daily values)",
          .references = std::nullopt,
          .comment = std::nullopt};
}

}  // namespace

std::chrono::sys_seconds canonical_now() {
  return std::chrono::sys_seconds{std::chrono::sys_days{
             std::chrono::year{2026} / std::chrono::October /
             std::chrono::day{6}}} +
         std::chrono::hours{12};
}

Canonical orthogonal() {
  const std::int64_t t0 = 1700000000000;
  std::vector<core::TimeAxis> axes{
      {ms(t0), ms(t0 + 360000), ms(t0 + 720000), ms(t0 + 1080000)}};
  std::vector<core::Variable> variables{
      {.meta = water_level(),
       .per_station = {{v(0.5), v(0.6), v(0.7), v(0.8)},
                       {v(1), dry, v(1.2), v(1.3)}}},
      {.meta = water_temperature(),
       .per_station = {{v(20), v(21), v(22), v(23.5)},
                       {missing, missing, missing, missing}}}};
  return {
      .name = "station_timeseries_orthogonal",
      .table = table(std::move(variables), std::move(axes), two_stations(0, 0)),
      .options = example_options()};
}

Canonical incomplete() {
  const std::int64_t t0 = 1700000000000;
  std::vector<core::TimeAxis> axes{{ms(t0), ms(t0 + 360000), ms(t0 + 720000)},
                                   {ms(t0), ms(t0 + 900000), ms(t0 + 1800000),
                                    ms(t0 + 2700000), ms(t0 + 3600000)}};
  std::vector<core::Variable> variables{
      {.meta = water_level(),
       .per_station = {{v(0.5), v(0.6), v(0.7)},
                       {v(1), dry, v(1.2), v(1.3), v(1.4)}}},
      {.meta = water_temperature(),
       .per_station = {{v(20), v(21), v(22)},
                       {missing, missing, missing, missing, missing}}}};
  return {
      .name = "station_timeseries_incomplete",
      .table = table(std::move(variables), std::move(axes), two_stations(0, 1)),
      .options = example_options()};
}

Canonical registry() {
  const std::int64_t t0 = 1700000000000;
  core::TimeAxis axis{ms(t0), ms(t0 + 3600000)};
  std::vector<core::Variable> variables;
  // Every registry quantity: `difference` is the last (quantity.hpp).
  for (std::size_t q = 0;
       q <= static_cast<std::size_t>(core::Quantity::difference); ++q) {
    const auto quantity = static_cast<core::Quantity>(q);
    const core::QuantityInfo row = core::info(quantity);
    std::optional<std::string_view> unit_text = row.canonical_unit;
    if (quantity == core::Quantity::difference) {
      unit_text = "m";  // the unit of its operands
    }
    std::optional<core::VerticalDatum> datum;
    if (core::datum_applicable(core::QuantityId{quantity})) {
      datum = core::VerticalDatum::navd88;
    }
    variables.push_back(
        {.meta = meta(quantity, std::string{row.long_name}, unit_text, datum),
         .per_station = {{v(1.0), v(2.0)}}});
  }
  variables.push_back(
      {.meta = meta(core::GenericQuantity::value(), "gauge reading", "ft",
                    core::VerticalDatum::stnd),
       .per_station = {{v(3.25), missing}}});
  variables.push_back(
      {.meta = meta(must(core::GenericQuantity::parse(
                             {.token = "sea_water_x_velocity",
                              .standard_name = "sea_water_x_velocity"}),
                         "generic"),
                    "grid-relative current x", "m s-1"),
       .per_station = {{v(-0.5), v(0.25)}}});
  variables.push_back(
      {.meta =
           meta(must(core::GenericQuantity::parse(
                         {.token = "probe_temperature", .standard_name = ""}),
                     "generic"),
                "probe temperature", "degF"),
       .per_station = {{v(50.0), v(51.5)}}});
  std::vector<core::StationRow> rows{
      {.station = station("8761724", "Grand Isle, LA", 29.2633, -89.9567),
       .axis = 0}};
  return {
      .name = "station_timeseries_registry",
      .table = table(std::move(variables), {std::move(axis)}, std::move(rows)),
      .options = {.title = "Every registry quantity",
                  .institution = std::nullopt,
                  .source = "MetOceanViewer test fixture",
                  .references = "https://cfconventions.org",
                  .comment = "values illustrative"}};
}

std::vector<Canonical> all() {
  return {orthogonal(), incomplete(), registry()};
}

CanonicalDaily daily_orthogonal() {
  const core::SeriesMeta discharge =
      meta(core::Quantity::discharge, "Discharge", "m3 s-1");
  const core::usgs::StatisticId mean = core::usgs::StatisticId::mean();
  std::vector<io::DailyAtStation> stations;
  stations.push_back(
      daily(usgs_site("USGS-01646500",
                      "POTOMAC RIVER NEAR WASH, DC LITTLE FALLS PUMP STA",
                      38.94977778, -77.12763889),
            discharge, {0, 1, 2}, {v(350.5), v(342.25), missing}, mean));
  stations.push_back(
      daily(usgs_site("USGS-01638500", "POTOMAC RIVER AT POINT OF ROCKS, MD",
                      39.27388889, -77.54305556),
            discharge, {0, 1, 2}, {v(301.0), v(298.75), v(290.5)}, mean));
  return {.name = "station_timeseries_daily_orthogonal",
          .stations = std::move(stations),
          .options = usgs_options("Daily mean discharge")};
}

CanonicalDaily daily_incomplete() {
  const core::SeriesMeta gage = meta(core::Quantity::water_level, "Gage height",
                                     "m", core::VerticalDatum::stnd);
  const core::usgs::StatisticId maximum = core::usgs::StatisticId::maximum();
  std::vector<io::DailyAtStation> stations;
  stations.push_back(
      daily(usgs_site("USGS-01646500",
                      "POTOMAC RIVER NEAR WASH, DC LITTLE FALLS PUMP STA",
                      38.94977778, -77.12763889),
            gage, {0, 1, 2}, {v(1.25), v(1.5), v(1.75)}, maximum));
  stations.push_back(daily(
      usgs_site("USGS-02431011", "TENN-TOM WATERWAY AT LOCK A NEAR AMORY, MS",
                33.9734, -88.4932),
      gage, {1, 4}, {v(2.5), missing}, maximum, "Tailwater"));
  return {.name = "station_timeseries_daily_incomplete",
          .stations = std::move(stations),
          .options = usgs_options("Daily maximum gage height")};
}

CanonicalDaily daily_spread() {
  const core::SeriesMeta temperature =
      meta(core::Quantity::water_temperature, "Temperature, water", "degC");
  const auto deviation =
      must(core::usgs::StatisticId::make("00009"), "statistic");
  std::vector<io::DailyAtStation> stations;
  stations.push_back(
      daily(usgs_site("USGS-01646500",
                      "POTOMAC RIVER NEAR WASH, DC LITTLE FALLS PUMP STA",
                      38.94977778, -77.12763889),
            temperature, {0, 1}, {v(0.5), v(0.75)}, deviation));
  return {
      .name = "station_timeseries_daily_spread",
      .stations = std::move(stations),
      .options = usgs_options("Daily standard deviation of water temperature")};
}

std::vector<CanonicalDaily> all_daily() {
  return {daily_orthogonal(), daily_incomplete(), daily_spread()};
}

std::filesystem::path write(const CanonicalDaily& c,
                            const std::filesystem::path& dir) {
  const std::filesystem::path path = dir / (std::string{c.name} + ".nc");
  const auto written =
      io::write_station_netcdf(path, c.stations, c.options, canonical_now());
  if (not written) {
    throw std::runtime_error{"write_station_netcdf failed for " +
                             path.string()};
  }
  return path;
}

std::filesystem::path write(const Canonical& c,
                            const std::filesystem::path& dir) {
  const std::filesystem::path path = dir / (std::string{c.name} + ".nc");
  const auto written =
      io::write_station_netcdf(path, c.table, c.options, canonical_now());
  if (not written) {
    throw std::runtime_error{"write_station_netcdf failed for " +
                             path.string()};
  }
  return path;
}

}  // namespace mov::test::station_nc
