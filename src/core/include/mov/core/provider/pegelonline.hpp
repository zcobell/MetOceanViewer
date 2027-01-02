// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/ascii.hpp"
#include "mov/core/provider/network_facts.hpp"
#include "mov/core/station.hpp"

namespace mov::core::provider {

/// PEGELONLINE, the gauges of the German federal waterways: a UUID,
/// lower-cased. Their numbers and names may change, the agency says.
struct Pegelonline {
  static constexpr DataSource source = DataSource::pegelonline;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "Wasserstraßen- und Schifffahrtsverwaltung des Bundes (WSV)",
      .licence = "DL-DE Zero 2.0",
      .licence_url = "https://www.govdata.de/dl-de/zero-2-0",
      .home_url = "https://www.pegelonline.wsv.de",
      .caution = "Unverified raw data"};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_lower);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    constexpr std::string_view form = "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx";
    return std::ranges::equal(id, form, [](char c, char expected) {
      return expected == '-' ? c == '-'
                             : ascii::is_digit(c) or (c >= 'a' and c <= 'f');
    });
  }
};

}  // namespace mov::core::provider
