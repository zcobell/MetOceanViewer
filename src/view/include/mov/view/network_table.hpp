// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/country.hpp"
#include "mov/view/type_visibility.hpp"

/// The catalog providers as the Data panel's "Observation networks" show
/// them (docs/gui-design.md sections 5.2 and 6.6): each provider's name and
/// country, the order networks are listed in, and the station types' names.
/// The tree of rows itself is network_tree.hpp's.
namespace mov::view {

/// A catalog provider, its name as the Data panel shows it, and where it
/// sits there: under the region of the country of the agency that runs it, or
/// under International, at its rank among that country's networks.
struct NetworkInfo {
  core::DataSource source;
  std::string_view label;
  Country country;
  /// Its place among its country's networks wherever networks are listed
  /// (display_order), lower first: unique within a country (checked below).
  /// The table's own order is identity, never shown (Network).
  std::size_t display_rank;
};

/// The catalog providers: row n is core::AppNetworks' entry n (checked
/// below), so a new provider is one more entry there and one more row here,
/// at the same place (docs/adding-a-network.md). That order numbers
/// per-provider state (Network) and is never shown: every list of networks
/// the user sees is in display_order's, or the Data panel's, which puts the
/// home region first (network_tree.hpp).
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
/// The order networks are listed in, within a list of networks: by region and
/// country (listed_before), then by display_rank. N is a row that has both.
template <class N>
  requires requires(const N& network) {
    { network.country } -> std::convertible_to<const Country&>;
    { network.display_rank } -> std::convertible_to<std::size_t>;
  }
[[nodiscard]] constexpr bool network_before(const N& a, const N& b) {
  return a.country == b.country ? a.display_rank < b.display_rank
                                : listed_before(a.country, b.country);
}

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
                                    return region_of(row.country).has_value();
                                  }),
              "every network's country has a row in country_table");

/// A catalog provider's place in network_table and core::AppNetworks:
/// what per-provider state in app (a layer, a refresh, a load report, a map
/// source) is indexed by. Only Network::of (network_of<P>, network_index)
/// and every_network make one, so it is always a row of network_table:
/// never shown, never stored (files and settings name a provider by its
/// token).
class Network {
 public:
  /// P's place.
  template <io::CatalogProvider P>
  [[nodiscard]] static constexpr Network of() noexcept {
    return Network{core::index_of_type<core::AppNetworks, P>};
  }
  /// The place of `source`; nullopt for a source that is no catalog
  /// provider (a model, a project file).
  [[nodiscard]] static constexpr std::optional<Network> of(
      core::DataSource source) noexcept {
    const auto found =
        std::ranges::find(network_table, source, &NetworkInfo::source);
    if (found == network_table.end()) {
      return std::nullopt;
    }
    return Network{static_cast<std::size_t>(found - network_table.begin())};
  }
  /// Every network, in network_table's order.
  [[nodiscard]] static constexpr auto every() noexcept {
    return []<std::size_t... I>(std::index_sequence<I...> /*rows*/) {
      return std::array<Network, sizeof...(I)>{Network{I}...};
    }(std::make_index_sequence<network_table.size()>{});
  }

  /// The place itself, for an array of one value per network (PerNetwork).
  [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }
  [[nodiscard]] constexpr const NetworkInfo& info() const noexcept {
    return network_table[index_];
  }
  [[nodiscard]] constexpr core::DataSource source() const noexcept {
    return info().source;
  }
  [[nodiscard]] constexpr std::string_view label() const noexcept {
    return info().label;
  }

  friend constexpr bool operator==(Network, Network) noexcept = default;

 private:
  constexpr explicit Network(std::size_t index) noexcept : index_{index} {}

  std::size_t index_;
};

/// A catalog provider's network.
template <io::CatalogProvider P>
inline constexpr Network network_of = Network::of<P>();

