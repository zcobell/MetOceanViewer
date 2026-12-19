// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Station search (docs/gui-design.md §4.8): the ranking over the folded
// text of each installed layer's stations. The folding itself (NFKD, marks
// removed, case-folded) is Qt's, so app folds and builds the entries; what
// is here compares bytes only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

/// How a station matches a query, best first.
enum class MatchRank : std::uint8_t {
  exact_id,          ///< the query is the station's id
  id_prefix,         ///< the id starts with the query
  name_word_prefix,  ///< a word of the name starts with the query
  name_substring,    ///< the name contains the query elsewhere
};

/// A station as search sees it. The text is folded by the caller, as the
/// query is (UTF-8).
struct SearchEntry {
  StationRef ref;
  /// The id.
  std::string id;
  /// Another id the station goes by, or empty: a USGS id without its
  /// agency prefix ("01646500" for "USGS-01646500"), which is how users
  /// know it.
  std::string id_alias;
  std::string name;
  core::Location location;
};

/// How `entry` matches `query`, or nullopt when it does not. A word starts
/// the name or follows a byte that is ASCII but not a letter or digit (a
/// byte of a non-ASCII character counts as a letter). An empty query
/// matches nothing.
[[nodiscard]] std::optional<MatchRank> match(std::string_view query,
                                             const SearchEntry& entry) noexcept;

/// The searchable stations of one layer, immutable once built. Built off
/// the GUI thread with its layer, and shared with it.
class SearchIndex {
 public:
  SearchIndex() = default;
  explicit SearchIndex(std::vector<SearchEntry> entries);

  [[nodiscard]] std::span<const SearchEntry> entries() const noexcept {
    return entries_;
  }
  /// Each entry's position as a unit vector, in the entries' order: what
  /// search() orders by distance with, without trigonometry per query.
  [[nodiscard]] std::span<const std::array<double, 3>> unit_vectors()
      const noexcept {
    return unit_;
  }

 private:
  std::vector<SearchEntry> entries_;
  std::vector<std::array<double, 3>> unit_;
};

/// A match: the entry, which lives in an index the caller holds, and how
/// it matched.
struct SearchHit {
  const SearchEntry* entry;
  MatchRank rank;
};

/// The results shown at most.
inline constexpr std::size_t search_limit = 50;

/// The best `limit` matches of `query` (folded and trimmed) in `indexes`,
/// best first: by rank, then nearest `center` first (when there is one),
/// then by ref. An empty query finds nothing. O(n) to match, plus
/// O(m log limit) for the m matches (std::partial_sort).
[[nodiscard]] std::vector<SearchHit> search(
    std::string_view query, std::span<const SearchIndex* const> indexes,
    std::optional<core::Location> center, std::size_t limit = search_limit);

/// Where the center of `view` is, x wrapped into one world and y kept
/// within the Mercator plane.
[[nodiscard]] core::Location center_of(const core::MercatorView& view) noexcept;

/// Where `station` lies from the map's center, as a result line says it:
/// "38 km S of map center" (miles in English units), on an eight-point
/// rose. Under half a unit away it is "at map center".
[[nodiscard]] std::string from_center(core::Location center,
                                      core::Location station,
                                      core::UnitSystem units);

}  // namespace mov::view
