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
#include "mov/view/type_visibility.hpp"

/// The Data tab's "Observation networks" (docs/gui-design.md sections 5.2
/// and 6.6): one row per catalog provider with a switch for all its types,
/// and under it one row per station type with its own switch. The rows,
/// their labels and what a switch does to the shown types.
namespace mov::view {

/// A catalog provider and its name as the Data tab shows it.
struct NetworkInfo {
  core::DataSource source;
  std::string_view label;
};

/// The catalog providers, in the order the Data tab lists them: row n is
/// io::CatalogProviders' entry n (checked below), so a new provider is one
/// more entry there and one more row here.
inline constexpr std::array network_table{
    NetworkInfo{.source = core::DataSource::noaa_coops, .label = "NOAA CO-OPS"},
    NetworkInfo{.source = core::DataSource::usgs, .label = "USGS"},
    NetworkInfo{.source = core::DataSource::ndbc, .label = "NDBC"},
};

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

/// One row: a provider's (`type` empty) or one of its types'. `network` is
/// the provider's place in network_table (a valid index: the rows come from
/// network_rows).
struct NetworkRow {
  std::size_t network;
  std::optional<core::StationType> type;

  [[nodiscard]] constexpr core::DataSource source() const noexcept {
    return network_table[network].source;
  }
  friend constexpr bool operator==(const NetworkRow&,
                                   const NetworkRow&) = default;
};

/// Every row, top to bottom: each provider of network_table, then its
/// types in the order of core's type table.
inline constexpr auto network_rows = [] {
  std::array<NetworkRow, network_table.size() + core::every_station_type.size()>
      rows{};
  std::size_t i = 0;
  for (std::size_t n = 0; n < network_table.size(); ++n) {
    rows[i++] = NetworkRow{.network = n, .type = std::nullopt};
    for (const core::StationTypeInfo& row : core::station_type_table) {
      if (row.source == network_table[n].source) {
        rows[i++] = NetworkRow{.network = n, .type = row.type};
      }
    }
  }
  return rows;
}();

/// The row's label: its type's, or its provider's.
[[nodiscard]] constexpr std::string_view label(const NetworkRow& row) noexcept {
  return row.type ? label(*row.type) : network_table[row.network].label;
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

/// How much of a provider the shown types cover: its switch reads on for
/// `all`, off for `none`, and shows a mixed state for `some`.
enum class Coverage : std::uint8_t { none, some, all };

[[nodiscard]] constexpr Coverage coverage(core::TypeSet shown,
                                          core::DataSource s) noexcept {
  const core::TypeSet own = types_of(s);
  const core::TypeSet on = shown & own;
  if (on.empty()) {
    return Coverage::none;
  }
  return on == own ? Coverage::all : Coverage::some;
}

/// The shown types after the user flips a row's switch to `on`: a type row
/// turns its type on or off; a provider row turns all its types on or off.
[[nodiscard]] constexpr core::TypeSet with_row(core::TypeSet shown,
                                               const NetworkRow& row,
                                               bool on) noexcept {
  return with_types(
      shown, row.type ? core::TypeSet{*row.type} : types_of(row.source()), on);
}

namespace detail {

[[nodiscard]] constexpr bool valid_network_rows() noexcept {
  // Each type once, under its own provider's row.
  std::optional<std::size_t> current;
  std::size_t types = 0;
  for (const NetworkRow& row : network_rows) {
    if (row.network >= network_table.size()) {
      return false;
    }
    if (not row.type) {
      current = row.network;
      continue;
    }
    if (current != row.network or core::source_of(*row.type) != row.source()) {
      return false;
    }
    ++types;
  }
  return types == core::every_station_type.size();
}
static_assert(valid_network_rows());

}  // namespace detail

}  // namespace mov::view