/// The network of `source`; nullopt for a source that is no catalog
/// provider (a model, a project file).
[[nodiscard]] constexpr std::optional<Network> network_index(
    core::DataSource source) noexcept {
  return Network::of(source);
}

/// Every network, in network_table's order.
inline constexpr auto every_network = Network::every();

/// The order networks are listed in (network_before), `rows` being a network
/// table. Each entry is a row's place in `rows`.
template <std::size_t N>
[[nodiscard]] constexpr std::array<std::size_t, N> listed_order(
    const std::array<NetworkInfo, N>& rows) {
  std::array<std::size_t, N> order{};
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::sort(order, [&rows](std::size_t a, std::size_t b) {
    return network_before(rows[a], rows[b]);
  });
  return order;
}

/// Every network in the order the user sees them listed: the search's
/// source chips, Settings' Data sources, and the Data panel within a region.
inline constexpr auto display_order =
    []<std::size_t... I>(std::index_sequence<I...> /*networks*/) {
      constexpr auto order = listed_order(network_table);
      return std::array<Network, sizeof...(I)>{every_network[order[I]]...};
    }(std::make_index_sequence<network_table.size()>{});

/// One value per network, indexed by Network only: the per-provider state
/// of app (counts, load reports, map sources).
template <class T>
class PerNetwork {
 public:
  /// Each value value-initialized.
  constexpr PerNetwork() = default;
  /// Each network's value is `make(network)`, made in place: T need not
  /// move.
  template <class F>
    requires std::invocable<F&, Network>
  constexpr explicit PerNetwork(F make)
      : values_{[&make]<std::size_t... I>(std::index_sequence<I...> /*n*/) {
          return std::array<T, sizeof...(I)>{make(every_network[I])...};
        }(std::make_index_sequence<network_table.size()>{})} {}

  [[nodiscard]] constexpr T& operator[](Network n) noexcept {
    return values_[n.index()];
  }
  [[nodiscard]] constexpr const T& operator[](Network n) const noexcept {
    return values_[n.index()];
  }
  [[nodiscard]] constexpr auto begin() noexcept { return values_.begin(); }
  [[nodiscard]] constexpr auto end() noexcept { return values_.end(); }
  [[nodiscard]] constexpr auto begin() const noexcept {
    return values_.begin();
  }
  [[nodiscard]] constexpr auto end() const noexcept { return values_.end(); }

  friend constexpr bool operator==(const PerNetwork&,
                                   const PerNetwork&) = default;

 private:
  std::array<T, network_table.size()> values_{};
};

namespace detail {

[[nodiscard]] constexpr bool network_table_follows_catalog_providers() {
  return network_table.size() == core::AppNetworks::size and
         core::all_of_types(core::AppNetworks{}, []<class P>() {
           return network_table[network_of<P>.index()].source == P::source;
         });
}
static_assert(network_table_follows_catalog_providers(),
              "network_table has a row per core::AppNetworks entry, in "
              "its order");

}  // namespace detail

/// A catalog provider's name as the Data panel, the toasts and the log show
/// it.
template <io::CatalogProvider P>
inline constexpr std::string_view network_label = network_of<P>.label();

/// Calls `f.template operator()<P>()` for each catalog provider, in
/// network_table's order: for state, not for a list the user sees
/// (for_each_listed_provider).
template <class F>
constexpr void for_each_catalog_provider(F&& f) {
  core::for_each_type(core::AppNetworks{}, std::forward<F>(f));
}

/// Calls `f.template operator()<P>()` for each catalog provider, in
/// display_order.
template <class F>
constexpr void for_each_listed_provider(F f) {
  for (const Network network : display_order) {
    core::for_each_type(core::AppNetworks{}, [&f, network]<class P>() {
      if (network_of<P> == network) {
        f.template operator()<P>();
      }
    });
  }
}

/// A station type's name as its Data panel row shows it (station_type_views).
[[nodiscard]] constexpr std::string_view label(core::StationType t) noexcept {
  return view_of(t).label;
}

}  // namespace mov::view
