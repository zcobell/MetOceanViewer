// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"

/// The regions the Data panel groups its networks by, and the countries in
/// them: each network sits under the region of the country of the agency that
/// runs it, or under International when several countries run it or it covers
/// the globe.
namespace mov::view {

/// The Data panel's groups of networks. From 1: a country_table row that names
/// no region has none of them (checked below).
enum class Region : std::uint8_t {
  north_america = 1,
  europe,
  australia_new_zealand,
  japan,
  international,
};

/// Whether `region` is one of the enumerators. The compiler asks for a case
/// here for each (-Wswitch), and every_region is made of it.
[[nodiscard]] constexpr bool is_region(Region region) noexcept {
  switch (region) {
    case Region::north_america:
    case Region::europe:
    case Region::australia_new_zealand:
    case Region::japan:
    case Region::international:
      return true;
  }
  return false;
}

/// Every region, in the enumeration's order.
inline constexpr auto every_region = [] {
  // Of every value the enumeration can hold.
  constexpr auto regions = [] {
    return std::views::iota(0, 256) | std::views::transform([](int value) {
             return static_cast<Region>(value);
           }) |
           std::views::filter(is_region);
  };
  std::array<Region, static_cast<std::size_t>(std::ranges::distance(regions()))>
      every{};
  std::ranges::copy(regions(), every.begin());
  return every;
}();
static_assert(sizeof(Region) == 1);

/// An ISO 3166-1 alpha-2 country code: two ASCII capital letters ("US").
class CountryCode {
 public:
  /// `code` when it is two ASCII capital letters; nullopt otherwise. Not
  /// checked against ISO's list: a code the country table has no name for
  /// is shown as itself (country_name).
  [[nodiscard]] static constexpr std::optional<CountryCode> make(
      std::string_view code) noexcept {
    const auto capital = [](char c) { return c >= 'A' and c <= 'Z'; };
    if (code.size() != 2 or not std::ranges::all_of(code, capital)) {
      return std::nullopt;
    }
    return CountryCode{code[0], code[1]};
  }

  /// The two letters.
  [[nodiscard]] constexpr std::string_view view() const noexcept {
    return {letters_.data(), letters_.size()};
  }

  friend constexpr bool operator==(const CountryCode&,
                                   const CountryCode&) = default;
  friend constexpr auto operator<=>(const CountryCode&,
                                    const CountryCode&) = default;

 private:
  constexpr CountryCode(char first, char second) noexcept
      : letters_{first, second} {}

  std::array<char, 2> letters_;
};

/// In place of a country, for the networks no single country runs: several
/// countries run them, or they cover the globe (IOC's sea level monitoring,
/// UHSLC).
struct International {
  friend constexpr bool operator==(International, International) = default;
};

/// Whose network it is.
using Country = std::variant<CountryCode, International>;

/// The United States.
inline constexpr CountryCode united_states = *CountryCode::make("US");

/// A country's name as the Data panel shows it, and its region.
struct CountryInfo {
  CountryCode code;
  std::string_view name;
  Region region;
};

/// The countries whose networks are installed or are candidates
/// (docs/research/gauge-networks.md), by code. A network's country needs a
/// row here (checked beside network_table). A country outside every region
/// has none: its first network brings its region.
///
/// A row counts for its region whether or not the country has a network yet
/// (has_several_countries): a second country's row makes the region's
/// networks name their countries.
inline constexpr std::array country_table{
    CountryInfo{.code = *CountryCode::make("AU"),
                .name = "Australia",
                .region = Region::australia_new_zealand},
    CountryInfo{.code = *CountryCode::make("CA"),
                .name = "Canada",
                .region = Region::north_america},
    CountryInfo{.code = *CountryCode::make("DE"),
                .name = "Germany",
                .region = Region::europe},
    CountryInfo{.code = *CountryCode::make("FR"),
                .name = "France",
                .region = Region::europe},
    CountryInfo{.code = *CountryCode::make("GB"),
                .name = "United Kingdom",
                .region = Region::europe},
    CountryInfo{.code = *CountryCode::make("IE"),
                .name = "Ireland",
                .region = Region::europe},
    CountryInfo{.code = *CountryCode::make("JP"),
                .name = "Japan",
                .region = Region::japan},
    CountryInfo{.code = *CountryCode::make("NO"),
                .name = "Norway",
                .region = Region::europe},
    CountryInfo{.code = *CountryCode::make("NZ"),
                .name = "New Zealand",
                .region = Region::australia_new_zealand},
    CountryInfo{.code = united_states,
                .name = "United States",
                .region = Region::north_america},
};

/// Whether `region` has several countries, so that its name does not say
/// which one a network is of. By the rows of country_table, the candidates'
/// too: a network's row does not change when another country's comes.
[[nodiscard]] constexpr bool has_several_countries(Region region) noexcept {
  return std::ranges::count(country_table, region, &CountryInfo::region) > 1;
}

namespace detail {

/// One row per country, so that it is in one region only, and each in one of
/// the regions of countries.
[[nodiscard]] constexpr bool one_region_per_country() noexcept {
  return std::ranges::all_of(country_table, [](const CountryInfo& row) {
    return std::ranges::count(country_table, row.code, &CountryInfo::code) ==
               1 and
           is_region(row.region) and row.region != Region::international;
  });
}
static_assert(one_region_per_country(),
              "country_table names each country once, in its region");

}  // namespace detail

/// The region of `country`: its row's in country_table, or International;
/// nullopt for a country with no row, which has no network.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr std::optional<Region> region_of(
    const Country& country) noexcept {
  // By reference, not std::get_if: with -fsanitize=undefined GCC 14 takes
  // no comparison of a table element's address with null as constant.
  return std::visit(
      core::Overloaded{[](const CountryCode& code) -> std::optional<Region> {
                         const auto row = std::ranges::find(country_table, code,
                                                            &CountryInfo::code);
                         return row == country_table.end()
                                    ? std::nullopt
                                    : std::optional{row->region};
                       },
                       [](International) -> std::optional<Region> {
                         return Region::international;
                       }},
      country);
}

