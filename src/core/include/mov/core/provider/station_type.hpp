// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

#include "mov/core/enum_set.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/station.hpp"

/// The station types of decision 70 (docs/gui-design.md section 5.2): what
/// the map's per-type layers show and what `stations list --type` filters
/// by. Each type belongs to one provider. A station has one or more of its
/// provider's types, assigned from its capabilities by station_types; a
/// CO-OPS station that serves nothing v5 offers has none.
namespace mov::core {

enum class StationType : std::uint8_t {
  coops_water_level,
  coops_met,
  coops_air_gap,
  coops_predictions,
  usgs_stream,
  ndbc_buoy,
  ndbc_fixed,
};
inline constexpr std::array every_station_type{
    StationType::coops_water_level, StationType::coops_met,
    StationType::coops_air_gap,     StationType::coops_predictions,
    StationType::usgs_stream,       StationType::ndbc_buoy,
    StationType::ndbc_fixed};

template <>
struct Enumerators<StationType> {
  static constexpr const auto& values = every_station_type;
};

/// The types a station has, or the types a layer shows.
using TypeSet = EnumSet<StationType>;

/// One row of the type table.
struct StationTypeInfo {
  StationType type;
  /// The provider whose stations have the type.
  DataSource source;
  /// The CLI's `--type` token and the station GeoJSON's property name:
  /// unique across providers, a lower-case letter then lower-case letters
  /// and '_'.
  std::string_view token;
};

/// The type table: one row per type, in enumerator order, each provider's
/// rows together in the order the Data tab and the CLI list them.
inline constexpr std::array station_type_table{
    StationTypeInfo{.type = StationType::coops_water_level,
                    .source = DataSource::noaa_coops,
                    .token = "water_level"},
    StationTypeInfo{.type = StationType::coops_met,
                    .source = DataSource::noaa_coops,
                    .token = "met"},
    StationTypeInfo{.type = StationType::coops_air_gap,
                    .source = DataSource::noaa_coops,
                    .token = "air_gap"},
    StationTypeInfo{.type = StationType::coops_predictions,
                    .source = DataSource::noaa_coops,
                    .token = "predictions"},
    StationTypeInfo{.type = StationType::usgs_stream,
                    .source = DataSource::usgs,
                    .token = "stream"},
    StationTypeInfo{.type = StationType::ndbc_buoy,
                    .source = DataSource::ndbc,
                    .token = "buoy"},
    StationTypeInfo{.type = StationType::ndbc_fixed,
                    .source = DataSource::ndbc,
                    .token = "fixed"},
};

/// The type's row.
[[nodiscard]] constexpr const StationTypeInfo& info(StationType t) noexcept {
  return station_type_table[static_cast<std::size_t>(t)];
}

/// The type's token: "water_level", "met", "air_gap", "predictions",
/// "stream", "buoy", "fixed".
[[nodiscard]] constexpr std::string_view to_token(StationType t) noexcept {
  return info(t).token;
}

/// The provider whose stations have the type.
[[nodiscard]] constexpr DataSource source_of(StationType t) noexcept {
  return info(t).source;
}

namespace detail {

[[nodiscard]] constexpr bool is_type_token(std::string_view token) noexcept {
  const auto lower = [](char c) { return c >= 'a' and c <= 'z'; };
  return not token.empty() and lower(token.front()) and
         std::ranges::all_of(token,
                             [&](char c) { return lower(c) or c == '_'; });
}

[[nodiscard]] constexpr std::ptrdiff_t type_count(DataSource s) noexcept {
  return std::ranges::count(station_type_table, s, &StationTypeInfo::source);
}

[[nodiscard]] constexpr bool valid_type_table() noexcept {
  const auto unique_token = [](const StationTypeInfo& row) {
    return std::ranges::count(station_type_table, row.token,
                              &StationTypeInfo::token) == 1;
  };
  // A provider's rows are one run: the type_count rows from its first one.
  const auto one_run = [](const StationTypeInfo& row) {
    const auto first = std::ranges::find(station_type_table, row.source,
                                         &StationTypeInfo::source);
    return std::ranges::all_of(
        first, first + type_count(row.source),
        [&row](const StationTypeInfo& r) { return r.source == row.source; });
  };
  const auto& t = station_type_table;
  return t.size() == every_station_type.size() and
         indexed_by_enumerator(t, &StationTypeInfo::type) and
         std::ranges::all_of(t, unique_token) and
         std::ranges::all_of(t, is_type_token, &StationTypeInfo::token) and
         std::ranges::all_of(t, one_run);
}
static_assert(valid_type_table());

template <DataSource S>
inline constexpr auto types_of_source = [] {
  std::array<StationType, static_cast<std::size_t>(type_count(S))> out{};
  std::ranges::copy_if(every_station_type, out.begin(),
                       [](StationType t) { return source_of(t) == S; });
  return out;
}();

}  // namespace detail

/// Provider P's types, in table order.
template <Provider P>
[[nodiscard]] constexpr std::span<const StationType>
station_types_of() noexcept {
  return detail::types_of_source<P::source>;
}

enum class StationTypeTokenError : std::uint8_t {
  unknown,         // no type has the token
  other_provider,  // the token names another provider's type
};

/// Provider P's type with exactly this token (case-sensitive): the CLI's
/// `--type` filter.
template <Provider P>
[[nodiscard]] constexpr std::expected<StationType, StationTypeTokenError>
parse_station_type(std::string_view token) noexcept {
  const auto row =
      std::ranges::find(station_type_table, token, &StationTypeInfo::token);
  if (row == station_type_table.end()) {
    return std::unexpected{StationTypeTokenError::unknown};
  }
  if (row->source != P::source) {
    return std::unexpected{StationTypeTokenError::other_provider};
  }
  return row->type;
}

/// A CO-OPS station's types: water level when it has an observed series,
/// met when it has a met sensor, air gap when it has the sensor; tide
/// predictions only for a station with none of these whose predictions are
/// harmonic (any interval). A gauge with predictions stays a gauge (decision
/// 60), and a subordinate station (high and low waters only) has no
/// predictions type, as v5.0 offers none of its series. Empty for a station
/// with none of these.
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<provider::Coops>& caps) noexcept {
  TypeSet types;
  if (not caps.observed.empty()) {
    types.insert(StationType::coops_water_level);
  }
  if (not caps.met.empty()) {
    types.insert(StationType::coops_met);
  }
  if (caps.air_gap) {
    types.insert(StationType::coops_air_gap);
  }
  if (types.empty() and caps.predictions == coops::Predictions::any_interval) {
    types.insert(StationType::coops_predictions);
  }
  return types;
}

/// Every USGS site is a stream gauge.
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<provider::Usgs>& /*caps*/) noexcept {
  return TypeSet{StationType::usgs_stream};
}

/// An NDBC station is a buoy when its platform type is exactly "buoy", else
/// a fixed station (an empty platform type included).
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<provider::Ndbc>& caps) noexcept {
  return caps.platform_type.view() == "buoy" ? TypeSet{StationType::ndbc_buoy}
                                             : TypeSet{StationType::ndbc_fixed};
}

}  // namespace mov::core
