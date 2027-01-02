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

/// GeoNet, the tide and lake gauges of New Zealand: ^[A-Z]{4}$, upper-cased.
struct Geonet {
  static constexpr DataSource source = DataSource::geonet;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "GeoNet",
      .licence = "CC BY 3.0 NZ",
      .licence_url = "https://creativecommons.org/licenses/by/3.0/nz/",
      .home_url = "https://www.geonet.org.nz",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 4 and std::ranges::all_of(id, detail::is_upper);
  }
};

}  // namespace mov::core::provider
