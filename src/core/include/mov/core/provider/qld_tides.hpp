// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "mov/core/provider/network.hpp"
#include "mov/core/provider/network_facts.hpp"
#include "mov/core/station.hpp"

namespace mov::core::provider {

/// The storm tide gauges of Queensland: the site's name in the state's table, a
/// plain gauge id.
struct QldTides {
  static constexpr DataSource source = DataSource::qld_tides;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "State of Queensland",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://www.data.qld.gov.au",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return is_plain_gauge_id(id);
  }
};

}  // namespace mov::core::provider
