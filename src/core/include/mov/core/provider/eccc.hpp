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

/// Environment and Climate Change Canada, the rivers and lakes of the Water
/// Survey: ^[0-9]{2}[A-Z]{2}[A-Z0-9]{3}$, upper-cased.
struct Eccc {
  static constexpr DataSource source = DataSource::eccc;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "Data Source: Environment and Climate Change Canada",
      .licence =
          "Environment and Climate Change Canada Data Services End-use "
          "Licence",
      .licence_url = "https://eccc-msc.github.io/open-data/en/licence/",
      .home_url = "https://wateroffice.ec.gc.ca",
      .caution = "Provisional data"};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 7 and
           std::ranges::all_of(id.substr(0, 2), ascii::is_digit) and
           std::ranges::all_of(id.substr(2, 2), detail::is_upper) and
           std::ranges::all_of(id.substr(4), detail::is_upper_alnum);
  }
};

}  // namespace mov::core::provider
