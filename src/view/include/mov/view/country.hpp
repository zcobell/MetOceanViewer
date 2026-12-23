// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"

/// The countries the Data tab groups its networks by (docs/gui-design.md
/// section 6.6, decision 113): each network sits under the country of the
/// agency that runs it, or under International when several countries run
/// it or it covers the globe.
namespace mov::view {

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

/// The group of the networks no single country runs: several countries run
/// them, or they cover the globe (IOC's sea level monitoring, UHSLC).
struct International {
  friend constexpr bool operator==(International, International) = default;
};

/// Where a network sits in the Data tab.
using Country = std::variant<CountryCode, International>;

/// The United States: every network v5.0 has.
inline constexpr CountryCode united_states = *CountryCode::make("US");

/// A country's name as the Data tab shows it.
struct CountryInfo {
  CountryCode code;
  std::string_view name;
};

/// The names of the countries whose networks are installed or are
/// candidates (docs/research/gauge-networks.md), by code. A network's
/// country needs a row here (checked beside network_table); a code with
/// none would show as its two letters.
inline constexpr std::array country_table{
    CountryInfo{.code = *CountryCode::make("AU"), .name = "Australia"},
    CountryInfo{.code = *CountryCode::make("CA"), .name = "Canada"},
    CountryInfo{.code = *CountryCode::make("DE"), .name = "Germany"},
    CountryInfo{.code = *CountryCode::make("FR"), .name = "France"},
    CountryInfo{.code = *CountryCode::make("GB"), .name = "United Kingdom"},
    CountryInfo{.code = *CountryCode::make("IE"), .name = "Ireland"},
    CountryInfo{.code = *CountryCode::make("NO"), .name = "Norway"},
    CountryInfo{.code = *CountryCode::make("NZ"), .name = "New Zealand"},
    CountryInfo{.code = united_states, .name = "United States"},
};

namespace detail {

[[nodiscard]] constexpr bool unique_country_codes() noexcept {
  return std::ranges::all_of(country_table, [](const CountryInfo& row) {
    return std::ranges::count(country_table, row.code, &CountryInfo::code) == 1;
  });
}
static_assert(unique_country_codes(), "country_table names each code once");

}  // namespace detail

/// Whether country_table has a name for `country` (International always
/// has one).
[[nodiscard]] constexpr bool has_name(const Country& country) noexcept {
  // By reference, not std::get_if: with -fsanitize=undefined GCC 14 takes
  // no comparison of a table element's address with null as constant.
  return std::visit(core::Overloaded{[](const CountryCode& code) {
                                       return std::ranges::find(
                                                  country_table, code,
                                                  &CountryInfo::code) !=
                                              country_table.end();
                                     },
                                     [](International) { return true; }},
                    country);
}

/// The country's name: its row's in country_table, "International", or
/// the code's letters for a code with no row.
[[nodiscard]] constexpr std::string country_name(const Country& country) {
  return std::visit(
      core::Overloaded{
          [](const CountryCode& code) {
            const auto row =
                std::ranges::find(country_table, code, &CountryInfo::code);
            return std::string{row == country_table.end() ? code.view()
                                                          : row->name};
          },
          [](International) { return std::string{"International"}; }},
      country);
}

/// The order countries are listed in, everywhere: A to Z by name,
/// International last. (The Data tab puts the home country before them.)
[[nodiscard]] constexpr bool country_before(const Country& a,
                                            const Country& b) {
  const bool a_last = std::holds_alternative<International>(a);
  const bool b_last = std::holds_alternative<International>(b);
  return a_last != b_last ? b_last : country_name(a) < country_name(b);
}

}  // namespace mov::view
