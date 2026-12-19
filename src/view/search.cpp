// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/search.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"

namespace mov::view {

namespace {

using UnitVector = std::array<double, 3>;

[[nodiscard]] UnitVector unit_vector(core::Location at) noexcept {
  constexpr double radians = std::numbers::pi / 180.0;
  const double lat = at.lat() * radians;
  const double lon = at.lon() * radians;
  return {std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon),
          std::sin(lat)};
}

[[nodiscard]] double dot(const UnitVector& a, const UnitVector& b) noexcept {
  return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]);
}

/// Whether a word starts at `at` in `text`: the text's start, or after an
/// ASCII byte that is neither a letter nor a digit.
[[nodiscard]] bool starts_word(std::string_view text, std::size_t at) noexcept {
  if (at == 0) {
    return true;
  }
  const auto before = static_cast<unsigned char>(text[at - 1]);
  return before < 0x80U and not core::ascii::is_alnum(text[at - 1]);
}

[[nodiscard]] std::optional<MatchRank> name_match(
    std::string_view query, std::string_view name) noexcept {
  std::size_t at = name.find(query);
  if (at == std::string_view::npos) {
    return std::nullopt;
  }
  for (; at != std::string_view::npos; at = name.find(query, at + 1)) {
    if (starts_word(name, at)) {
      return MatchRank::name_word_prefix;
    }
  }
  return MatchRank::name_substring;
}

/// A match with its sort key: rank, then distance (as -cos of the angle
/// to the center, or 0 without one), then the station.
struct Candidate {
  MatchRank rank;
  double far;
  const SearchEntry* entry;
};

[[nodiscard]] bool better(const Candidate& a, const Candidate& b) {
  return std::tie(a.rank, a.far, a.entry->ref) <
         std::tie(b.rank, b.far, b.entry->ref);
}

/// The eight-point rose's name for `degrees` clockwise from north.
[[nodiscard]] std::string_view rose(double degrees) noexcept {
  static constexpr std::array<std::string_view, 8> points{"N", "NE", "E", "SE",
                                                          "S", "SW", "W", "NW"};
  constexpr double sector = 45.0;
  const auto i =
      static_cast<std::size_t>(std::floor((degrees + (sector / 2.0)) / sector));
  return points[i % points.size()];
}

}  // namespace

std::optional<MatchRank> match(std::string_view query,
                               const SearchEntry& entry) noexcept {
  if (query.empty()) {
    return std::nullopt;
  }
  const auto is_id = [query](std::string_view id) {
    return not id.empty() and id == query;
  };
  if (is_id(entry.id) or is_id(entry.id_alias)) {
    return MatchRank::exact_id;
  }
  const auto has_prefix = [query](std::string_view id) {
    return not id.empty() and id.starts_with(query);
  };
  if (has_prefix(entry.id) or has_prefix(entry.id_alias)) {
    return MatchRank::id_prefix;
  }
  return name_match(query, entry.name);
}

SearchIndex::SearchIndex(std::vector<SearchEntry> entries)
    : entries_{std::move(entries)} {
  unit_.reserve(entries_.size());
  std::ranges::transform(
      entries_, std::back_inserter(unit_),
      [](const SearchEntry& e) { return unit_vector(e.location); });
}

std::vector<SearchHit> search(std::string_view query,
                              std::span<const SearchIndex* const> indexes,
                              std::optional<core::Location> center,
                              std::size_t limit) {
  if (query.empty() or limit == 0) {
    return {};
  }
  std::vector<Candidate> found;
  const std::optional<UnitVector> from = center.transform(unit_vector);
  for (const SearchIndex* index : indexes) {
    const std::span<const SearchEntry> entries = index->entries();
    const std::span<const UnitVector> units = index->unit_vectors();
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (const auto rank = match(query, entries[i])) {
        found.push_back(Candidate{.rank = *rank,
                                  .far = from ? -dot(*from, units[i]) : 0.0,
                                  .entry = &entries[i]});
      }
    }
  }
  const auto shown =
      std::next(found.begin(),
                static_cast<std::ptrdiff_t>(std::min(limit, found.size())));
  std::partial_sort(found.begin(), shown, found.end(), better);
  std::vector<SearchHit> hits;
  hits.reserve(static_cast<std::size_t>(shown - found.begin()));
  std::transform(found.begin(), shown, std::back_inserter(hits),
                 [](const Candidate& c) {
                   return SearchHit{.entry = c.entry, .rank = c.rank};
                 });
  return hits;
}

core::Location center_of(const core::MercatorView& view) noexcept {
  const double x = view.center_x - std::floor(view.center_x);
  const auto point = core::MercatorPoint::make(
      {.x = x < 1.0 ? x : 0.0, .y = std::clamp(view.center_y, 0.0, 1.0)});
  // In range by construction; a non-finite center (which a camera view
  // never holds) would land at 0, 0.
  return core::from_mercator(
      point.value_or(*core::MercatorPoint::make({.x = 0.5, .y = 0.5})));
}

std::string from_center(core::Location center, core::Location station,
                        core::UnitSystem units) {
  const bool metric = units == core::UnitSystem::metric;
  const core::LengthUnit unit =
      metric ? core::LengthUnit::kilometer : core::LengthUnit::statute_mile;
  const double away = std::round(core::distance(center, station).as(unit));
  const std::optional<core::Bearing> bearing =
      core::initial_bearing(center, station);
  if (away < 1.0 or not bearing) {
    return "at map center";
  }
  return std::format("{:.0f} {} {} of map center", away, metric ? "km" : "mi",
                     rose(bearing->degrees()));
}

}  // namespace mov::view
