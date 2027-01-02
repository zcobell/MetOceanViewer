// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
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
  kartverket_tide_gauge,
  pegelonline_river,
  pegelonline_coast,
  uk_ea_tide_gauge,
  uk_ea_river,
  eccc_river,
  jma_tides_tide_gauge,
  ioos_water_level,
  geonet_tide_gauge,
  geonet_lake,
  qld_rivers_river,
  qld_tides_tide_gauge,
  vic_rivers_river,
  sa_water_river,
  sa_water_tide_gauge,
};

/// One row of the type table.
struct StationTypeInfo {
  StationType type;
  /// The provider whose stations have the type.
  DataSource source;
  /// The type's token: its provider's token (to_token(source)), '.', then
  /// its name, a lower-case letter then lower-case letters and '_'
  /// ("noaa_coops.water_level"; decision 116). What the CLI prints and its
  /// `--type` takes, and the station GeoJSON's property name. Qualified by
  /// the network, so two networks may each have a `water_level` type.
  std::string_view token;
};

/// The type table: one row per type, in enumerator order, each provider's
/// rows together in the order the Data panel and the CLI list them.
inline constexpr std::array station_type_table{
    StationTypeInfo{.type = StationType::coops_water_level,
                    .source = DataSource::noaa_coops,
                    .token = "noaa_coops.water_level"},
    StationTypeInfo{.type = StationType::coops_met,
                    .source = DataSource::noaa_coops,
                    .token = "noaa_coops.met"},
    StationTypeInfo{.type = StationType::coops_air_gap,
                    .source = DataSource::noaa_coops,
                    .token = "noaa_coops.air_gap"},
    StationTypeInfo{.type = StationType::coops_predictions,
                    .source = DataSource::noaa_coops,
                    .token = "noaa_coops.predictions"},
    StationTypeInfo{.type = StationType::usgs_stream,
                    .source = DataSource::usgs,
                    .token = "usgs.stream"},
    StationTypeInfo{.type = StationType::ndbc_buoy,
                    .source = DataSource::ndbc,
                    .token = "ndbc.buoy"},
    StationTypeInfo{.type = StationType::ndbc_fixed,
                    .source = DataSource::ndbc,
                    .token = "ndbc.fixed"},
    StationTypeInfo{.type = StationType::kartverket_tide_gauge,
                    .source = DataSource::kartverket,
                    .token = "kartverket.tide_gauge"},
    StationTypeInfo{.type = StationType::pegelonline_river,
                    .source = DataSource::pegelonline,
                    .token = "pegelonline.river"},
    StationTypeInfo{.type = StationType::pegelonline_coast,
                    .source = DataSource::pegelonline,
                    .token = "pegelonline.coast"},
    StationTypeInfo{.type = StationType::uk_ea_tide_gauge,
                    .source = DataSource::uk_ea,
                    .token = "uk_ea.tide_gauge"},
    StationTypeInfo{.type = StationType::uk_ea_river,
                    .source = DataSource::uk_ea,
                    .token = "uk_ea.river"},
    StationTypeInfo{.type = StationType::eccc_river,
                    .source = DataSource::eccc,
                    .token = "eccc.river"},
    StationTypeInfo{.type = StationType::jma_tides_tide_gauge,
                    .source = DataSource::jma_tides,
                    .token = "jma_tides.tide_gauge"},
    StationTypeInfo{.type = StationType::ioos_water_level,
                    .source = DataSource::ioos,
                    .token = "ioos.water_level"},
    StationTypeInfo{.type = StationType::geonet_tide_gauge,
                    .source = DataSource::geonet,
                    .token = "geonet.tide_gauge"},
    StationTypeInfo{.type = StationType::geonet_lake,
                    .source = DataSource::geonet,
                    .token = "geonet.lake"},
    StationTypeInfo{.type = StationType::qld_rivers_river,
                    .source = DataSource::qld_rivers,
                    .token = "qld_rivers.river"},
    StationTypeInfo{.type = StationType::qld_tides_tide_gauge,
                    .source = DataSource::qld_tides,
                    .token = "qld_tides.tide_gauge"},
    StationTypeInfo{.type = StationType::vic_rivers_river,
                    .source = DataSource::vic_rivers,
                    .token = "vic_rivers.river"},
    StationTypeInfo{.type = StationType::sa_water_river,
                    .source = DataSource::sa_water,
                    .token = "sa_water.river"},
    StationTypeInfo{.type = StationType::sa_water_tide_gauge,
                    .source = DataSource::sa_water,
                    .token = "sa_water.tide_gauge"},
};

/// Every type, in enumerator order: the table's.
inline constexpr auto every_station_type =
    []<std::size_t... I>(std::index_sequence<I...> /*rows*/) {
      return std::array{station_type_table[I].type...};
    }(std::make_index_sequence<station_type_table.size()>{});

