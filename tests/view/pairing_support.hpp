// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Runs, observations and gauges for the tests of the adjusted table, of what
// is asked of a gauge, and of pairing.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"
#include "view_test_support.hpp"

namespace mov::test::pairing {

using mov::view::LayerId;
using mov::view::LayerRole;
using mov::view::ProjectStationRef;
using mov::view::StationRef;

/// The place at `lat`, `lon`; REQUIREs that there is one.
[[nodiscard]] inline core::Location at(double lat, double lon) {
  const auto place = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(place.has_value());
  return *place;
}

/// Degrees of latitude in a meter on core::distance's sphere.
inline constexpr double degrees_per_meter = 1.0 / 111'195.08;
/// `meters` north of `from`; south when negative.
[[nodiscard]] inline core::Location north_of(core::Location from,
                                             double meters) {
  return at(from.lat() + (meters * degrees_per_meter), from.lon());
}

[[nodiscard]] constexpr core::Length meters(double m) {
  return core::Length::in(m, core::LengthUnit::meter);
}

// ---- Tables and layers ------------------------------------------------------

inline constexpr core::Time first_time{
    std::chrono::sys_days{std::chrono::year{2020} / 9 / 16}};

/// A column of a file: what it says, and the hourly values of each station
/// (nullopt: missing). A table's stations all have as many.
struct TestColumn {
  core::QuantityId quantity;
  std::optional<core::Unit> unit = std::nullopt;
  std::optional<core::VerticalDatum> datum = std::nullopt;
  std::vector<std::vector<std::optional<double>>> values{};
};

[[nodiscard]] inline core::SeriesMeta meta_of(const TestColumn& c) {
  core::SeriesMeta meta =
      core::SeriesMeta::make({.quantity = c.quantity, .unit = c.unit});
  if (not c.datum) {
    return meta;
  }
  auto on = meta.assume_datum(*c.datum);
  REQUIRE(on.has_value());
  return *std::move(on);
}

/// The table of `columns` at `places`; a column without values has 1.0 at
/// every station, at `times` hours from `start` on.
[[nodiscard]] inline std::shared_ptr<const core::StationTable> table(
    std::span<const core::Location> places,
    const std::vector<TestColumn>& columns, std::size_t times = 1,
    core::Time start = first_time) {
  std::vector<core::Variable> filled;
  for (const TestColumn& c : columns) {
    std::vector<core::Column> per_station(
        places.size(), core::Column(times, core::finite_or_missing(1.0)));
    if (not c.values.empty()) {
      REQUIRE(c.values.size() == places.size());
      std::ranges::transform(
          c.values, per_station.begin(),
          [](const std::vector<std::optional<double>>& values) {
            core::Column out;
            std::ranges::transform(values, std::back_inserter(out),
                                   [](std::optional<double> v) {
                                     return v ? core::finite_or_missing(*v)
                                              : core::Sample{core::Missing{}};
                                   });
            return out;
          });
    }
    filled.push_back(
        {.meta = meta_of(c), .per_station = std::move(per_station)});
  }
  std::vector<core::Time> axis;
  std::ranges::transform(
      std::views::iota(std::size_t{0}, times), std::back_inserter(axis),
      [start](std::size_t i) { return start + std::chrono::hours{i}; });
  std::vector<core::StationRow> rows;
  std::ranges::transform(
      std::views::iota(std::size_t{0}, places.size()), std::back_inserter(rows),
      [&](std::size_t i) {
        return core::StationRow{
            .station =
                {.id = core::StationKey::make(std::format("s{}", i)).value(),
                 .name = core::StationText::make("").value(),
                 .location = places[i],
                 .native = std::nullopt,
                 .source = std::nullopt},
            .axis = 0};
      });
  auto made = core::StationTable::make(std::move(filled), {std::move(axis)},
                                       std::move(rows));
  REQUIRE(made.has_value());
  return std::make_shared<const core::StationTable>(*std::move(made));
}

/// The settings `fields`; REQUIREs that they fit.
[[nodiscard]] inline core::SeriesSettings settings(
    const core::StationTable& of, core::SeriesSettings::Fields fields) {
  auto made = core::SeriesSettings::make(of.schema(), std::move(fields));
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// `table` as the file has it.
[[nodiscard]] inline mov::view::AdjustedTable as_read(
    std::shared_ptr<const core::StationTable> table) {
  const core::SeriesSettings none =
      core::SeriesSettings::as_read(table->schema());
  return {std::move(table), none};
}

inline constexpr core::QuantityId water_level{core::Quantity::water_level};

/// A water level in meters, on `datum`.
[[nodiscard]] inline TestColumn level(
    std::optional<core::VerticalDatum> datum = std::nullopt) {
  return {.quantity = water_level,
          .unit = core::Unit{core::LengthUnit::meter},
          .datum = datum};
}

/// A shown layer of the stations of `stations`.
[[nodiscard]] inline mov::view::PairingLayer layer(
    std::uint32_t id, LayerRole role, mov::view::AdjustedTable stations) {
  const std::vector<core::Location> places =
      core::to_vector(std::views::iota(std::size_t{0}, stations.size()) |
                      std::views::transform([&stations](std::size_t i) {
                        return stations.location(core::StationIndex{i});
                      }));
  auto payload = std::make_shared<const mov::view::ProjectPayload>(
      mov::view::build_project_payload(LayerId{id}, places));
  return {.id = LayerId{id},
          .role = role,
          .shown = true,
          .placed = {std::move(stations), std::move(payload)}};
}

[[nodiscard]] inline mov::view::PairingLayer run(
    std::uint32_t id, const std::vector<core::Location>& places,
    const std::vector<TestColumn>& columns = {level()}) {
  return layer(id, LayerRole::model, as_read(table(places, columns)));
}
/// A run of one hour, on 13 September of `year`.
[[nodiscard]] inline mov::view::PairingLayer run_in(
    int year, std::uint32_t id, const std::vector<core::Location>& places,
    const std::vector<TestColumn>& columns = {level()}) {
  const core::Time start{
      std::chrono::sys_days{std::chrono::year{year} / 9 / 13}};
  return layer(id, LayerRole::model, as_read(table(places, columns, 1, start)));
}
[[nodiscard]] inline mov::view::PairingLayer observations(
    std::uint32_t id, const std::vector<core::Location>& places,
    const std::vector<TestColumn>& columns = {level()}) {
  return layer(id, LayerRole::observations, as_read(table(places, columns)));
}

/// Observations of one hour, on 13 September of `year`.
[[nodiscard]] inline mov::view::PairingLayer observations_in(
    int year, std::uint32_t id, const std::vector<core::Location>& places,
    const std::vector<TestColumn>& columns = {level()}) {
  mov::view::PairingLayer made = run_in(year, id, places, columns);
  made.role = LayerRole::observations;
  return made;
}

[[nodiscard]] constexpr ProjectStationRef station(std::uint32_t layer,
                                                  std::uint32_t i = 0) {
  return {.layer = LayerId{layer}, .station = i};
}

// ---- Gauges -----------------------------------------------------------------

/// A gauge of a test catalog: its id, its place, and the network's object of
/// the catalog file ({} is a gauge that says nothing).
struct TestGauge {
  std::string id;
  core::Location place;
  std::string_view says = "{}";
};

inline constexpr std::string_view observes_levels =
    R"({"observed":["six_minute"]})";
inline constexpr std::string_view predicts_only =
    R"({"predictions":"any_interval"})";
/// A site with a gage height (STND), from 2001 on.
inline constexpr std::string_view gage_height =
    R"({"series":[{"id":"00000000000000000000000000000001",)"
    R"("parameter":"00065","statistic":"00011","primary":true,"first":"2001-01-01"}]})";

/// The catalog file of `token`, whose stations have their object at `key`.
[[nodiscard]] inline std::string catalog_of(
    std::string_view token, std::string_view key,
    const std::vector<TestGauge>& gauges) {
  return mov::test::catalog_text(
      token,
      core::joined(
          core::to_vector(
              gauges | std::views::transform([key](const TestGauge& g) {
                return std::format(
                    R"({{"id":"{}","name":"","lon":{},"lat":{},"{}":{}}})",
                    g.id, g.place.lon(), g.place.lat(), key, g.says);
              })),
          ","));
}

template <io::CatalogProvider P>
[[nodiscard]] mov::view::SharedGauges<P> gauges(io::Catalog<P> catalog) {
  return mov::view::SharedGauges<P>{
      std::make_shared<const io::Catalog<P>>(std::move(catalog))};
}

/// What `gauges` have of P: its catalog, or why there is none.
template <io::CatalogProvider P>
[[nodiscard]] mov::view::NetworkGauges<P>& network(mov::view::Gauges& gauges) {
  return std::get<mov::view::NetworkGauges<P>>(gauges);
}
/// P's gauges, which are installed.
template <io::CatalogProvider P>
[[nodiscard]] const mov::view::SharedGauges<P>& installed_of(
    const mov::view::Gauges& gauges) {
  return std::get<mov::view::SharedGauges<P>>(
      std::get<mov::view::NetworkGauges<P>>(gauges));
}

/// No network's catalog can be read: files alone are paired.
[[nodiscard]] inline mov::view::Gauges none_installed() {
  mov::view::Gauges out;
  mov::view::for_each_catalog_provider(
      [&out]<class P>() { network<P>(out) = mov::view::Unavailable{}; });
  return out;
}

struct TestGauges {
  std::vector<TestGauge> coops{};
  std::vector<TestGauge> usgs{};
  std::vector<TestGauge> ndbc{};
};

/// Every network's catalog, installed.
[[nodiscard]] inline mov::view::Gauges installed(const TestGauges& given) {
  using namespace mov::test::view;
  mov::view::Gauges out;
  network<Coops>(out) = gauges(
      catalog_from_text<Coops>(catalog_of("noaa_coops", "coops", given.coops)));
  network<Usgs>(out) =
      gauges(catalog_from_text<Usgs>(catalog_of("usgs", "usgs", given.usgs)));
  network<Ndbc>(out) =
      gauges(catalog_from_text<Ndbc>(catalog_of("ndbc", "ndbc", given.ndbc)));
  return out;
}

/// The gauge of P with the id `text`.
template <io::CatalogProvider P>
[[nodiscard]] mov::view::CatalogRef<P> gauge(std::string_view text) {
  auto id = core::StationId<P>::make(text);
  REQUIRE(id.has_value());
  return {.id = *std::move(id)};
}
[[nodiscard]] inline auto coops(std::string_view id) {
  return gauge<core::provider::Coops>(id);
}
[[nodiscard]] inline auto usgs(std::string_view id) {
  return gauge<core::provider::Usgs>(id);
}
[[nodiscard]] inline auto ndbc(std::string_view id) {
  return gauge<core::provider::Ndbc>(id);
}

}  // namespace mov::test::pairing
