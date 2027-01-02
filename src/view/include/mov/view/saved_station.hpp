// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/provider/networks.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

/// A station the user's favorites or recents name (docs/gui-design.md
/// §4.8, decisions 62 and 84): a catalog station only, since a project
/// station belongs to a session. Stored as `<provider token>:<id>`
/// ("noaa_coops:8761724"), and kept whether or not an installed catalog
/// has it. One alternative per core::AppNetworks entry.
using SavedStation =
    core::apply_types<core::map_types<core::AppNetworks, CatalogRef>,
                      std::variant>;

/// The most favorites the settings keep.
inline constexpr std::size_t favorites_cap = 500;
/// The most recents the settings keep, most recent first.
inline constexpr std::size_t recents_cap = 10;

/// What toggle_favorite did.
enum class FavoriteToggle : std::uint8_t {
  added,
  removed,
  /// Not added: there are favorites_cap favorites already.
  full,
};

/// Adds `station` at the end of `favorites`, or removes it when it is one.
[[nodiscard]] FavoriteToggle toggle_favorite(
    std::vector<SavedStation>& favorites, const SavedStation& station);

/// Puts `station` first in `recents`, once, and keeps at most recents_cap.
void record_recent(std::vector<SavedStation>& recents,
                   const SavedStation& station);

/// The station `text` names (`<provider token>:<id>`, the id as
/// StationId::make takes it), or nullopt when it names none: no colon, a
/// token of no catalog provider, or an id the provider's grammar refuses.
[[nodiscard]] std::optional<SavedStation> parse_saved_station(
    std::string_view text);

/// `station` as parse_saved_station reads it back.
[[nodiscard]] std::string format_saved_station(const SavedStation& station);

/// The selection's ref of `station`.
[[nodiscard]] StationRef to_station_ref(const SavedStation& station);

/// `ref` as a saved station, or nullopt for a project station.
[[nodiscard]] std::optional<SavedStation> saved_station_of(
    const StationRef& ref);

}  // namespace mov::view
