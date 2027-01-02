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

/// Kartverket, the Norwegian Mapping Authority: ^[A-Z]{3}$, upper-cased.
struct Kartverket {
  static constexpr DataSource source = DataSource::kartverket;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = true;
  static constexpr NetworkFacts facts{
      .credit =
          "Norwegian Mapping Authority, Hydrographic Service (Kartverket)",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://www.kartverket.no/en",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 3 and std::ranges::all_of(id, detail::is_upper);
  }
};

}  // namespace mov::core::provider
