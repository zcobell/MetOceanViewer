// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <variant>

#include "mov/core/enum_set.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/station.hpp"

/// The station types of decision 70 (docs/gui-design.md section 5.2): what
/// the map's per-type layers show and what `stations list --type` filters
/// by. Each type belongs to one provider. A station has one or more of its
/// provider's types, assigned from its capabilities by station_types; a
/// CO-OPS station that serves nothing v5 offers has none, and no catalog
/// keeps it (serves_anything).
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
  switch (t) {
    case StationType::coops_water_level:
    case StationType::coops_met:
    case StationType::coops_air_gap:
    case StationType::coops_predictions:
      return DataSource::noaa_coops;
    case StationType::usgs_stream:
      return DataSource::usgs;
    case StationType::ndbc_buoy:
    case StationType::ndbc_fixed:
      break;
  }
  return DataSource::ndbc;
}
static_assert(std::ranges::all_of(station_type_table,
                                  [](const StationTypeInfo& row) {
                                    return source_of(row.type) == row.source;
                                  }));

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

/// Provider P's types as a set: what `--type` filters by when not given.
template <Provider P>
[[nodiscard]] constexpr TypeSet every_type_of() noexcept {
  TypeSet out;
  for (const StationType t : station_types_of<P>()) {
    out.insert(t);
  }
  return out;
}

/// No station type has the token.
struct UnknownTypeToken {
  friend constexpr bool operator==(UnknownTypeToken,
                                   UnknownTypeToken) = default;
};

/// The token names a type of another provider's stations: `owner`'s.
struct OtherProviderTypeToken {
  DataSource owner;
  friend constexpr bool operator==(OtherProviderTypeToken,
                                   OtherProviderTypeToken) = default;
};

/// Why a token is not one of a provider's station types.
using StationTypeTokenError =
    std::variant<UnknownTypeToken, OtherProviderTypeToken>;

/// Provider P's type with exactly this token (case-sensitive): the CLI's
/// `--type` filter.
template <Provider P>
[[nodiscard]] constexpr std::expected<StationType, StationTypeTokenError>
parse_station_type(std::string_view token) noexcept {
  const auto row =
      std::ranges::find(station_type_table, token, &StationTypeInfo::token);
  if (row == station_type_table.end()) {
    return std::unexpected{UnknownTypeToken{}};
  }
  if (row->source != P::source) {
    return std::unexpected{OtherProviderTypeToken{.owner = row->source}};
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
  const auto when = [](bool has, StationType t) {
    return has ? TypeSet{t} : TypeSet{};
  };
  const TypeSet sensors =
      when(not caps.observed.empty(), StationType::coops_water_level) |
      when(not caps.met.empty(), StationType::coops_met) |
      when(caps.air_gap, StationType::coops_air_gap);
  return sensors.empty() and
                 caps.predictions == coops::Predictions::any_interval
             ? TypeSet{StationType::coops_predictions}
             : sensors;
}

/// Every USGS site is a stream gauge.
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<provider::Usgs>& /*caps*/) noexcept {
  return TypeSet{StationType::usgs_stream};
}

/// The NDBC platform types (activestations.xml `type`) of buoys (decision
/// 70): moored buoys, the TAO array, DART buoys (those with only DART data
/// are not in the catalog, decision 39) and uncrewed surface vehicles. The
/// fixed ones are C-MAN stations (`fixed`), oil rigs (`oilrig`) and
/// `other`.
inline constexpr std::array<std::string_view, 4> ndbc_buoy_platforms{
    "buoy", "tao", "dart", "usv"};

/// An NDBC station is a buoy when its platform type is one of
/// ndbc_buoy_platforms (exactly: no case folding), else a fixed station. A
/// platform type the list does not have, an empty one included, is fixed.
[[nodiscard]] constexpr TypeSet station_types(
    const Capabilities<provider::Ndbc>& caps) noexcept {
  return std::ranges::contains(ndbc_buoy_platforms, caps.platform_type.view())
             ? TypeSet{StationType::ndbc_buoy}
             : TypeSet{StationType::ndbc_fixed};
}

/// How long a USGS series stays current after its last value, counted
/// back from the day the catalog was generated (decision 92). The catalog
/// itself may be up to 30 days old before it is refreshed
/// (docs/station-catalog.md section 10, `is_stale`), so a site drawn
/// current may have stopped reporting up to about 60 days ago.
inline constexpr std::chrono::days usgs_current_within{30};

/// Whether a USGS site is current (decision 92; a site that is not is
/// drawn dimmed): one of its series has no last day, or a last day at most
/// usgs_current_within before `generated`. A series' last day is the day
/// of its last value (decision 33 keeps ended series), so "no last day"
/// alone would end every site a day after the catalog was fetched. A site
/// with no series is not current.
[[nodiscard]] bool usgs_site_current(const Capabilities<provider::Usgs>& caps,
                                     std::chrono::sys_days generated) noexcept;

/// Whether a station serves anything v5 offers: whether it has a station
/// type. A catalog keeps no other station (decision 91), whichever list
/// named it; this is the CO-OPS merge's one keep rule
/// (io::wire::coops::merge_station_lists).
template <Provider P>
[[nodiscard]] constexpr bool serves_anything(
    const Capabilities<P>& caps) noexcept {
  return not station_types(caps).empty();
}

}  // namespace mov::core
