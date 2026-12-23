// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/country.hpp"
#include "mov/view/type_visibility.hpp"

/// The catalog providers as the Data tab's "Observation networks" show
/// them (docs/gui-design.md sections 5.2 and 6.6): each provider's name and
/// country, its station types, and what a switch does to the shown types.
/// The tree of rows itself is network_tree.hpp's.
namespace mov::view {

/// A catalog provider, its name as the Data tab shows it, and where it
/// sits there: under the country of the agency that runs it, or
/// International (decision 113), at its rank among that country's networks.
struct NetworkInfo {
  core::DataSource source;
  std::string_view label;
  Country country;
  /// Its place among its country's networks in the Data tab, lower first:
  /// unique within a country (checked below). The table's own order is
  /// identity, never shown (network_of).
  std::size_t display_rank;
};

/// The catalog providers: row n is io::CatalogProviders' entry n (checked
/// below), so a new provider is one more entry there and one more row here,
/// appended anywhere. That order numbers per-provider state (network_of)
/// and is never shown: the Data tab orders its rows by country and
/// display_rank (network_tree.hpp).
inline constexpr std::array network_table{
    NetworkInfo{.source = core::DataSource::noaa_coops,
                .label = "NOAA CO-OPS",
                .country = united_states,
                .display_rank = 0},
    NetworkInfo{.source = core::DataSource::usgs,
                .label = "USGS",
                .country = united_states,
                .display_rank = 1},
    NetworkInfo{.source = core::DataSource::ndbc,
                .label = "NDBC",
                .country = united_states,
                .display_rank = 2},
};
static_assert(std::ranges::all_of(network_table,
                                  [](const NetworkInfo& a) {
                                    return std::ranges::count_if(
                                               network_table,
                                               [&a](const NetworkInfo& b) {
                                                 return b.country ==
                                                            a.country and
                                                        b.display_rank ==
                                                            a.display_rank;
                                               }) == 1;
                                  }),
              "display_rank is unique within a country");
static_assert(std::ranges::all_of(network_table,
                                  [](const NetworkInfo& row) {
                                    return has_name(row.country);
                                  }),
              "every network's country has a row in country_table");

/// A catalog provider's place in network_table and io::CatalogProviders:
/// what per-provider state in app (a layer, a refresh, a load report) is
/// indexed by.
template <io::CatalogProvider P>
inline constexpr std::size_t network_of =
    core::index_of_type<io::CatalogProviders, P>;

namespace detail {

[[nodiscard]] constexpr bool network_table_follows_catalog_providers() {
  bool same = network_table.size() == io::CatalogProviders::size;
  core::for_each_type(io::CatalogProviders{}, [&same]<class P>() {
    same = same and network_of<P> < network_table.size() and
           network_table[network_of<P>].source == P::source;
  });
  return same;
}
static_assert(network_table_follows_catalog_providers(),
              "network_table has a row per io::CatalogProviders entry, in "
              "its order");

}  // namespace detail

/// The place of `source` in network_table; nullopt for a source that is no
/// catalog provider (a model, a project file).
[[nodiscard]] constexpr std::optional<std::size_t> network_index(
    core::DataSource source) noexcept {
  const auto found =
      std::ranges::find(network_table, source, &NetworkInfo::source);
  if (found == network_table.end()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(found - network_table.begin());
}

/// A catalog provider's name as the Data tab, the toasts and the log show
/// it.
template <io::CatalogProvider P>
inline constexpr std::string_view network_label =
    network_table[network_of<P>].label;

/// Calls `f.template operator()<P>()` for each catalog provider, in
/// network_table's order.
template <class F>
constexpr void for_each_catalog_provider(F&& f) {
  core::for_each_type(io::CatalogProviders{}, std::forward<F>(f));
}

/// A station type's name as its Data tab row shows it (station_type_views).
[[nodiscard]] constexpr std::string_view label(core::StationType t) noexcept {
  return view_of(t).label;
}

/// The provider's types, as a set.
[[nodiscard]] constexpr core::TypeSet types_of(core::DataSource s) noexcept {
  return std::ranges::fold_left(
      core::every_station_type, core::TypeSet{},
      [s](core::TypeSet set, core::StationType t) {
        return core::source_of(t) == s ? set | core::TypeSet{t} : set;
      });
}

/// `shown` with `types` on, or off.
[[nodiscard]] constexpr core::TypeSet with_types(core::TypeSet shown,
                                                 core::TypeSet types,
                                                 bool on) noexcept {
  return on ? shown | types : shown - types;
}

/// How much of a row's types are shown: its eye or switch reads on for
/// `all`, off for `none`, and shows a mixed state for `some`.
enum class Coverage : std::uint8_t { none, some, all };

}  // namespace mov::view
