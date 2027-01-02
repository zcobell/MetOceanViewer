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

/// The river gauges of Queensland: ^[0-9]{6}[A-Z]$ ("143001C"), upper-cased.
struct QldRivers {
  static constexpr DataSource source = DataSource::qld_rivers;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "State of Queensland",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://water-monitoring.information.qld.gov.au",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 7 and
           std::ranges::all_of(id.substr(0, 6), ascii::is_digit) and
           detail::is_upper(id.back());
  }
};

}  // namespace mov::core::provider