/// Whether `t` is the last enumerator. A switch without a default, so a new
/// enumerator stops the build here (-Wswitch); the static_assert below then
/// holds only once station_type_table has its row, in enumerator order.
[[nodiscard]] constexpr bool is_last(StationType t) noexcept {
  // #lizard forgives (one branch, however long the list)
  switch (t) {
    case StationType::coops_water_level:
    case StationType::coops_met:
    case StationType::coops_air_gap:
    case StationType::coops_predictions:
    case StationType::usgs_stream:
    case StationType::ndbc_buoy:
    case StationType::ndbc_fixed:
    case StationType::kartverket_tide_gauge:
    case StationType::pegelonline_river:
    case StationType::pegelonline_coast:
    case StationType::uk_ea_tide_gauge:
    case StationType::uk_ea_river:
    case StationType::eccc_river:
    case StationType::jma_tides_tide_gauge:
    case StationType::ioos_water_level:
    case StationType::geonet_tide_gauge:
    case StationType::geonet_lake:
    case StationType::qld_rivers_river:
    case StationType::qld_tides_tide_gauge:
    case StationType::vic_rivers_river:
    case StationType::sa_water_river:
      return false;
    case StationType::sa_water_tide_gauge:
      break;
  }
  return true;
}
static_assert(is_last(every_station_type.back()) and
                  indexed_by_enumerator(every_station_type),
              "station_type_table has a row per StationType, in order");

template <>
struct Enumerators<StationType> {
  static constexpr const auto& values = every_station_type;
};

/// The types a station has, or the types a layer shows.
using TypeSet = EnumSet<StationType>;

/// The type's row.
[[nodiscard]] constexpr const StationTypeInfo& info(StationType t) noexcept {
  return station_type_table[static_cast<std::size_t>(t)];
}

/// The type's token: "noaa_coops.water_level", "usgs.stream", "ndbc.buoy".
[[nodiscard]] constexpr std::string_view to_token(StationType t) noexcept {
  return info(t).token;
}

/// The type's name within its network: its token after the network's token
/// and the '.' ("water_level"). Unique among one provider's types only.
[[nodiscard]] constexpr std::string_view name_of(StationType t) noexcept {
  return info(t).token.substr(to_token(info(t).source).size() + 1);
}

/// The provider whose stations have the type.
[[nodiscard]] constexpr DataSource source_of(StationType t) noexcept {
  return info(t).source;
}

namespace detail {

/// A row's token is its provider's token, '.', then a name: a lower-case
/// letter, then lower-case letters and '_'.
[[nodiscard]] constexpr bool is_type_token(
    const StationTypeInfo& row) noexcept {
  const auto lower = [](char c) { return c >= 'a' and c <= 'z'; };
  const std::string_view network = to_token(row.source);
  if (not row.token.starts_with(network) or
      row.token.size() <= network.size() + 1 or
      row.token[network.size()] != '.') {
    return false;
  }
  const std::string_view name = row.token.substr(network.size() + 1);
  return lower(name.front()) and std::ranges::all_of(name, [&](char c) {
           return lower(c) or c == '_';
         });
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
  return indexed_by_enumerator(t, &StationTypeInfo::type) and
         std::ranges::all_of(t, unique_token) and
         std::ranges::all_of(t, is_type_token) and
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
  return TypeSet::where(
      [](StationType t) { return source_of(t) == P::source; });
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

/// The type with exactly this token (case-sensitive), if any.
[[nodiscard]] constexpr std::optional<StationType> parse_station_type_token(
    std::string_view token) noexcept {
  const auto row =
      std::ranges::find(station_type_table, token, &StationTypeInfo::token);
  if (row == station_type_table.end()) {
    return std::nullopt;
  }
  return row->type;
}

/// Provider P's type with exactly this token, or with exactly this name
/// (name_of; case-sensitive): the CLI's `--type` filter, whose command
/// already names the provider. Another provider's token is
/// OtherProviderTypeToken; a bare name is looked up among P's types only.
template <Provider P>
[[nodiscard]] constexpr std::expected<StationType, StationTypeTokenError>
parse_station_type(std::string_view text) noexcept {
  if (const auto type = parse_station_type_token(text)) {
    if (source_of(*type) != P::source) {
      return std::unexpected{OtherProviderTypeToken{.owner = source_of(*type)}};
    }
    return *type;
  }
  const auto own = std::ranges::find_if(
      station_type_table, [text](const StationTypeInfo& row) {
        return row.source == P::source and name_of(row.type) == text;
      });
  if (own == station_type_table.end()) {
    return std::unexpected{UnknownTypeToken{}};
  }
  return own->type;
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
