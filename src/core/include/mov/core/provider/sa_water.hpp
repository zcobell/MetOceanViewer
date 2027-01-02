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

/// Water Data SA, the river and tide gauges of South Australia:
/// ^[A-Z0-9-]{1,9}$, upper-cased.
struct SaWater {
  static constexpr DataSource source = DataSource::sa_water;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "Government of South Australia",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://water.data.sa.gov.au",
      .caution = "May be unchecked"};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return not id.empty() and id.size() <= 9 and
           std::ranges::all_of(id, [](char c) {
             return detail::is_upper_alnum(c) or c == '-';
           });
  }
};

}  // namespace mov::core::provider
