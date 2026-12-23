// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/station_ref.hpp"

/// The search's source filter (docs/gui-design.md section 4.8; decisions
/// 105 and 109): its chips and which stations each lets through.
namespace mov::view {

/// Every station: the installed catalogs' and the project layers'.
struct AllStations {
  friend constexpr bool operator==(AllStations, AllStations) = default;
};

/// One catalog provider's stations.
struct NetworkStations {
  Network network;
  friend constexpr bool operator==(NetworkStations, NetworkStations) = default;
};

/// The project layers' stations.
struct ProjectStations {
  friend constexpr bool operator==(ProjectStations, ProjectStations) = default;
};

/// Which stations the search shows.
using SearchScope = std::variant<AllStations, NetworkStations, ProjectStations>;

/// The filter's chips, in order: all, each catalog provider in
/// network_table's order, then the projects. Projects are one more source
/// among the providers (decision 109), not part of "All" by accident.
inline constexpr auto search_scopes =
    []<std::size_t... I>(std::index_sequence<I...> /*networks*/) {
      return std::array<SearchScope, sizeof...(I) + 2>{
          SearchScope{AllStations{}},
          SearchScope{NetworkStations{.network = every_network[I]}}...,
          SearchScope{ProjectStations{}}};
    }(std::make_index_sequence<every_network.size()>{});

/// A chip's label: "All", the provider's name, "Projects".
[[nodiscard]] constexpr std::string_view scope_label(const SearchScope& scope) {
  return std::visit(
      core::Overloaded{
          [](AllStations) -> std::string_view { return "All"; },
          [](NetworkStations n) { return n.network.label(); },
          [](ProjectStations) -> std::string_view { return "Projects"; }},
      scope);
}

/// Whether `scope` shows P's stations.
template <io::CatalogProvider P>
[[nodiscard]] constexpr bool shows_catalog(const SearchScope& scope) {
  return std::visit(core::Overloaded{[](AllStations) { return true; },
                                     [](NetworkStations n) {
                                       return n.network == network_of<P>;
                                     },
                                     [](ProjectStations) { return false; }},
                    scope);
}

/// Whether `scope` shows the project layers' stations.
[[nodiscard]] constexpr bool shows_projects(const SearchScope& scope) {
  return not std::holds_alternative<NetworkStations>(scope);
}

/// Whether `scope` shows the station `ref` names.
[[nodiscard]] constexpr bool shows(const SearchScope& scope,
                                   const StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&scope]<io::CatalogProvider P>(const CatalogRef<P>&) {
            return shows_catalog<P>(scope);
          },
          [&scope](const ProjectStationRef&) { return shows_projects(scope); }},
      ref);
}

}  // namespace mov::view