/// The region's name as the Data panel shows it.
[[nodiscard]] constexpr std::string_view region_name(Region region) noexcept {
  switch (region) {
    case Region::north_america:
      return "North America";
    case Region::europe:
      return "Europe";
    case Region::australia_new_zealand:
      return "Australia and New Zealand";
    case Region::japan:
      return "Japan";
    case Region::international:
      return "International";
  }
  std::unreachable();  // the switch is total
}

/// The region's token, as the settings file has it.
[[nodiscard]] constexpr std::string_view region_token(Region region) noexcept {
  switch (region) {
    case Region::north_america:
      return "north_america";
    case Region::europe:
      return "europe";
    case Region::australia_new_zealand:
      return "australia_new_zealand";
    case Region::japan:
      return "japan";
    case Region::international:
      return "international";
  }
  std::unreachable();  // the switch is total
}

namespace detail {

/// Whether no two regions have the same `text_of`.
template <class TextOf>
[[nodiscard]] constexpr bool tells_regions_apart(TextOf text_of) noexcept {
  return std::ranges::all_of(every_region, [text_of](Region region) {
    return std::ranges::count(every_region, text_of(region), text_of) == 1;
  });
}
static_assert(tells_regions_apart(region_name),
              "each region has a name of its own");
static_assert(tells_regions_apart(region_token),
              "each region has a token of its own");

}  // namespace detail

/// The country's name: its row's in country_table, International's, or
/// the code's letters for a code with no row.
[[nodiscard]] constexpr std::string country_name(const Country& country) {
  return std::visit(
      core::Overloaded{[](const CountryCode& code) {
                         const auto row = std::ranges::find(country_table, code,
                                                            &CountryInfo::code);
                         return std::string{row == country_table.end()
                                                ? code.view()
                                                : row->name};
                       },
                       [](International) {
                         return std::string{region_name(Region::international)};
                       }},
      country);
}

namespace detail {

/// country_before, by the names that `name_of` gives the codes.
template <class NameOf>
[[nodiscard]] constexpr bool country_before(const Country& a, const Country& b,
                                            NameOf name_of) {
  const bool a_last = std::holds_alternative<International>(a);
  const bool b_last = std::holds_alternative<International>(b);
  if (a_last or b_last) {
    return b_last and not a_last;
  }
  const std::string name_a = name_of(a);
  const std::string name_b = name_of(b);
  return name_a != name_b ? name_a < name_b
                          : std::get<CountryCode>(a) < std::get<CountryCode>(b);
}

}  // namespace detail

/// The order of countries within a region: A to Z by name, then by code,
/// International last. A strict total order: only equal countries tie, so
/// equal ones are neighbors in a sorted list, even where two codes share a
/// name.
[[nodiscard]] constexpr bool country_before(const Country& a,
                                            const Country& b) {
  return detail::country_before(a, b, country_name);
}

/// The region whose row `country`'s networks are under: region_of's, or
/// International for a country in none (network_table has no such).
[[nodiscard]] constexpr Region listed_region(const Country& country) noexcept {
  return region_of(country).value_or(Region::international);
}

/// The order networks are listed in, everywhere, by their countries: the
/// regions A to Z by name, International last, and within one as
/// country_before has them. (The Data panel puts the home region before the
/// others, and the home country before its region's others.) A strict total
/// order.
[[nodiscard]] constexpr bool listed_before(const Country& a, const Country& b) {
  const Region in_a = listed_region(a);
  const Region in_b = listed_region(b);
  if (in_a == in_b) {
    return country_before(a, b);
  }
  if (in_a == Region::international or in_b == Region::international) {
    return in_b == Region::international;
  }
  return region_name(in_a) < region_name(in_b);
}

}  // namespace mov::view
