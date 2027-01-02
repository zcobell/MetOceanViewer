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

/// The river gauges of Victoria: ^[0-9]{6}$.
struct VicRivers {
  static constexpr DataSource source = DataSource::vic_rivers;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit =
          "© State of Victoria (Department of Energy, Environment and "
          "Climate Action)",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://data.water.vic.gov.au",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 6 and std::ranges::all_of(id, ascii::is_digit);
  }
};

}  // namespace mov::core::provider
