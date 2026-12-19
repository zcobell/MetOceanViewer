// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/saved_station.hpp"

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

template <core::Provider P>
[[nodiscard]] std::optional<SavedStation> saved(std::string_view id) {
  auto made = core::StationId<P>::make(id);
  if (not made) {
    return std::nullopt;
  }
  return SavedStation{CatalogRef<P>{.id = *std::move(made)}};
}

}  // namespace

std::optional<SavedStation> parse_saved_station(std::string_view text) {
  const auto colon = text.find(':');
  if (colon == std::string_view::npos) {
    return std::nullopt;
  }
  const std::optional<core::DataSource> source =
      core::parse_data_source(text.substr(0, colon));
  if (not source) {
    return std::nullopt;
  }
  const std::string_view id = text.substr(colon + 1);
  switch (*source) {
    case core::DataSource::noaa_coops:
      return saved<core::provider::Coops>(id);
    case core::DataSource::usgs:
      return saved<core::provider::Usgs>(id);
    case core::DataSource::ndbc:
      return saved<core::provider::Ndbc>(id);
    case core::DataSource::harmonics:
    case core::DataSource::adcirc:
    case core::DataSource::dflowfm:
    case core::DataSource::user:
      break;
  }
  return std::nullopt;
}

std::string format_saved_station(const SavedStation& station) {
  return std::visit(
      []<core::Provider P>(const CatalogRef<P>& ref) {
        std::string text{core::to_token(P::source)};
        text += ':';
        text += ref.id.value();
        return text;
      },
      station);
}

FavoriteToggle toggle_favorite(std::vector<SavedStation>& favorites,
                               const SavedStation& station) {
  if (std::erase(favorites, station) > 0) {
    return FavoriteToggle::removed;
  }
  if (favorites.size() >= favorites_cap) {
    return FavoriteToggle::full;
  }
  favorites.push_back(station);
  return FavoriteToggle::added;
}

void record_recent(std::vector<SavedStation>& recents,
                   const SavedStation& station) {
  std::erase(recents, station);
  recents.insert(recents.begin(), station);
  if (recents.size() > recents_cap) {
    recents.erase(std::next(recents.begin(),
                            static_cast<std::ptrdiff_t>(recents_cap)),
                  recents.end());
  }
}

StationRef to_station_ref(const SavedStation& station) {
  return std::visit([](const auto& ref) -> StationRef { return ref; },
                    station);
}

std::optional<SavedStation> saved_station_of(const StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [](const ProjectStationRef&) -> std::optional<SavedStation> {
            return std::nullopt;
          },
          [](const auto& catalog) -> std::optional<SavedStation> {
            return SavedStation{catalog};
          }},
      ref);
}

}  // namespace mov::view
